// WP-N6b: the Contact gate's Unreal half (docs/04-persistent-universe.md section 6). In a prepared scenario (the editor
// started with -Scenario=c2_hangar) one PIE client runs the script that `uc-bot --contact-gate` wrote for the scenario's
// simulation packs, through Unreal collision on the prepared levels, and writes Unreal's outcomes for
// `uc-bot --contact-compare`:
//   UnrealCitizen.Contact.Gate   -UCContactRules=<rules.json> -UCContactOut=<unreal.json>
// A query sees the collision class the pack represents: the primitives of the frame's actor tree (its attached part
// actors, not riders or other vehicles) that block the pawn channel; the hull set is the root colliders
// (SCHullCollision), the deck set the others, the walk set the pawn rule (the deck, plus the hull outside the physics
// grid). Pack millimetres map to the frame actor's local centimetres (the same X-forward, Y-right, Z-up axes). Each
// aperture's doors (by placement entity name, the nearest of that name) are played to the query's state through the
// game's own door path before its queries run. Skipped (with a note) without a scenario or a script.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationEditorCommon.h"
#include "UCScenarioSubsystem.h"
#include "UCSettings.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Map = TEXT("/Game/Maps/Viewer");
constexpr float DoorSpeed = 8.f;  // clip-rate scale for posing (the endpoint, not the motion, is compared)
constexpr int32 SettleFrames = 3; // frames after the last door stops before the queries run
constexpr int32 MaxRounds = 4;    // posing rounds per group (a door's item-port links can move another door)

UWorld* PieWorld()
{
    for (const FWorldContext& C : GEngine->GetWorldContexts())
        if (C.WorldType == EWorldType::PIE && C.World() && C.World()->HasBegunPlay()) return C.World();
    return nullptr;
}
void StartPIE()
{
    FRequestPlaySessionParams Params;
    Params.WorldType = EPlaySessionWorldType::PlayInEditor;
    Params.SessionDestination = EPlaySessionDestinationType::InProcess;
    ULevelEditorPlaySettings* Settings = NewObject<ULevelEditorPlaySettings>(GetTransientPackage());
    Settings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
    Settings->SetPlayNumberOfClients(1);
    Settings->SetRunUnderOneProcess(true);
    Settings->bLaunchSeparateServer = false;
    Params.EditorPlaySettings = Settings;
    GEditor->RequestPlaySession(Params);
}
void Step(FAutomationTestBase* Test, const FString& What, double TimeoutS, TFunction<bool()> Until)
{
    const TSharedRef<double> Start = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Test, What, TimeoutS, Until, Start]() {
        if (*Start < 0) *Start = FPlatformTime::Seconds();
        if (Until()) return true;
        if (FPlatformTime::Seconds() - *Start > TimeoutS)
        {
            Test->AddError(FString::Printf(TEXT("timed out: %s"), *What));
            return true;
        }
        return false;
    }));
}
void Do(TFunction<void()> F)
{
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([F]() {
        F();
        return true;
    }));
}
void Wait(double Seconds)
{
    const TSharedRef<double> Until = MakeShared<double>(-1.0);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until, Seconds]() {
        if (*Until < 0) *Until = FPlatformTime::Seconds() + Seconds;
        return FPlatformTime::Seconds() >= *Until;
    }));
}
FVector Vec(const TSharedPtr<FJsonValue>& V)
{
    const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
    if (!V || !V->TryGetArray(A) || A->Num() != 3) return FVector::ZeroVector;
    return FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
}
TArray<TSharedPtr<FJsonValue>> Arr(const FVector& V) { return {MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)}; }

/** One frame (the vehicle or the environment): its actor, the pawn-blocking primitives of its tree, its doors. */
struct FGateFrame
{
    FString Name; // "vehicle" / "environment" (the script's frame)
    TWeakObjectPtr<ASCVehicle> Actor;
    struct FPrim
    {
        TWeakObjectPtr<UPrimitiveComponent> C;
        bool bHull = false;
    };
    TArray<FPrim> Prims;
    TMap<FString, TArray<int32>> ApertureDoors; // aperture id -> door indices
    TSet<FString> Unposed;                       // apertures whose doors did not play
    TSet<int32> Played;                          // doors played at least once (each is played to its first target)

