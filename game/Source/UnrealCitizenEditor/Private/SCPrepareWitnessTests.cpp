// WP-F10 §6 step 7, the acceptance witnesses that read saved levels (docs/work-packages/WP-F10-scenario.md):
//   UnrealCitizen.Prepare.Witnesses  -UCWitnessScenario=<id> (default phase1_route) -UCWitnessDoor=<placement entity name>
// - Gateway: the interior frame of the world section whose parent binds one of the record's environments (the pinned
//   station gateway) against the imported placement root of the door F3 found authored at the gateway's pose (its .soc entity
//   name, -UCWitnessDoor, is the route's evidence: given by the caller, never chosen here) in that environment's saved
//   level, taken back to station coordinates through the inverse of level_from_authored: 2 cm and 0.1°. Its parent must
//   be the station frame and its link's last factor the declared identity join. With a zero recorded translation the
//   witness repeats on the level moved by a non-zero translation, and a missing or doubled inverse must fail.
// - Pads (§6 step 1 "Pads"): each fixed (unattached) pad of each environment, its own authored Pos / Rotate in its
//   mount's frame as `scviewer pad-set` parses it from the SOC (`local=`; the archive build it read must be the record's),
//   composed with the OBSERVED mount in the saved level: the environment actor's transform for the root mount
//   (interior/0), the imported sub-container's anchor (ASCVehicle::InteriorAnchors, by its scene interior index) for a
//   child mount; never the pack's own frame. Compared with the pack's Pad pose (`scviewer pack-json --part pads`) mapped
//   through the record's level_from_authored: position 2 cm, full orientation 0.1°, the three unit-axis endpoints (origin
//   plus 1 m along each basis column) 2 cm each. A fixed pad whose mount is not observed (no anchor, or one hanging from a
//   helper frame, whose basis this witness does not compose) is not witnessed: a failure. On a copy of each pack pose a
//   5 cm in-plane shift, a 0.5° yaw, a 0.5° roll and one doubled basis column must each fail.
// The floor witness at the fixed pads is the PIE contact gate's (UCContactGateTests.cpp, -UCContactPads; judged against the
// authored floor under each pad by `scviewer pad-set --floor-witness`, owner decision 2026-12-01), where the
// environment's collision is live.
// The world section and the pads come from `scviewer pack-json` (archive-free); the authored pads from `scviewer pad-set`
// (the archive, auto-discovered).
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
/** A pad's pose as an affine map in the level: origin (cm) and the three basis columns (scale included: a rigid pose has
 *  unit columns). */
