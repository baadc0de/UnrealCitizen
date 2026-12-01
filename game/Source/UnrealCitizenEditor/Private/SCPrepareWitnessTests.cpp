// WP-F10 §6 step 7, the acceptance witnesses that read saved levels (docs/work-packages/WP-F10-scenario.md):
//   UnrealCitizen.Prepare.Witnesses  -UCWitnessScenario=<id> (default phase1_route) -UCWitnessDoor=<placement entity name>
// - Gateway: the interior frame of the world section whose parent binds one of the record's environments (the pinned
//   station gateway) against the imported placement root of the door F3 found authored at the gateway's pose (its .soc entity
//   name, -UCWitnessDoor, is the route's evidence: given by the caller, never chosen here) in that environment's saved
//   level, taken back to station coordinates through the inverse of level_from_authored: 2 cm and 0.1°. Its parent must
//   be the station frame and its link's last factor the declared identity join. With a zero recorded translation the
//   witness repeats on the level moved by a non-zero translation, and a missing or doubled inverse must fail.
// The floor witness at the fixed pads is the PIE contact gate's (UCContactGateTests.cpp, -UCContactPads), where the
// environment's collision is live.
// The world section comes from `scviewer pack-json` (archive-free).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCPrepareDeep.h"
#include "SCVehicle.h"
#include "SCLift.h"
#include "SCRigComponent.h"
#include "UCScenario.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "LevelEditorSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
constexpr double PositionCm = 2.0;
constexpr double AngleDeg = 0.1;
constexpr double QuatUnit = double(1 << 30);