    void Collect(FString& Log)
    {
        Prims.Reset();
        TArray<const AActor*> Actors{Actor.Get()};
        TMap<FString, int32> Classes;
        for (int32 I = 0; I < Actors.Num() && I < 8192; ++I)
        {
            Actors[I]->ForEachComponent<UPrimitiveComponent>(false, [&](UPrimitiveComponent* C) {
                if (!C->IsRegistered() || !C->IsQueryCollisionEnabled() || C->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block) return;
                Prims.Add({C, C->ComponentHasTag(TEXT("SCHullCollision"))});
                Classes.FindOrAdd(FString::Printf(TEXT("%s/%s%s"), *Actors[I]->GetClass()->GetName(), *C->GetClass()->GetName(),
                                                  C->ComponentHasTag(TEXT("SCGameCollision")) ? TEXT("+game") : TEXT("")))++;
            });
            TArray<AActor*> Attached;
            Actors[I]->GetAttachedActors(Attached, false);
            for (const AActor* A : Attached)
                if (A && !A->IsA<APawn>() && !A->IsA<ASCVehicle>()) Actors.AddUnique(A); // riders and other vehicles are not this frame
        }
        Log += FString::Printf(TEXT("UCCONTACT_FRAME %s actor=%s actors=%d primitives=%d transform=%s\n"), *Name, *Actor->GetName(), Actors.Num(),
                               Prims.Num(), *Actor->GetActorTransform().ToString());
        Classes.KeySort(TLess<FString>());
        for (const auto& [K, N] : Classes) Log += FString::Printf(TEXT("UCCONTACT_PRIMS %s %s=%d\n"), *Name, *K, N);
    }
    /** Each door of the actor goes to the nearest aperture of its placement's entity name. */
    void MapDoors(const TArray<TSharedPtr<FJsonValue>>& Apertures, FString& Log)
    {
        const ASCVehicle* V = Actor.Get();
        const FTransform TM = V->GetActorTransform();
        for (int32 D = 0; D < V->Doors.Num(); ++D)
        {
            const USCRigComponent* Rig = V->Doors[D].Rig;
            if (!Rig) continue;
            FString Best;
            double BestDist = TNumericLimits<double>::Max();
            for (const TSharedPtr<FJsonValue>& A : Apertures)
            {
                const TSharedPtr<FJsonObject> O = A->AsObject();
                if (!O->GetStringField(TEXT("name")).Equals(Rig->OwnerEntity, ESearchCase::IgnoreCase)) continue;
                const TSharedPtr<FJsonValue> Center = O->TryGetField(TEXT("center_mm"));
                const double Dist = Center && !Center->IsNull() ? FVector::Dist(TM.TransformPosition(Vec(Center) / 10.0), Rig->Bounds.Origin) : 0.0;
                if (Dist < BestDist) { BestDist = Dist; Best = O->GetStringField(TEXT("id")); }
            }
            if (Best.IsEmpty())
            {
                Log += FString::Printf(TEXT("UCCONTACT_DOOR %s door=%d entity=%s unmatched (left as it is)\n"), *Name, D, *Rig->OwnerEntity);
                continue;
            }
            ApertureDoors.FindOrAdd(Best).Add(D);
            Log += FString::Printf(TEXT("UCCONTACT_DOOR %s door=%d entity=%s aperture=%s distance_cm=%.0f open=%d\n"), *Name, D, *Rig->OwnerEntity, *Best,
                                   BestDist, V->IsDoorOpen(D));
        }
        for (const TSharedPtr<FJsonValue>& A : Apertures)
            if (const FString Id = A->AsObject()->GetStringField(TEXT("id")); !ApertureDoors.Contains(Id))
            {
                Unposed.Add(Id);
                Log += FString::Printf(TEXT("UCCONTACT_APERTURE %s %s no door\n"), *Name, *Id);
            }
    }
    /** Plays each door not yet at its target (every door once, to land on its clip's endpoint); true while any plays. */
    bool Pose(const TSet<FString>& Open, bool bAll, FString& Log)
    {
        ASCVehicle* V = Actor.Get();
        for (const auto& [Aperture, Doors] : ApertureDoors)
        {
            if (Unposed.Contains(Aperture)) continue;
            const bool bWant = Open.Contains(Aperture);
            for (const int32 D : Doors)
            {
                if (!bAll && Played.Contains(D) && V->IsDoorOpen(D) == bWant) continue;
                if (!V->PlayDoor(D, bWant, DoorSpeed))
                {
                    Unposed.Add(Aperture);
                    Log += FString::Printf(TEXT("UCCONTACT_APERTURE %s %s door %d did not play\n"), *Name, *Aperture, D);
                    continue;
                }
                Played.Add(D);
            }
        }
        return Playing();
    }
    bool Playing() const
    {
        const ASCVehicle* V = Actor.Get();
        for (const auto& [Aperture, Doors] : ApertureDoors)
            for (const int32 D : Doors)
                if (V->IsDoorPlaying(D)) return true;
        return false;
    }
    int32 Mismatched(const TSet<FString>& Open) const
    {
        int32 N = 0;
        const ASCVehicle* V = Actor.Get();
        for (const auto& [Aperture, Doors] : ApertureDoors)
            if (!Unposed.Contains(Aperture))
                for (const int32 D : Doors) N += V->IsDoorOpen(D) != Open.Contains(Aperture);
        return N;
    }
};