struct FPadPose
{
    FVector Origin = FVector::ZeroVector;
    FVector Axes[3] = {FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector};
    FVector Endpoint(int32 K) const { return Origin + Axes[K] * 100.0; }
};
/** The pack's pose (origin in pack millimetres, axes in ppm) before mapping. */
struct FPackPose
{
    FVector OriginMm = FVector::ZeroVector;
    FVector Axes[3];
    /** Mapped through level_from_authored, as the contact gate maps a pack point: the transform applied to mm ÷ 10. */
    FPadPose Mapped(const FTransform& LevelFromAuthored) const
    {
        FPadPose P;
        P.Origin = LevelFromAuthored.TransformPosition(OriginMm / 10.0);
        for (int32 K = 0; K < 3; ++K) P.Axes[K] = LevelFromAuthored.TransformVector(Axes[K]);
        return P;
    }
};
bool ReadPackPose(const TSharedPtr<FJsonObject>& Pad, FPackPose& Out)
{
    const TSharedPtr<FJsonObject>* Initial = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Origin = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Axes = nullptr;
    if (!Pad->TryGetObjectField(TEXT("initial"), Initial) || !(*Initial)->TryGetArrayField(TEXT("origin"), Origin) ||
        !(*Initial)->TryGetArrayField(TEXT("axes"), Axes) || Origin->Num() != 3 || Axes->Num() != 3)
        return false;
    Out.OriginMm = Vec(*Origin, 1.0);
    for (int32 K = 0; K < 3; ++K) Out.Axes[K] = Vec((*Axes)[K]->AsArray(), 1.0e-6);
    return true;
}
/** One fixed pad of `scviewer pad-set`: `<mount> <guid> 0 local=<t_um>;<q at 2^30> [mount=…]`. */
struct FAuthoredPad
{
    FString Mount, Guid;
    int32 Interior = INDEX_NONE;
    FVector LocalUm = FVector::ZeroVector;
    FMatrix LocalBasis = FMatrix::Identity;
    FString Id() const { return Mount + TEXT("/") + Guid; }
};
bool ParsePadSet(const FString& Out, TArray<FAuthoredPad>& Fixed, int32& Attached, FString& Build, FString& Error)
{
    TArray<FString> Lines;
    Out.ParseIntoArrayLines(Lines);
    for (const FString& Raw : Lines)
    {
        const FString Line = Raw.TrimStartAndEnd();
        TArray<FString> T;
        Line.ParseIntoArray(T, TEXT(" "));
        if (Line.StartsWith(TEXT("pads=")))
        {
            Build = SCPrepareDeep::Token(Line, TEXT("archive"));
            continue;
        }
        if (T.Num() < 3 || !T[0].StartsWith(TEXT("interior/"))) continue;
        if (T[2] == TEXT("1"))
        {
            ++Attached;
            continue;
        }
        FAuthoredPad P;
        P.Mount = T[0];
        P.Guid = T[1];
        FString Index, Name;
        if (!T[0].RightChop(9).Split(TEXT(":"), &Index, &Name)) Index.Reset();
        P.Interior = Index.IsNumeric() ? FCString::Atoi(*Index) : INDEX_NONE;
        const FString Local = SCPrepareDeep::Token(Line, TEXT("local"));
        TArray<FString> Parts, Tv, Qv;
        Local.ParseIntoArray(Parts, TEXT(";"));
        if (Parts.Num() == 2)
        {
            Parts[0].ParseIntoArray(Tv, TEXT(","));
            Parts[1].ParseIntoArray(Qv, TEXT(","));
        }
        if (P.Interior == INDEX_NONE || Tv.Num() != 3 || Qv.Num() != 4)
        {
            Error = TEXT("pad-set printed a fixed pad without its own pose: ") + Line;
            return false;
        }
        P.LocalUm = FVector(FCString::Atod(*Tv[0]), FCString::Atod(*Tv[1]), FCString::Atod(*Tv[2]));
        TArray<TSharedPtr<FJsonValue>> Q;
        for (const FString& C : Qv) Q.Add(MakeShared<FJsonValueNumber>(FCString::Atod(*C)));
        P.LocalBasis = QuatMatrix(Q);
        Fixed.Add(P);
    }
    if (Build.IsEmpty()) Error = TEXT("pad-set printed no archive build");
    return !Build.IsEmpty();
}
/** The authored pad composed with its observed mount (a level transform): the pad's own pose in the mount's frame (pack
 *  micrometres, pack basis = the level actor's local axes) carried by the mount. */