TSharedPtr<FJsonObject> PackJson(const FString& Writer, const FString& Pack, const TCHAR* Part, FString& Error)
{
    FString Out;
    double Seconds = 0;
    TSharedPtr<FJsonObject> Root;
    if (!SCPrepareDeep::RunWriter(Writer, FString::Printf(TEXT("pack-json \"%s\" --part %s"), *Pack, Part), Out, Seconds, Error)) return nullptr;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(SCPrepareDeep::LastLine(Out)), Root) || !Root)
    {
        Error = TEXT("pack-json printed no JSON for ") + Pack;
        return nullptr;
    }
    return Root;
}
FVector Vec(const TArray<TSharedPtr<FJsonValue>>& A, double Scale)
{
    return A.Num() == 3 ? FVector(A[0]->AsNumber(), A[1]->AsNumber(), A[2]->AsNumber()) * Scale : FVector::ZeroVector;
}
/** The rotation of F4's quaternion (x, y, z, w) at 2^30, by the standard formula, as the matrix of its basis columns. */
FMatrix QuatMatrix(const TArray<TSharedPtr<FJsonValue>>& Q)
{
    const double X = Q[0]->AsNumber() / QuatUnit, Y = Q[1]->AsNumber() / QuatUnit, Z = Q[2]->AsNumber() / QuatUnit, W = Q[3]->AsNumber() / QuatUnit;
    const FVector C0(1 - 2 * (Y * Y + Z * Z), 2 * (X * Y + Z * W), 2 * (X * Z - Y * W));
    const FVector C1(2 * (X * Y - Z * W), 1 - 2 * (X * X + Z * Z), 2 * (Y * Z + X * W));
    const FVector C2(2 * (X * Z + Y * W), 2 * (Y * Z - X * W), 1 - 2 * (X * X + Y * Y));
    return FMatrix(C0, C1, C2, FVector::ZeroVector);
}
/** The angle between two rotations given by their basis columns (rows of FMatrix(X, Y, Z, 0)). */
double AngleBetween(const FMatrix& A, const FMatrix& B)
{
    double Trace = 0;
    for (int32 I = 0; I < 3; ++I) Trace += FVector::DotProduct(A.GetScaledAxis(EAxis::Type(I + 1)), B.GetScaledAxis(EAxis::Type(I + 1)));
    return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp((Trace - 1.0) / 2.0, -1.0, 1.0)));
}
FMatrix Basis(const FQuat& Q)
{
    return FMatrix(Q.GetAxisX(), Q.GetAxisY(), Q.GetAxisZ(), FVector::ZeroVector);
}
ASCVehicle* LoadEnvironment(const FString& Level, FString& Error)
{
    ULevelEditorSubsystem* Levels = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
    // The level already open stays (loading it again gives a world whose bodies are not created yet).
    const UWorld* Open = GEditor->GetEditorWorldContext().World();
    const bool bOpen = Open && Open->GetOutermost()->GetName() == Level;
    if (!bOpen && (!Levels || !Levels->LoadLevel(Level)))
    {
        Error = TEXT("cannot load ") + Level;
        return nullptr;
    }
    UWorld* World = GEditor->GetEditorWorldContext().World();
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (ASCVehicle* V = Cast<ASCVehicle>(Actor); V && !V->GetAttachParentActor()) return V;
    Error = Level + TEXT(" holds no environment actor");
    return nullptr;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPrepareWitnessTest, "UnrealCitizen.Prepare.Witnesses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPrepareWitnessTest::RunTest(const FString&)
{
    FString Id = TEXT("phase1_route"), Door;
    FParse::Value(FCommandLine::Get(), TEXT("UCWitnessScenario="), Id);
    FParse::Value(FCommandLine::Get(), TEXT("UCWitnessDoor="), Door);
    const FString Writer = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("target/debug/scviewer.exe"));
    FUCPrepared Record;
    FString Error;
    if (!FUCPrepared::Load(Id, Record, Error) || !Record.World || !FPaths::FileExists(Writer))
    {
        AddWarning(FString::Printf(TEXT("UCWITNESS skipped: %s has no prepared record with a world, or no %s (%s)"), *Id, *Writer, *Error));
        return true;
    }
    FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
    // --- Gateway ---
    const TSharedPtr<FJsonObject> WorldPack = PackJson(Writer, Content / Record.World->Pack, TEXT("world"), Error);
    if (!TestNotNull(TEXT("the world section: ") + Error, WorldPack.Get())) return false;
    const TArray<TSharedPtr<FJsonValue>>& Frames = WorldPack->GetObjectField(TEXT("world"))->GetArrayField(TEXT("frames"));
    auto FrameEnvironment = [&](int32 F) -> int32 {
        FString Env;
        const TSharedPtr<FJsonObject> O = Frames[F]->AsObject();
        if (!O->HasTypedField<EJson::String>(TEXT("environment"))) return INDEX_NONE;
        Env = O->GetStringField(TEXT("environment"));
        return Record.Environments.IndexOfByPredicate([&](const FUCPrepared::FEnvironmentEntry& E) { return FUCScenario::SameContainer(E.Source, Env); });
    };
    TArray<int32> Gateways;
    for (int32 F = 0; F < Frames.Num(); ++F)
    {
        const TSharedPtr<FJsonObject> O = Frames[F]->AsObject();
        int32 Parent = INDEX_NONE;
        if (O->GetStringField(TEXT("kind")) == TEXT("Interior") && O->TryGetNumberField(TEXT("parent"), Parent) && FrameEnvironment(Parent) != INDEX_NONE)
            Gateways.Add(F);
    }
    if (TestEqual(TEXT("one interior frame whose parent binds a listed environment (the station gateway)"), Gateways.Num(), 1) &&
        TestFalse(TEXT("the observed door is named (-UCWitnessDoor=)"), Door.IsEmpty()))
    {
        const TSharedPtr<FJsonObject> G = Frames[Gateways[0]]->AsObject();
        const int32 Parent = int32(G->GetNumberField(TEXT("parent")));
        const int32 Station = FrameEnvironment(Parent);
        const TSharedPtr<FJsonObject> P = Frames[Parent]->AsObject();
        TestEqual(TEXT("its parent is the station frame"), P->GetStringField(TEXT("kind")), FString(TEXT("Station")));
        const TArray<TSharedPtr<FJsonValue>>& Factors = G->GetObjectField(TEXT("link"))->GetArrayField(TEXT("factors"));
        TestTrue(TEXT("its link's last factor is the declared join"), !Factors.IsEmpty() && Factors.Last()->AsString() == TEXT("Declared"));
        const FVector ExpectedCm = Vec(G->GetArrayField(TEXT("translation_um")), 1.0e-4);
        const FMatrix ExpectedBasis = QuatMatrix(G->GetArrayField(TEXT("orientation")));
        const FUCPrepared::FEnvironmentEntry& E = Record.Environments[Station];
        ASCVehicle* Env = LoadEnvironment(E.Level, Error);
        if (TestNotNull(TEXT("the station level: ") + Error, Env))
        {
            // The observed placement root: the saved interaction network names the door's entity (its .soc entity name)
            // in its interior; the entity's anchor (the saved audio entity "<interior>/<entity id>") is where the import
            // placed it, and its rig hangs from it.
            USceneComponent* Root = nullptr;
            int32 Matches = 0;
            for (int32 Interior = 0; Interior < Env->Interactions.Interiors.Num(); ++Interior)
                for (const auto& [EntityId, Endpoint] : Env->Interactions.Interiors[Interior].Entities)
                {
                    if (!Endpoint.Name.Equals(Door, ESearchCase::CaseSensitive)) continue;
                    ++Matches;
                    const FString Key = FString::Printf(TEXT("%d/%s"), Interior, *EntityId);
                    const FSCSavedAudioEntity* Audio = Env->AudioEntities.FindByPredicate([&](const FSCSavedAudioEntity& A) { return A.Key == Key; });
                    USceneComponent* Anchor = Audio ? Audio->Anchor.Get() : nullptr;
                    const USCRigComponent* Rig = Endpoint.DoorRig.Get();
                    if (!Anchor && Rig) Anchor = Rig->GetAttachParent();
                    AddInfo(FString::Printf(TEXT("UCWITNESS door %s entity=%s interior=%d anchor=%s anchor_world=%s rig=%s rig_world=%s"), *Door, *EntityId, Interior,
                                            *GetNameSafe(Anchor), Anchor ? *Anchor->GetComponentTransform().ToString() : TEXT("-"), *GetNameSafe(Rig),
                                            Rig ? *Rig->GetComponentTransform().ToString() : TEXT("-")));
                    Root = Anchor;
                }
            TestEqual(TEXT("the door's entity once in the saved interaction network"), Matches, 1);
            if (TestNotNull(TEXT("the door's placement root in the saved level (") + Door + TEXT(")"), Root))
            {
                const FTransform Observed = Root->GetComponentTransform();
                const FTransform LevelFromAuthored(FQuat::Identity, E.TranslationCm);
                auto Check = [&](const FString& What, const FTransform& Seen, const FTransform& Presentation, bool bExpectPass) {
                    // Back to station coordinates through the inverse of level_from_authored (F9's direction).
                    const FTransform Station = Seen.GetRelativeTransform(Presentation);
                    const double Dcm = FVector::Dist(Station.GetLocation(), ExpectedCm);
                    const double Ddeg = AngleBetween(Basis(Station.GetRotation()), ExpectedBasis);
                    AddInfo(FString::Printf(TEXT("UCWITNESS gateway %s frame=%s door=%s translation_cm=%s station_cm=%s expected_cm=%s position_cm=%.3f angle_deg=%.4f"),
                                            *What, *G->GetStringField(TEXT("guid")), *Root->GetName(), *Presentation.GetLocation().ToString(),
                                            *Station.GetLocation().ToString(), *ExpectedCm.ToString(), Dcm, Ddeg));
                    const bool bPass = Dcm <= PositionCm && Ddeg <= AngleDeg;
                    TestEqual(What + TEXT(": within 2 cm and 0.1 degrees"), bPass, bExpectPass);
                };
                Check(TEXT("saved level"), Observed, LevelFromAuthored, true);
                // A zero recorded translation cannot tell a missing inverse from a present one: the same on the level
                // moved by a non-zero translation (recorded here), where a missing or doubled inverse must fail.
                const FVector Moved(1234.5, -678.25, 345.75);
                const FTransform MovedPresentation(FQuat::Identity, E.TranslationCm + Moved);
                const FTransform MovedObserved = Observed * FTransform(FQuat::Identity, Moved);
                AddInfo(FString::Printf(TEXT("UCWITNESS gateway recorded_translation_cm=%s zero=%d moved_by_cm=%s"), *E.TranslationCm.ToString(),
                                        E.TranslationCm.IsNearlyZero(1.0e-6), *Moved.ToString()));
                Check(TEXT("moved level"), MovedObserved, MovedPresentation, true);
                Check(TEXT("moved level, inverse missing"), MovedObserved, FTransform::Identity, false);
                Check(TEXT("moved level, inverse doubled"), MovedObserved, FTransform(FQuat::Identity, 2.0 * (E.TranslationCm + Moved)), false);
            }
        }
    }
    // The floor witness at the fixed pads runs in PIE with the contact gate (scripts/contact_gate.ps1, -UCContactPads): the
    // editor world of a loaded level creates no bodies for its saved collision, a run's world does.
    GEditor->NewMap(false);
    return true;
}
#endif