struct FGate
{
    TWeakObjectPtr<UWorld> World;
    FString RulesPath, OutPath, Log;
    TSharedPtr<FJsonObject> Script;
    FGateFrame Frames[2]; // vehicle, environment
    struct FGroup
    {
        int32 Frame = 0;
        TSet<FString> Open;
        TArray<TSharedPtr<FJsonObject>> Queries;
    };
    TArray<FGroup> Groups;
    int32 Group = 0, Round = 0, Settled = 0;
    bool bPosed = false;
    TArray<TSharedPtr<FJsonValue>> Outcomes;
    double QuerySeconds = 0;
    int32 Hits = 0;

    bool Load(FString& Error)
    {
        FString Text;
        if (!FFileHelper::LoadFileToString(Text, *RulesPath)) { Error = TEXT("cannot read ") + RulesPath; return false; }
        TSharedPtr<FJsonObject> Root;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root) { Error = TEXT("invalid JSON ") + RulesPath; return false; }
        Script = Root->GetObjectField(TEXT("script"));
        if (Script->GetStringField(TEXT("version")) != TEXT("contact-gate-v1")) { Error = TEXT("unknown script version"); return false; }
        TMap<FString, int32> Index;
        for (const TSharedPtr<FJsonValue>& V : Script->GetArrayField(TEXT("queries")))
        {
            const TSharedPtr<FJsonObject> Q = V->AsObject();
            const int32 F = Q->GetStringField(TEXT("frame")) == TEXT("vehicle") ? 0 : 1;
            TArray<FString> Open;
            for (const TSharedPtr<FJsonValue>& O : Q->GetArrayField(TEXT("open"))) Open.Add(O->AsString());
            const FString Key = FString::Printf(TEXT("%d|%s"), F, *FString::Join(Open, TEXT("|")));
            int32* G = Index.Find(Key);
            if (!G)
            {
                G = &Index.Add(Key, Groups.Num());
                FGroup& New = Groups.AddDefaulted_GetRef();
                New.Frame = F;
                New.Open = TSet<FString>(Open);
            }
            Groups[*G].Queries.Add(Q);
        }
        Groups.StableSort([](const FGroup& A, const FGroup& B) { return A.Frame < B.Frame; });
        return true;
    }
    /** One step of the run: pose the group's doors, let them settle, run its queries. True once every group ran. */
    bool Advance()
    {
        if (Group >= Groups.Num()) return true;
        FGroup& G = Groups[Group];
        FGateFrame& F = Frames[G.Frame];
        if (!F.Actor.IsValid()) return true;
        if (!bPosed)
        {
            F.Pose(G.Open, Round == 0 && F.Played.IsEmpty(), Log);
            bPosed = true;
            Settled = 0;
            return false;
        }
        if (F.Playing()) { Settled = 0; return false; }
        if (++Settled < SettleFrames) return false;
        const int32 Off = F.Mismatched(G.Open);
        if (Off && ++Round < MaxRounds) { bPosed = false; return false; }
        Log += FString::Printf(TEXT("UCCONTACT_GROUP %d frame=%s open=%d queries=%d rounds=%d mismatched=%d\n"), Group, *F.Name, G.Open.Num(),
                               G.Queries.Num(), Round + 1, Off);
        const double Start = FPlatformTime::Seconds();
        for (const TSharedPtr<FJsonObject>& Q : G.Queries) Outcomes.Add(MakeShared<FJsonValueObject>(Run(F, Q)));
        QuerySeconds += FPlatformTime::Seconds() - Start;
        ++Group;
        Round = 0;
        bPosed = false;
        return Group >= Groups.Num();
    }
    TSharedRef<FJsonObject> Run(FGateFrame& F, const TSharedPtr<FJsonObject>& Q)
    {
        const ASCVehicle* V = F.Actor.Get();
        const FTransform TM = V->GetActorTransform();
        const FVector LocalStart = Vec(Q->TryGetField(TEXT("start"))) / 10.0, LocalEnd = Vec(Q->TryGetField(TEXT("end"))) / 10.0;
        const FVector Start = TM.TransformPosition(LocalStart), End = TM.TransformPosition(LocalEnd);
        const TSharedPtr<FJsonObject> S = Q->GetObjectField(TEXT("shape"));
        const FString Kind = S->GetStringField(TEXT("kind"));
        const FString Set = Q->GetStringField(TEXT("set"));
        FCollisionShape Shape;
        FQuat Rot = TM.GetRotation();
        bool bRay = Kind == TEXT("ray");
        double HalfSegmentCm = 0;
        if (Kind == TEXT("box") || Kind == TEXT("oriented_box"))
        {
            Shape = FCollisionShape::MakeBox(Vec(S->TryGetField(TEXT("half"))) / 10.0);
            if (Kind == TEXT("oriented_box"))
            {
                const TArray<TSharedPtr<FJsonValue>>& Axes = S->GetArrayField(TEXT("axes_ppm"));
                FVector X = Vec(Axes[0]).GetSafeNormal(), Y = Vec(Axes[1]).GetSafeNormal(), Z = Vec(Axes[2]).GetSafeNormal();
                Rot = TM.GetRotation() * FQuat(FMatrix(X, Y, Z, FVector::ZeroVector));
            }
        }
        else if (Kind == TEXT("capsule"))
        {
            const double R = S->GetNumberField(TEXT("radius")) / 10.0;
            HalfSegmentCm = S->GetNumberField(TEXT("half_segment")) / 10.0;
            Shape = FCollisionShape::MakeCapsule(float(R), float(R + HalfSegmentCm));
        }
        TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetStringField(TEXT("id"), Q->GetStringField(TEXT("id")));
        bool bInside = false;
        if (Set == TEXT("walk"))
        {
            const FVector Up = TM.GetRotation().GetUpVector() * HalfSegmentCm;
            bInside = V->IsInPhysicsGrid(Start - Up, Start + Up);
            Out->SetBoolField(TEXT("in_grid"), bInside);
        }
        const double Reach = Shape.IsNearlyZero() ? 1.0 : Shape.GetExtent().Size() + 1.0;
        const FBox Swept = FBox(FVector::Min(Start, End) - FVector(Reach), FVector::Max(Start, End) + FVector(Reach));
        FHitResult Best;
        const UPrimitiveComponent* BestC = nullptr;
        double BestDist = TNumericLimits<double>::Max();
        FCollisionQueryParams Params(SCENE_QUERY_STAT(UCContactGate), true);
        for (const FGateFrame::FPrim& P : F.Prims)
        {
            UPrimitiveComponent* C = P.C.Get();
            if (!C) continue;
            const bool bWanted = Set == TEXT("hull") ? P.bHull : Set == TEXT("deck") ? !P.bHull : (!P.bHull || !bInside);
            if (!bWanted || !C->Bounds.GetBox().Intersect(Swept)) continue;
            FHitResult Hit;
            const bool bHit = bRay ? C->LineTraceComponent(Hit, Start, End, Params) : C->SweepComponent(Hit, Start, End, Rot, Shape, true);
            if (bHit && Hit.Distance < BestDist)
            {
                BestDist = Hit.Distance;
                Best = Hit;
                BestC = C;
            }
        }
        if (!BestC)
        {
            Out->SetField(TEXT("hit"), MakeShared<FJsonValueNull>());
            return Out;
        }
        ++Hits;
        const FVector Travel = (LocalEnd - LocalStart);
        FVector N = TM.InverseTransformVectorNoScale(bRay ? FVector(Best.ImpactNormal) : FVector(Best.Normal)).GetSafeNormal();
        if (FVector::DotProduct(N, Travel) > 0) N = -N; // two-sided faces: the normal faces against the travel, as in the rules
        TSharedRef<FJsonObject> H = MakeShared<FJsonObject>();
        H->SetNumberField(TEXT("distance_mm"), (Best.bStartPenetrating ? 0.0 : Best.Distance) * 10.0);
        H->SetArrayField(TEXT("normal"), Arr(N));
        H->SetArrayField(TEXT("impact_mm"), Arr(TM.InverseTransformPosition(FVector(Best.ImpactPoint)) * 10.0));
        H->SetBoolField(TEXT("start_penetrating"), Best.bStartPenetrating);
        H->SetStringField(TEXT("component"), FString::Printf(TEXT("%s@%s%s"), *BestC->GetName(), *GetNameSafe(BestC->GetOwner()),
                                                            BestC->ComponentHasTag(TEXT("SCHullCollision")) ? TEXT("#hull") : TEXT("")));
        H->SetNumberField(TEXT("face"), Best.FaceIndex);
        Out->SetObjectField(TEXT("hit"), H);
        return Out;
    }
    bool Write(FString& Error) const
    {
        TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
        Root->SetStringField(TEXT("version"), TEXT("contact-gate-unreal-v1"));
        TArray<TSharedPtr<FJsonValue>> Unposed;
        for (int32 I = 0; I < 2; ++I)
            for (const FString& A : Frames[I].Unposed)
            {
                TSharedRef<FJsonObject> U = MakeShared<FJsonObject>();
                U->SetStringField(TEXT("frame"), Frames[I].Name);
                U->SetStringField(TEXT("aperture"), A);
                Unposed.Add(MakeShared<FJsonValueObject>(U));
            }
        Root->SetArrayField(TEXT("unposed"), Unposed);
        TArray<TSharedPtr<FJsonValue>> Transforms;
        for (int32 I = 0; I < 2; ++I)
            if (const ASCVehicle* V = Frames[I].Actor.Get())
            {
                TSharedRef<FJsonObject> T = MakeShared<FJsonObject>();
                T->SetStringField(TEXT("frame"), Frames[I].Name);
                T->SetStringField(TEXT("actor"), V->GetName());
                T->SetStringField(TEXT("transform"), V->GetActorTransform().ToString());
                T->SetNumberField(TEXT("primitives"), Frames[I].Prims.Num());
                Transforms.Add(MakeShared<FJsonValueObject>(T));
            }
        Root->SetArrayField(TEXT("frames"), Transforms);
        Root->SetArrayField(TEXT("outcomes"), Outcomes);
        FString Text;
        FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
        if (!FFileHelper::SaveStringToFile(Text, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) { Error = TEXT("cannot write ") + OutPath; return false; }
        return true;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCContactGateTest, "UnrealCitizen.Contact.Gate", Flags)
bool FUCContactGateTest::RunTest(const FString&)
{
    const TSharedRef<FGate> S = MakeShared<FGate>();
    FParse::Value(FCommandLine::Get(), TEXT("UCContactRules="), S->RulesPath);
    FParse::Value(FCommandLine::Get(), TEXT("UCContactOut="), S->OutPath);
    if (UUCSettings::Get()->ResolveScenario().IsEmpty() || S->RulesPath.IsEmpty() || S->OutPath.IsEmpty())
    {
        AddInfo(TEXT("UCCONTACT skipped: start the editor with -Scenario=c2_hangar -UCContactRules=<rules.json> -UCContactOut=<unreal.json>"));
        return true;
    }
    FString Error;
    if (!S->Load(Error))
    {
        AddError(Error);
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(Map));
    Do([] { StartPIE(); });
    Step(this, TEXT("the scenario running with its vehicle and environment"), 900, [S] {
        UWorld* W = PieWorld();
        const UUCScenarioSubsystem* Sc = W ? UUCScenarioSubsystem::Get(W) : nullptr;
        const USCViewerSubsystem* V = W ? USCViewerSubsystem::Get(W) : nullptr;
        if (!Sc || Sc->GetState() != UUCScenarioSubsystem::EState::Running || !V || !V->GetVehicle() || !V->GetEnvironment()) return false;
        S->World = W;
        S->Frames[0].Name = TEXT("vehicle");
        S->Frames[0].Actor = V->GetVehicle();
        S->Frames[1].Name = TEXT("environment");
        S->Frames[1].Actor = V->GetEnvironment();
        return true;
    });
    Wait(5.0);
    Do([S] {
        const TSharedPtr<FJsonObject> Apertures = S->Script->GetObjectField(TEXT("apertures"));
        for (FGateFrame& F : S->Frames)
        {
            F.Collect(S->Log);
            F.MapDoors(Apertures->GetArrayField(F.Name), S->Log);
        }
    });
    Step(this, TEXT("every query group posed and run"), 3600, [S] { return S->Advance(); });
    Do([this, S] {
        FString Error;
        TestTrue(TEXT("Unreal outcomes written"), S->Write(Error));
        if (!Error.IsEmpty()) AddError(Error);
        TArray<FString> Lines;
        S->Log.ParseIntoArrayLines(Lines);
        for (const FString& L : Lines) AddInfo(L);
        AddInfo(FString::Printf(TEXT("UCCONTACT_DONE queries=%d hits=%d groups=%d query_seconds=%.2f out=%s"), S->Outcomes.Num(), S->Hits,
                                S->Groups.Num(), S->QuerySeconds, *S->OutPath));
        TestEqual(TEXT("an outcome per query"), S->Outcomes.Num(), int32(S->Script->GetArrayField(TEXT("queries")).Num()));
        GEditor->RequestEndPlayMap();
    });
    Step(this, TEXT("PIE ended"), 60, [] { return PieWorld() == nullptr; });
    return true;
}
#endif