FPadPose Authored(const FTransform& Mount, const FAuthoredPad& Pad)
{
    FPadPose P;
    P.Origin = Mount.TransformPosition(Pad.LocalUm * 1.0e-4);
    for (int32 K = 0; K < 3; ++K) P.Axes[K] = Mount.TransformVector(Pad.LocalBasis.GetScaledAxis(EAxis::Type(K + 1)));
    return P;
}
/** The witness's comparison: one line per excess (empty: within 2 cm, 0.1° and 2 cm at each unit-axis endpoint). */
TArray<FString> ComparePad(const FPadPose& Pack, const FPadPose& Auth, double& OutCm, double& OutDeg, double& OutEndCm)
{
    TArray<FString> Out;
    OutCm = FVector::Dist(Pack.Origin, Auth.Origin);
    if (!(OutCm <= PositionCm)) Out.Add(FString::Printf(TEXT("position %.3f cm"), OutCm));
    const FMatrix A(Pack.Axes[0].GetSafeNormal(), Pack.Axes[1].GetSafeNormal(), Pack.Axes[2].GetSafeNormal(), FVector::ZeroVector);
    const FMatrix B(Auth.Axes[0].GetSafeNormal(), Auth.Axes[1].GetSafeNormal(), Auth.Axes[2].GetSafeNormal(), FVector::ZeroVector);
    OutDeg = AngleBetween(A, B);
    if (!(OutDeg <= AngleDeg)) Out.Add(FString::Printf(TEXT("orientation %.4f deg"), OutDeg));
    OutEndCm = 0;
    for (int32 K = 0; K < 3; ++K)
    {
        const double D = FVector::Dist(Pack.Endpoint(K), Auth.Endpoint(K));
        OutEndCm = FMath::Max(OutEndCm, D);
        if (!(D <= PositionCm)) Out.Add(FString::Printf(TEXT("+%c unit-axis endpoint %.3f cm"), TEXT("xyz")[K], D));
    }
    return Out;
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
    // The observed door is the route's evidence, named by the caller of this dedicated gate. A run of every test
    // (scripts/ue_tests.ps1 -Full) names none: that is a missing prerequisite, reported like the two above.
    if (Door.IsEmpty())
    {
        AddWarning(FString::Printf(TEXT("UCWITNESS skipped: no -UCWitnessDoor=<placement entity name> for %s (the dedicated witness gate names it)"), *Id));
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
    // --- Pads: each fixed pad against its authored pose on the observed mount ---
    int32 Witnessed = 0;
    for (int32 I = 0; I < Record.Environments.Num(); ++I)
    {
        const FUCPrepared::FEnvironmentEntry& E = Record.Environments[I];
        const TSharedPtr<FJsonObject> Pads = PackJson(Writer, Content / E.Pack, TEXT("pads"), Error);
        if (!TestNotNull(FString::Printf(TEXT("environments[%d]'s pads: %s"), I, *Error), Pads.Get())) continue;
        // The section id (the route's spelling of the source) names the socpak pad-set reads.
        const FString Section = Pads->GetStringField(TEXT("id"));
        FString Out;
        double Seconds = 0;
        if (!TestTrue(FString::Printf(TEXT("pad-set %s: %s"), *Section, *Error),
                      SCPrepareDeep::RunWriter(Writer, FString::Printf(TEXT("pad-set \"%s\""), *Section), Out, Seconds, Error)))
            continue;
        TArray<FAuthoredPad> Fixed;
        int32 Attached = 0;
        FString Build;
        if (!TestTrue(TEXT("pad-set's output reads: ") + Error, ParsePadSet(Out, Fixed, Attached, Build, Error))) continue;
        TestEqual(FString::Printf(TEXT("environments[%d]: pad-set read the record's archive build"), I), Build, Record.ProvenanceArchive);
        AddInfo(FString::Printf(TEXT("UCWITNESS pads environments[%d] %s fixed=%d attached=%d (attached: F7's pose) archive=%s"), I, *Section, Fixed.Num(),
                                Attached, *Build));
        if (Fixed.IsEmpty()) continue;
        ASCVehicle* Env = LoadEnvironment(E.Level, Error);
        if (!TestNotNull(FString::Printf(TEXT("environments[%d]'s level: %s"), I, *Error), Env)) continue;
        const FTransform LevelFromAuthored(FQuat::Identity, E.TranslationCm);
        const TArray<TSharedPtr<FJsonValue>>& PackPads = Pads->GetArrayField(TEXT("pads"));
        for (const FAuthoredPad& Pad : Fixed)
        {
            const FString PadId = Pad.Id();
            // The observed mount: the actor for the root, else the imported sub-container's anchor (its scene interior index).
            FTransform Mount;
            FString MountWhat, NotWitnessed;
            if (Pad.Interior == 0)
            {
                Mount = Env->GetActorTransform();
                MountWhat = TEXT("actor ") + Env->GetName();
            }
            else
            {
                const int32 K = Env->InteriorSceneIndex.IndexOfByKey(Pad.Interior);
                const USceneComponent* Anchor = Env->InteriorAnchors.IsValidIndex(K) ? Env->InteriorAnchors[K].Get() : nullptr;
                if (!Anchor) NotWitnessed = TEXT("its mount has no imported sub-container anchor in the saved level");
                else if (Env->InteriorHelperFrames.IsValidIndex(K) && Env->InteriorHelperFrames[K])
                    NotWitnessed = TEXT("its mount's anchor hangs from a helper frame (not composed by this witness)");
                else
                {
                    Mount = Anchor->GetComponentTransform();
                    MountWhat = TEXT("anchor ") + Anchor->GetName();
                }
            }
            if (!TestTrue(FString::Printf(TEXT("pad %s is witnessed (%s)"), *PadId, *NotWitnessed), NotWitnessed.IsEmpty())) continue;
            const TSharedPtr<FJsonValue>* Found = PackPads.FindByPredicate([&](const TSharedPtr<FJsonValue>& V) {
                return V->AsObject()->GetStringField(TEXT("id")) == PadId;
            });
            FPackPose PackPose;
            if (!TestTrue(TEXT("its Pad pose in the pack: ") + PadId, Found && ReadPackPose((*Found)->AsObject(), PackPose))) continue;
            const FPadPose Auth = Authored(Mount, Pad);
            double Cm = 0, Deg = 0, EndCm = 0;
            const TArray<FString> Excess = ComparePad(PackPose.Mapped(LevelFromAuthored), Auth, Cm, Deg, EndCm);
            AddInfo(FString::Printf(TEXT("UCWITNESS pad %s mount=%s mount_cm=%s authored_cm=%s pack_cm=%s position_cm=%.4f angle_deg=%.5f endpoint_cm=%.4f %s"), *PadId,
                                    *MountWhat, *Mount.GetLocation().ToString(), *Auth.Origin.ToString(), *PackPose.Mapped(LevelFromAuthored).Origin.ToString(), Cm,
                                    Deg, EndCm, Excess.IsEmpty() ? TEXT("pass") : *FString::Join(Excess, TEXT("; "))));
            if (TestTrue(TEXT("pad ") + PadId + TEXT(" within 2 cm, 0.1 degrees and 2 cm at its unit-axis endpoints"), Excess.IsEmpty())) ++Witnessed;
            // Injected into a copy of the pack's pose (pack units), each must fail.
            const FVector X = PackPose.Axes[0].GetSafeNormal(), Z = PackPose.Axes[2].GetSafeNormal();
            auto Rotated = [&](const FVector& Axis, double Degrees) {
                FPackPose P = PackPose;
                const FQuat R(Axis, FMath::DegreesToRadians(Degrees));
                for (FVector& A : P.Axes) A = R.RotateVector(A);
                return P;
            };
            FPackPose Shifted = PackPose, Scaled = PackPose;
            Shifted.OriginMm += X * 50.0; // 5 cm in the pad's plane, along its own x
            Scaled.Axes[1] *= 2.0;         // one basis column doubled
            const TPair<const TCHAR*, FPackPose> Injected[] = {{TEXT("5 cm in-plane shift"), Shifted},
                                                               {TEXT("0.5 degree yaw"), Rotated(Z, 0.5)},
                                                               {TEXT("0.5 degree roll"), Rotated(X, 0.5)},
                                                               {TEXT("doubled basis column"), Scaled}};
            for (const auto& [What, Copy] : Injected)
            {
                const TArray<FString> Caught = ComparePad(Copy.Mapped(LevelFromAuthored), Auth, Cm, Deg, EndCm);
                AddInfo(FString::Printf(TEXT("UCWITNESS pad %s injected %s: %s"), *PadId, What, Caught.IsEmpty() ? TEXT("NOT CAUGHT") : *FString::Join(Caught, TEXT("; "))));
                TestFalse(FString::Printf(TEXT("pad %s: an injected %s is caught"), *PadId, What), Caught.IsEmpty());
            }
        }
    }
    AddInfo(FString::Printf(TEXT("UCWITNESS pads witnessed=%d"), Witnessed));
    // The floor witness at the fixed pads runs in PIE with the contact gate (scripts/contact_gate.ps1, -UCContactPads): the
    // editor world of a loaded level creates no bodies for its saved collision, a run's world does.
    GEditor->NewMap(false);
    return true;
}
#endif
