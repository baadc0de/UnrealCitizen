// WP-N6b: the Contact gate's Unreal half (docs/04-persistent-universe.md section 6). In a prepared scenario (the editor
// started with -Scenario=c2_hangar) one PIE client runs the script that `uc-bot --contact-gate` wrote for the scenario's
// simulation packs, through Unreal collision on the prepared levels, and writes Unreal's outcomes for
// `uc-bot --contact-compare`:
//   UnrealCitizen.Contact.Gate   -UCContactRules=<rules.json> -UCContactOut=<unreal.json> -UCContactRun=<id>
// The output names the run id and the script's pack digests (the comparison refuses outcomes for another script).
// WP-F10 §5: -ScenarioRecord=<record> (read by the scenario subsystem) and -UCContactEnvironment=<i> (default the record's
// start) pick the record and its environment: a non-start environment's level is loaded in place of the start one. Before
// any probe each frame's streaming level must have loaded the record's package (the pilot's level, environments[i].level);
// the output records the record, the environment's source, level and level digest and the streamed packages. With
// -UCContactPads=<file> (the fixed pads: id, pack origin mm, up ppm) each is traced from 1 m above its mapped origin down
// its up axis against the environment frame's pawn-blocking primitives (the floor witness, WP-F10 §6 step 1): pad_floor,
// each with the hit component, its tags and the hit placement's origin (an instance's for an instanced component) in pack
// millimetres; `scviewer pad-set --floor-witness` judges them against the authored floor under each pad.
// A query sees the collision class the pack represents: the primitives of the frame's actor tree (its attached part
// actors, not riders or other vehicles) that block the pawn channel; the hull set is the root colliders
// (SCHullCollision), the deck set the others, the walk set the pawn rule (the deck, plus the hull outside the physics
// grid). Pack millimetres map to the frame actor's local centimetres (the same X-forward, Y-right, Z-up axes).
// Each door goes to an aperture by placement entity name, else by geometry: the aperture whose closed collision centre
// lies within 25 cm of the centre of the door's own collision. Before its queries run, each group's doors are played
// to the query's state through the game's door path (fenced, WP-N5b). WP-G1's gangway ground stop is held off, because
// the pack carries the authored endpoint. Then each aperture's state is checked: the door at its state and the clip layer
// that drives it stopped at its end (the distance of its own collision box from the pack's endpoint box is logged as a
// diagnostic, not gating: parts riding a door's frame can differ in membership). A clip aperture without a door (the landing gear,
// `<clip owner>/<fragment>`) is never posed; it counts as open only while its own clips are presented at their last
// frames. An aperture that is unmatched, does not play, stays mismatched after the retries or is not at its endpoint
// is reported unposed for that group: the comparison counts the queries near it as uncovered.
// Skipped (with a note) without a scenario or a script.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "SCClipCatalog.h"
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
#include "UCStreamedLevel.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* ViewerMap = TEXT("/Game/Maps/Viewer");

/** The PIE resting witness for one gear point (Astra r4 of PR #107, finding 10): `SunkMm` its depth below the posed surface
 *  (unset: no surface within 1 m). The lowest gear point, which defines the resting height, must have a surface hit; any
 *  point may lie at most 2 mm below the surface. Empty when it passes. */
FString GearProblem(int32 Placement, int32 Index, int32 Lowest, TOptional<double> SunkMm)
{
    if (!SunkMm.IsSet())
        return Index == Lowest ? FString::Printf(TEXT("placement %d's lowest gear point %d has no posed surface under it (no hit within 1 m)"), Placement, Index)
                               : FString();
    if (*SunkMm > 2.0) return FString::Printf(TEXT("placement %d's gear point %d lies %.2f mm below the surface (at most 2 mm)"), Placement, Index, *SunkMm);
    return FString();
}
constexpr float DoorSpeed = 8.f;  // clip-rate scale for posing (the endpoint, not the motion, is compared)
constexpr int32 SettleFrames = 3; // frames after the last door stops before the queries run
/** The floor witness's trace (WP-F10 §6, review r2/r3), in centimetres along the pad's up axis: from 1 m above the pad
 *  origin to past the deepest floor pad-set accepts (`pad_floor::DEPTH_M`, 1 m below the plane), plus the witness's
 *  2 cm tolerance and a 1 cm margin, so a valid floor at that depth is hit, not missed. */
constexpr double FloorTraceAboveCm = 100.0;
constexpr double FloorTraceBelowCm = 100.0 + 2.0 + 1.0;
void FloorTraceSegment(const FVector& Origin, const FVector& Up, FVector& Start, FVector& End)
{
    Start = Origin + Up * FloorTraceAboveCm;
    End = Origin - Up * FloorTraceBelowCm;
}
constexpr int32 MaxRounds = 4;    // posing rounds per group (a door's item-port links can move another door)
constexpr double MatchCm = 25.0; // a SOC placement door: the aperture whose closed collision centre is within this of its own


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
            // The frame's own part actors (plain actors a prepared level attaches); riders, other vehicles, cargo, docks are not
            // this frame's collision.
            TArray<AActor*> Attached;
            Actors[I]->GetAttachedActors(Attached, false);
            for (const AActor* A : Attached)
                if (A && A->GetClass() == AActor::StaticClass()) Actors.AddUnique(A);
                else if (A) Classes.FindOrAdd(TEXT("excluded ") + A->GetClass()->GetName())++;
        }
        Log += FString::Printf(TEXT("UCCONTACT_FRAME %s actor=%s actors=%d primitives=%d transform=%s\n"), *Name, *Actor->GetName(), Actors.Num(),
                               Prims.Num(), *Actor->GetActorTransform().ToString());
        // The presented clip layers (a prepared level saves them): what the frame shows before any door is posed.
        if (const USCClipCatalog* Catalog = Actor->ClipCatalog)
            for (const FSCClipPlayback& P : Actor->HeldPlayback)
                if (Catalog->Clips.IsValidIndex(P.Clip))
                {
                    const FSCImportedClip& C = Catalog->Clips[P.Clip];
                    FString Frags;
                    for (const FSCClipFragment& F : C.Fragments)
                        for (const FName T : F.FragmentTags) Frags += F.Fragment.ToString() + TEXT(":") + T.ToString() + TEXT(" ");
                    Log += FString::Printf(TEXT("UCCONTACT_HELD %s clip=%s owner=%s frame=%.1f last=%d speed=%.2f targeted=%d rig=%s fragments=%s\n"), *Name,
                                           *C.Id.ToString(), *C.Owner, P.Frame, C.LastFrame, P.Speed, P.bTargeted,
                                           P.TargetRig.IsValid() ? *P.TargetRig->OwnerEntity : TEXT("-"), *Frags);
                }
        Classes.KeySort(TLess<FString>());
        for (const auto& [K, N] : Classes) Log += FString::Printf(TEXT("UCCONTACT_PRIMS %s %s=%d\n"), *Name, *K, N);
    }
    /** The exact world box of the collision triangles of the primitives a rig carries (its own colliders). */
    FBox RigBox(const USCRigComponent* Rig) const
    {
        FBox Box(ForceInit);
        for (const FPrim& P : Prims)
        {
            UPrimitiveComponent* C = P.C.Get();
            const UBodySetup* Body = C && C->IsAttachedTo(Rig) ? C->GetBodySetup() : nullptr;
            if (!Body) continue;
            const FTransform TM = C->GetComponentTransform();
            for (const auto& Geometry : Body->TriMeshGeometries)
            {
                if (!Geometry) continue;
                for (int32 T = 0; T < Geometry->Elements().GetNumTriangles(); ++T)
                {
                    Chaos::FTriangle Triangle;
                    int32 V0, V1, V2;
                    Geometry->GetTransformedTriangle(T, Chaos::FRigidTransform3::Identity, Triangle, V0, V1, V2);
                    for (int32 K = 0; K < 3; ++K) Box += TM.TransformPosition(FVector(Triangle[K]));
                }
            }
        }
        return Box;
    }
    TMap<FString, TSharedPtr<FJsonObject>> ApertureRefs; // id -> the script's aperture
    TArray<TPair<FString, FBox>> UnmatchedBoxes;          // doors without an aperture: their own collision box, frame-local cm
    /** Each door goes to an aperture: by its placement's entity name (the nearest of that name), else the aperture whose
     *  closed collision centre is within MatchCm of the centre of the door's own collision. */
    void MapDoors(const TArray<TSharedPtr<FJsonValue>>& Apertures, FString& Log)
    {
        const ASCVehicle* V = Actor.Get();
        const FTransform TM = V->GetActorTransform();
        for (const TSharedPtr<FJsonValue>& A : Apertures) ApertureRefs.Add(A->AsObject()->GetStringField(TEXT("id")), A->AsObject());
        for (int32 D = 0; D < V->Doors.Num(); ++D)
        {
            const USCRigComponent* Rig = V->Doors[D].Rig;
            if (!Rig) continue;
            const FBox Own = RigBox(Rig);
            const FVector Here = Own.IsValid ? Own.GetCenter() : Rig->GetSocketLocation(V->Doors[D].Joint);
            FString Best;
            double BestDist = TNumericLimits<double>::Max();
            // A door of the root itself is the clip aperture `<owner>/<fragment>` of its rig's owner and its fragment.
            for (const TSharedPtr<FJsonValue>& A : Apertures)
            {
                FString Owner, Fragment;
                const FString Id = A->AsObject()->GetStringField(TEXT("id"));
                if (Id.Split(TEXT("/"), &Owner, &Fragment, ESearchCase::CaseSensitive, ESearchDir::FromEnd) &&
                    Owner.Equals(Rig->OwnerEntity, ESearchCase::IgnoreCase) && Fragment == V->Doors[D].Fragment.ToString())
                {
                    Best = Id;
                    BestDist = 0;
                }
            }
            for (const TSharedPtr<FJsonValue>& A : Best.IsEmpty() ? Apertures : TArray<TSharedPtr<FJsonValue>>())
            {
                const TSharedPtr<FJsonObject> O = A->AsObject();
                if (!O->GetStringField(TEXT("name")).Equals(Rig->OwnerEntity, ESearchCase::IgnoreCase)) continue;
                const TSharedPtr<FJsonValue> Center = O->TryGetField(TEXT("center_mm"));
                const double Dist = Center && !Center->IsNull() ? FVector::Dist(TM.TransformPosition(Vec(Center) / 10.0), Here) : 0.0;
                if (Dist < BestDist) { BestDist = Dist; Best = O->GetStringField(TEXT("id")); }
            }
            for (const TSharedPtr<FJsonValue>& A : Best.IsEmpty() ? Apertures : TArray<TSharedPtr<FJsonValue>>())
            {
                const TSharedPtr<FJsonObject> O = A->AsObject();
                const TSharedPtr<FJsonValue> Center = O->TryGetField(TEXT("center_mm"));
                // A clip aperture (`<owner>/<fragment>`) is matched by owner and fragment only, never by geometry.
                if (!Center || Center->IsNull() || O->GetStringField(TEXT("name")).Contains(TEXT("/"))) continue;
                const double Dist = FVector::Dist(TM.TransformPosition(Vec(Center) / 10.0), Here);
                if (Dist <= MatchCm && Dist < BestDist) { BestDist = Dist; Best = O->GetStringField(TEXT("id")); }
            }
            if (Best.IsEmpty())
            {
                Log += FString::Printf(TEXT("UCCONTACT_DOOR %s door=%d entity=%s unmatched (left as it is)\n"), *Name, D, *Rig->OwnerEntity);
                const FBox Box = RigBox(Rig);
                UnmatchedBoxes.Emplace(Rig->OwnerEntity, Box.IsValid ? Box.InverseTransformBy(TM) : Rig->Bounds.GetBox().InverseTransformBy(TM));
                continue;
            }
            ApertureDoors.FindOrAdd(Best).Add(D);
            Log += FString::Printf(TEXT("UCCONTACT_DOOR %s door=%d entity=%s aperture=%s distance_cm=%.1f open=%d\n"), *Name, D, *Rig->OwnerEntity,
                                   *Best, BestDist, V->IsDoorOpen(D));
        }
        for (const TSharedPtr<FJsonValue>& A : Apertures)
        {
            const TSharedPtr<FJsonObject> O = A->AsObject();
            const FString Id = O->GetStringField(TEXT("id"));
            if (ApertureDoors.Contains(Id)) continue;
            // A clip-driven aperture without a door (the landing gear) is named `<clip owner>/<fragment>` and opened by
            // its tag: exactly the catalog clips of that owner and fragment carrying the tag, never any clip with the tag.
            FString Owner, Fragment, Tag;
            if (Id.Split(TEXT("/"), &Owner, &Fragment, ESearchCase::CaseSensitive, ESearchDir::FromEnd) && O->TryGetStringField(TEXT("open_tag"), Tag) &&
                V->ClipCatalog)
                for (int32 ClipIndex = 0; ClipIndex < V->ClipCatalog->Clips.Num(); ++ClipIndex)
                {
                    const FSCImportedClip& Clip = V->ClipCatalog->Clips[ClipIndex];
                    if (!Clip.Bindings.IsEmpty() && Clip.Owner.Equals(Owner, ESearchCase::IgnoreCase) &&
                        Clip.Fragments.ContainsByPredicate([&](const FSCClipFragment& F) {
                            return F.Fragment.ToString().Equals(Fragment, ESearchCase::IgnoreCase) && F.FragmentTags.Contains(FName(*Tag));
                        }))
                        ApertureClips.FindOrAdd(Id).Add(ClipIndex);
                }
            if (const TArray<int32>* Clips = ApertureClips.Find(Id))
            {
                Log += FString::Printf(TEXT("UCCONTACT_APERTURE %s %s clips=%d (owner %s, fragment %s, tag %s)\n"), *Name, *Id, Clips->Num(), *Owner,
                                       *Fragment, *Tag);
                continue;
            }
            Unposed.Add(Id);
            Log += FString::Printf(TEXT("UCCONTACT_APERTURE %s %s no door and no clip of its own: uncovered\n"), *Name, *Id);
        }
    }
    TMap<FString, TArray<int32>> ApertureClips; // clip-driven aperture -> the clips (catalog indices) of its owner and fragment
    /** Plays each door not yet at its target (every door once, to land on its clip's endpoint). Clip-driven apertures are
     *  not posed: their presented state is checked (GroupUnposed). */
    void Pose(const TSet<FString>& Open, bool bAll, TSet<FString>& Failed, FString& Log)
    {
        ASCVehicle* V = Actor.Get();
        for (const auto& [Aperture, Doors] : ApertureDoors)
        {
            if (Failed.Contains(Aperture)) continue;
            const bool bWant = Open.Contains(Aperture);
            for (const int32 D : Doors)
            {
                const bool bThere = V->IsDoorOpen(D) == bWant;
                if (!bAll && Played.Contains(D) && bThere) continue;
                // A door already in the target state is played locally to its clip's endpoint (the registrar's value stays
                // true); a change goes through the door's fence (WP-N5b), else the registrar presents its own value back.
                if (!(bThere ? V->PlayDoor(D, bWant, DoorSpeed) : V->FencedDoorPlay(D, bWant, NAME_None, false, DoorSpeed)))
                {
                    Failed.Add(Aperture);
                    Log += FString::Printf(TEXT("UCCONTACT_APERTURE %s %s door %d did not play\n"), *Name, *Aperture, D);
                    continue;
                }
                Played.Add(D);
            }
        }
    }
    /** The door's latest clip layer that drives it has stopped at its end: the last frame played forwards, the first played
     *  backwards (a reversible door closing). No layer at all is no endpoint. */
    bool DoorAtEnd(int32 D) const
    {
        const ASCVehicle* V = Actor.Get();
        const FSCClipPlayback* Last = nullptr;
        for (const TArray<FSCClipPlayback>* Layers : {&V->Playback, &V->HeldPlayback})
            for (const FSCClipPlayback& P : *Layers)
                if (V->ClipDrivesDoor(D, P.Clip) && (!P.bTargeted || P.TargetRig.Get() == V->Doors[D].Rig) && (!Last || P.Order > Last->Order)) Last = &P;
        if (!Last || !V->ClipCatalog || !V->ClipCatalog->Clips.IsValidIndex(Last->Clip)) return false;
        const double End = Last->Speed >= 0 ? double(V->ClipCatalog->Clips[Last->Clip].LastFrame) : 0.0;
        return FMath::IsNearlyEqual(Last->Frame, End, 0.01);
    }
    /** The apertures of this group whose state is not established: unposed for every group (no door, no clip), doors that
     *  did not play, are still mismatched, or whose driving clip layer has not stopped at its end (DoorAtEnd),
     *  and a clip-driven aperture wanted closed (never posed) or whose clips are not presented at their last frames. */
    TSet<FString> GroupUnposed(const TSet<FString>& Open, const TSet<FString>& Failed, FString& Log, double& WorstCm) const
    {
        const ASCVehicle* V = Actor.Get();
        const FTransform TM = V->GetActorTransform();
        TSet<FString> Out = Unposed;
        Out.Append(Failed);
        for (const auto& [Aperture, Doors] : ApertureDoors)
        {
            if (Out.Contains(Aperture)) continue;
            const bool bWant = Open.Contains(Aperture);
            FBox Own(ForceInit);
            bool bState = true, bAtEnd = true;
            for (const int32 D : Doors)
            {
                bState &= V->IsDoorOpen(D) == bWant;
                bAtEnd &= DoorAtEnd(D);
                if (const USCRigComponent* Rig = V->Doors[D].Rig) Own += RigBox(Rig);
            }
            // Diagnostic only: the distance between the centre of the door's own collision box and the pack's endpoint box.
            // Their membership can differ (parts riding the door's frame), so it does not decide.
            const TSharedPtr<FJsonObject>* Ref = ApertureRefs.Find(Aperture);
            const TSharedPtr<FJsonValue> Center = Ref ? (*Ref)->TryGetField(bWant ? TEXT("open_center_mm") : TEXT("center_mm")) : nullptr;
            const double Off = Own.IsValid && Center && !Center->IsNull() ? FVector::Dist(TM.TransformPosition(Vec(Center) / 10.0), Own.GetCenter()) : -1;
            if (!bState || !bAtEnd)
            {
                Out.Add(Aperture);
                Log += FString::Printf(TEXT("UCCONTACT_UNPOSED %s %s want_open=%d state=%d at_end=%d box_offset_cm=%.2f\n"), *Name, *Aperture, bWant, bState,
                                       bAtEnd, Off);
            }
            else
            {
                WorstCm = FMath::Max(WorstCm, Off);
                const FBox Local = Own.IsValid ? Own.InverseTransformBy(TM) : FBox(ForceInit);
                Log += FString::Printf(TEXT("UCCONTACT_POSED %s %s want_open=%d box_offset_cm=%.2f box_mm=%s\n"), *Name, *Aperture, bWant, Off,
                                       *FString::Printf(TEXT("[%.0f %.0f %.0f]..[%.0f %.0f %.0f]"), Local.Min.X * 10, Local.Min.Y * 10, Local.Min.Z * 10,
                                                        Local.Max.X * 10, Local.Max.Y * 10, Local.Max.Z * 10));
            }
        }
        for (const auto& [Aperture, Clips] : ApertureClips)
        {
            bool bPresented = Open.Contains(Aperture);
            for (const int32 Clip : Clips)
                bPresented &= V->HeldPlayback.ContainsByPredicate([&](const FSCClipPlayback& P) {
                    return P.Clip == Clip && !P.bTargeted && FMath::IsNearlyEqual(P.Frame, double(V->ClipCatalog->Clips[Clip].LastFrame));
                });
            if (!bPresented)
            {
                Out.Add(Aperture);
                Log += FString::Printf(TEXT("UCCONTACT_UNPOSED %s %s want_open=%d (a clip aperture is checked as presented, never posed)\n"), *Name,
                                       *Aperture, Open.Contains(Aperture));
            }
        }
        return Out;
    }
    bool Playing() const
    {
        const ASCVehicle* V = Actor.Get();
        for (const auto& [Aperture, Doors] : ApertureDoors)
            for (const int32 D : Doors)
                if (V->IsDoorPlaying(D) || V->IsDoorGrantPending(D)) return true;
        return false;
    }
    /** WP-G1 stops an opening gangway where it meets the ground; the pack carries the authored endpoint, so the stop is held
     *  off while the gate poses this frame's doors (restored afterwards). */
    TMap<int32, TArray<FSCShipDoorGroundProbes>> HeldProbes;
    void HoldGroundStops()
    {
        ASCVehicle* V = Actor.Get();
        for (int32 I = 0; I < V->ShipDoors.Num(); ++I)
            if (!V->ShipDoors[I].GroundProbes.IsEmpty()) HeldProbes.Add(I, MoveTemp(V->ShipDoors[I].GroundProbes));
    }
    void RestoreGroundStops()
    {
        if (ASCVehicle* V = Actor.Get())
            for (auto& [I, Probes] : HeldProbes)
                if (V->ShipDoors.IsValidIndex(I)) V->ShipDoors[I].GroundProbes = MoveTemp(Probes);
        HeldProbes.Reset();
    }
    int32 Mismatched(const TSet<FString>& Open, const TSet<FString>& Failed) const
    {
        int32 N = 0;
        const ASCVehicle* V = Actor.Get();
        for (const auto& [Aperture, Doors] : ApertureDoors)
            if (!Unposed.Contains(Aperture) && !Failed.Contains(Aperture))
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
    TSet<FString> Failed;           // this group's apertures whose doors did not play
    TSet<FString> GroupUnposed;     // this group's apertures whose state is not established (its queries near them: uncovered)
    double WorstEndpointCm = 0;     // the largest endpoint offset among the apertures that were established
    FString RunId;
    /** WP-F10 §5: the record's environment the gate probes (-UCContactEnvironment=<i>, default the start), its source and
     *  level, the level digest the record holds, and the packages the two frames' streaming levels loaded. */
    int32 EnvironmentIndex = INDEX_NONE;
    FString EnvironmentSource, EnvironmentLevel, EnvironmentDigest, VehicleLevel, VehicleDigest, RecordFile;
    FString StreamedPackages[2];
    /** WP-F8 §8 (findings r9-3, r10-11, r11-11, r12-3): the record's vehicles[] entry and placement the gate probes
     *  (-UCContactVehicle=<i>, -UCContactPlacement=<id or -1>; absent: the pilot's, for old callers), the placement's resting
     *  transform (-UCContactResting=<file>, uc-bot --resting) and the test-only override handing it the pilot's actor. */
    int32 VehicleIndex = INDEX_NONE, PlacementId = INDEX_NONE;
    bool bPlacementGiven = false, bOverridePilot = false, bLoadRequested = false;
    FString RestingPath;
    /** WP-F10 §6 step 1, the floor witness (-UCContactPads=<file>: the environment's fixed pads, their pack origin in
     *  millimetres and up axis in ppm): a trace from 1 m above each mapped origin down its up axis against the
     *  environment frame's pawn-blocking primitives; the distance of the first hit below the pad plane. */
    FString PadsPath;
    TArray<TSharedPtr<FJsonValue>> PadFloor;
    void FloorWitness(FString& OutLog)
    {
        FString Text;
        TSharedPtr<FJsonObject> Root;
        const FGateFrame& F = Frames[1];
        if (PadsPath.IsEmpty() || !F.Actor.IsValid() || !FFileHelper::LoadFileToString(Text, *PadsPath) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root)
            return;
        const FTransform TM = F.Actor->GetActorTransform();
        FCollisionQueryParams Params(SCENE_QUERY_STAT(UCContactFloor), true);
        for (const TSharedPtr<FJsonValue>& V : Root->GetArrayField(TEXT("pads")))
        {
            const TSharedPtr<FJsonObject> P = V->AsObject();
            const FVector Origin = TM.TransformPosition(Vec(P->TryGetField(TEXT("origin_mm"))) / 10.0);
            const FVector Up = TM.TransformVectorNoScale(Vec(P->TryGetField(TEXT("up_ppm")))).GetSafeNormal();
            FVector Start, End;
            FloorTraceSegment(Origin, Up, Start, End);
            double Best = TNumericLimits<double>::Max();
            const UPrimitiveComponent* BestC = nullptr;
            int32 BestItem = INDEX_NONE;
            for (const FGateFrame::FPrim& Prim : F.Prims)
            {
                UPrimitiveComponent* C = Prim.C.Get();
                FHitResult Hit;
                if (C && C->LineTraceComponent(Hit, Start, End, Params) && Hit.Distance < Best)
                {
                    Best = Hit.Distance;
                    BestC = C;
                    BestItem = Hit.Item;
                }
            }
            // The hit primitive as the importer keeps its source placement (owner decision 2026-12-01: the verdict,
            // `scviewer pad-set --floor-witness`, names the authored floor it must be): its tags (the mesh asset) and its
            // placement origin in the environment's frame (pack millimetres), an instanced component's hit instance's.
            TArray<TSharedPtr<FJsonValue>> Tags;
            bool bPlaced = false;
            FVector PlacedMm = FVector::ZeroVector;
            if (BestC)
            {
                for (const FName& Tag : BestC->ComponentTags) Tags.Add(MakeShared<FJsonValueString>(Tag.ToString()));
                FTransform Placement;
                if (const auto* ISM = Cast<UInstancedStaticMeshComponent>(BestC))
                    bPlaced = BestItem != INDEX_NONE && ISM->GetInstanceTransform(BestItem, Placement, /*bWorldSpace*/ true);
                else
                {
                    Placement = BestC->GetComponentTransform();
                    bPlaced = true;
                }
                if (bPlaced) PlacedMm = TM.InverseTransformPosition(Placement.GetLocation()) * 10.0;
            }
            const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetStringField(TEXT("id"), P->GetStringField(TEXT("id")));
            O->SetBoolField(TEXT("hit"), BestC != nullptr);
            O->SetNumberField(TEXT("below_plane_cm"), BestC ? Best - 100.0 : 0.0);
            O->SetStringField(TEXT("component"), GetNameSafe(BestC));
            O->SetArrayField(TEXT("tags"), Tags);
            O->SetNumberField(TEXT("item"), BestItem);
            if (bPlaced) O->SetArrayField(TEXT("placement_mm"), Arr(PlacedMm));
            O->SetArrayField(TEXT("origin_cm"), Arr(Origin));
            PadFloor.Add(MakeShared<FJsonValueObject>(O));
            OutLog += FString::Printf(TEXT("UCCONTACT_PAD_FLOOR %s origin_cm=%s hit=%d below_plane_cm=%.3f component=%s item=%d placement_mm=%s\n"),
                                      *P->GetStringField(TEXT("id")), *Origin.ToString(), BestC != nullptr, BestC ? Best - 100.0 : 0.0,
                                      *GetNameSafe(BestC), BestItem, bPlaced ? *PlacedMm.ToString() : TEXT("none"));
        }
    }
    /** WP-F8 §8 (findings r11-11, r12-3): with a placement, two observations of the actor the gate probes, before any
     *  probe: its placement binding (ASCVehicle::ScenarioPlacement, set by the scenario when it loaded the ship) equal to
     *  the selected id; and its pose against the placement's resting transform (uc-bot --resting, in the environment's
     *  frame): the root within 2 cm and each axis within 0.1° of it, farther than that from every other placement of the
     *  same vehicle, and each gear point, carried by the observed transform, at most 2 mm below the environment's surface
     *  under it (a trace down from 1 m above against the environment frame's primitives). Empty: none, or no placement. */
    FString PlacementProblem(FString& OutLog) const
    {
        if (PlacementId == INDEX_NONE) return FString();
        const ASCVehicle* Ship = Cast<ASCVehicle>(Frames[0].Actor.Get());
        const AActor* Env = Frames[1].Actor.Get();
        if (!Ship || !Env) return TEXT("no vehicle or environment actor to check");
        if (Ship->ScenarioPlacement != PlacementId)
            return FString::Printf(TEXT("the probed ship is bound to placement %d, not the selected %d"), Ship->ScenarioPlacement, PlacementId);
        FString Text;
        TSharedPtr<FJsonObject> Root;
        if (RestingPath.IsEmpty() || !FFileHelper::LoadFileToString(Text, *RestingPath) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root || !Root->HasTypedField<EJson::Object>(TEXT("resting")))
            return FString::Printf(TEXT("no resting transform for placement %d (-UCContactResting=%s)"), PlacementId, *RestingPath);
        const FTransform EnvTM = Env->GetActorTransform();
        const FTransform Rel = Ship->GetActorTransform().GetRelativeTransform(EnvTM);
        const FVector Tmm = Rel.GetTranslation() * 10.0;
        auto Within = [&](const TSharedPtr<FJsonObject>& R, double& OutMm, double& OutDeg) {
            OutMm = (Tmm - Vec(R->TryGetField(TEXT("t_mm")))).Size();
            OutDeg = 0;
            const TArray<TSharedPtr<FJsonValue>>& Axes = R->GetArrayField(TEXT("axes"));
            for (int32 J = 0; J < 3 && J < Axes.Num(); ++J)
            {
                FVector Unit = FVector::ZeroVector;
                Unit[J] = 1.0;
                const FVector Obs = Rel.GetRotation().RotateVector(Unit);
                const double Cos = FMath::Clamp(FVector::DotProduct(Obs.GetSafeNormal(), Vec(Axes[J]).GetSafeNormal()), -1.0, 1.0);
                OutDeg = FMath::Max(OutDeg, FMath::RadiansToDegrees(FMath::Acos(Cos)));
            }
            return OutMm <= 20.0 && OutDeg <= 0.1;
        };
        const TSharedPtr<FJsonObject> Sel = Root->GetObjectField(TEXT("resting"));
        double Mm = 0, Deg = 0;
        const bool bAt = Within(Sel, Mm, Deg);
        OutLog += FString::Printf(TEXT("UCCONTACT_PLACEMENT placement=%d binding=%d observed_mm=%s resting_mm=%s offset_mm=%.3f angle_deg=%.4f\n"), PlacementId,
                                  Ship->ScenarioPlacement, *Tmm.ToString(), *Vec(Sel->TryGetField(TEXT("t_mm"))).ToString(), Mm, Deg);
        if (!bAt)
            return FString::Printf(TEXT("placement %d's ship is %.1f mm and %.3f° from its resting transform (2 cm, 0.1°): its spawn does not rest it on its "
                                        "gear (a finding for F7)"), PlacementId, Mm, Deg);
        for (const TSharedPtr<FJsonValue>& O : Root->GetArrayField(TEXT("others")))
            if (double OMm = 0, ODeg = 0; Within(O->AsObject(), OMm, ODeg))
                return FString::Printf(TEXT("placement %d's ship also matches placement %d's resting transform: the placements cannot be told apart"),
                                       PlacementId, int32(O->AsObject()->GetNumberField(TEXT("placement"))));
        const FVector Up = EnvTM.TransformVectorNoScale(FVector::UpVector).GetSafeNormal();
        FCollisionQueryParams Params(SCENE_QUERY_STAT(UCContactGear), true);
        int32 Index = 0;
        const int32 Lowest = int32(Sel->GetNumberField(TEXT("lowest")));
        for (const TSharedPtr<FJsonValue>& G : Sel->GetArrayField(TEXT("supports_mm")))
        {
            const FVector P = Ship->GetActorTransform().TransformPosition(Vec(G) / 10.0);
            double Best = TNumericLimits<double>::Max();
            for (const FGateFrame::FPrim& Prim : Frames[1].Prims)
                if (UPrimitiveComponent* C = Prim.C.Get())
                {
                    FHitResult Hit;
                    if (C->LineTraceComponent(Hit, P + Up * 100.0, P - Up * 100.0, Params)) Best = FMath::Min(Best, Hit.Distance);
                }
            // A missed trace is no surface, never read as a deep clearance (Astra r4 of PR #107, finding 10).
            const TOptional<double> SunkMm = Best == TNumericLimits<double>::Max() ? TOptional<double>() : TOptional<double>((100.0 - Best) * 10.0);
            OutLog += FString::Printf(TEXT("UCCONTACT_GEAR placement=%d point=%d sunk_mm=%s\n"), PlacementId, Index,
                                      SunkMm.IsSet() ? *FString::Printf(TEXT("%.3f"), *SunkMm) : TEXT("none"));
            if (FString Why = GearProblem(PlacementId, Index, Lowest, SunkMm); !Why.IsEmpty()) return Why;
            ++Index;
        }
        return FString();
    }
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
            if (Round == 0) Failed.Reset();
            F.Pose(G.Open, Round == 0 && F.Played.IsEmpty(), Failed, Log);
            bPosed = true;
            Settled = 0;
            return false;
        }
        if (F.Playing()) { Settled = 0; return false; }
        if (++Settled < SettleFrames) return false;
        const int32 Off = F.Mismatched(G.Open, Failed);
        if (Off && ++Round < MaxRounds) { bPosed = false; return false; }
        // Whatever is still not at its endpoint (a door mismatched after the retries among them) makes its queries uncovered.
        double Worst = 0;
        GroupUnposed = F.GroupUnposed(G.Open, Failed, Log, Worst);
        WorstEndpointCm = FMath::Max(WorstEndpointCm, Worst);
        Log += FString::Printf(TEXT("UCCONTACT_GROUP %d frame=%s open=%d queries=%d rounds=%d mismatched=%d unposed=%d worst_endpoint_cm=%.2f\n"), Group,
                               *F.Name, G.Open.Num(), G.Queries.Num(), Round + 1, Off, GroupUnposed.Num(), Worst);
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
        if (!GroupUnposed.IsEmpty())
        {
            TArray<TSharedPtr<FJsonValue>> Unposed;
            for (const FString& A : GroupUnposed) Unposed.Add(MakeShared<FJsonValueString>(A));
            Out->SetArrayField(TEXT("unposed"), Unposed);
        }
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
        // The component, its owner, its mesh asset (the import's first tag) and the socket it rides.
        H->SetStringField(TEXT("component"), FString::Printf(TEXT("%s@%s%s[%s|%s]"), *BestC->GetName(), *GetNameSafe(BestC->GetOwner()),
                                                            BestC->ComponentHasTag(TEXT("SCHullCollision")) ? TEXT("#hull") : TEXT(""),
                                                            BestC->ComponentTags.IsEmpty() ? TEXT("-") : *BestC->ComponentTags[0].ToString(),
                                                            *BestC->GetAttachSocketName().ToString()));
        H->SetNumberField(TEXT("face"), Best.FaceIndex);
        Out->SetObjectField(TEXT("hit"), H);
        return Out;
    }
    bool Write(FString& Error) const
    {
        TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
        Root->SetStringField(TEXT("version"), TEXT("contact-gate-unreal-v1"));
        // The run identity: the id the caller gave and the script's pack digests as read here.
        Root->SetStringField(TEXT("run"), RunId);
        Root->SetStringField(TEXT("vehicle_digest"), Script->GetObjectField(TEXT("vehicle"))->GetStringField(TEXT("digest")));
        Root->SetStringField(TEXT("environment_digest"), Script->GetObjectField(TEXT("environment"))->GetStringField(TEXT("digest")));
        Root->SetNumberField(TEXT("worst_endpoint_cm"), WorstEndpointCm);
        // WP-F10 §5: what this run probed, from the record it ran (each frame's expected level and the package its
        // streaming level loaded, checked equal before any probe).
        Root->SetStringField(TEXT("record"), RecordFile);
        const TSharedRef<FJsonObject> Env = MakeShared<FJsonObject>();
        Env->SetNumberField(TEXT("index"), EnvironmentIndex);
        Env->SetStringField(TEXT("source"), EnvironmentSource);
        Env->SetStringField(TEXT("level"), EnvironmentLevel);
        Env->SetStringField(TEXT("level_digest"), EnvironmentDigest);
        Env->SetStringField(TEXT("streamed_package"), StreamedPackages[1]);
        Root->SetObjectField(TEXT("environment"), Env);
        const TSharedRef<FJsonObject> Veh = MakeShared<FJsonObject>();
        Veh->SetStringField(TEXT("level"), VehicleLevel);
        Veh->SetStringField(TEXT("level_digest"), VehicleDigest);
        Veh->SetStringField(TEXT("streamed_package"), StreamedPackages[0]);
        Root->SetObjectField(TEXT("vehicle"), Veh);
        // WP-F8 §8: the vehicle entry and placement this run probed (the script compares them with its selection).
        Root->SetNumberField(TEXT("vehicle_index"), VehicleIndex);
        Root->SetNumberField(TEXT("placement"), PlacementId);
        Root->SetArrayField(TEXT("pad_floor"), PadFloor);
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
        // Doors with no aperture in the pack: their region is uncovered (the pack holds their rest, Unreal its presented pose).
        TArray<TSharedPtr<FJsonValue>> Unmatched;
        for (int32 I = 0; I < 2; ++I)
            for (const auto& [Entity, Box] : Frames[I].UnmatchedBoxes)
            {
                TSharedRef<FJsonObject> U = MakeShared<FJsonObject>();
                U->SetStringField(TEXT("frame"), Frames[I].Name);
                U->SetStringField(TEXT("entity"), Entity);
                U->SetArrayField(TEXT("lo_mm"), Arr(Box.Min * 10.0));
                U->SetArrayField(TEXT("hi_mm"), Arr(Box.Max * 10.0));
                Unmatched.Add(MakeShared<FJsonValueObject>(U));
            }
        Root->SetArrayField(TEXT("unmatched"), Unmatched);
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

/** Review r3: the floor trace reaches a floor at the deepest accepted depth. A floor authored 100 cm below the pad (the
 *  deepest pad-set accepts) with its collision 2 cm under that (the witness's tolerance), at 102 cm, is crossed by the
 *  segment, on an upright and on a tilted pad; the old 100 cm segment would stop short of it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCContactFloorTraceDepthTest, "UnrealCitizen.Contact.FloorTraceDepth", Flags)
bool FUCContactFloorTraceDepthTest::RunTest(const FString&)
{
    for (const FVector& Up : {FVector::UpVector, FVector(0.2, -0.1, 1.0).GetSafeNormal()})
    {
        const FVector Origin(1234.5, -678.0, 90.0);
        FVector Start, End;
        FloorTraceSegment(Origin, Up, Start, End);
        // A floor slab 1 m across, normal to the pad's up axis, its top 102 cm below the pad origin.
        const FVector FloorTop = Origin - Up * 102.0;
        const FPlane Floor(FloorTop, Up);
        const double DStart = Floor.PlaneDot(Start), DEnd = Floor.PlaneDot(End);
        TestTrue(TEXT("the segment starts above the floor"), DStart > 0.0);
        TestTrue(TEXT("the segment ends below a floor 102 cm down"), DEnd < 0.0);
        const FVector Hit = FMath::LinePlaneIntersection(Start, End, Floor);
        TestTrue(TEXT("the hit lies on the floor under the pad"), FVector::Dist(Hit, FloorTop) < 0.01);
        // The old endpoint (100 cm below) would have missed it.
        TestTrue(TEXT("a 100 cm segment stops short"), Floor.PlaneDot(Origin - Up * 100.0) > 0.0);
    }
    return true;
}

/** Astra r4 of PR #107, finding 10: the PIE resting witness requires a posed surface under the lowest gear point (a missed
 *  trace is reported, never read as clearance); another point with no surface passes; 2 mm below passes, 2.01 does not. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCContactGearProblemTest, "UnrealCitizen.Contact.GearProblem", Flags)
bool FUCContactGearProblemTest::RunTest(const FString&)
{
    TestTrue(TEXT("the lowest point with no surface"), GearProblem(0, 1, 1, TOptional<double>()).Contains(TEXT("no posed surface")));
    TestEqual(TEXT("another point with no surface"), GearProblem(0, 2, 1, TOptional<double>()), FString());
    TestEqual(TEXT("2 mm below"), GearProblem(0, 1, 1, TOptional<double>(2.0)), FString());
    TestTrue(TEXT("2.01 mm below"), GearProblem(0, 1, 1, TOptional<double>(2.01)).Contains(TEXT("below the surface")));
    TestEqual(TEXT("1 mm above"), GearProblem(0, 0, 1, TOptional<double>(-1.0)), FString());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCContactGateTest, "UnrealCitizen.Contact.Gate", Flags)
bool FUCContactGateTest::RunTest(const FString&)
{
    const TSharedRef<FGate> S = MakeShared<FGate>();
    FParse::Value(FCommandLine::Get(), TEXT("UCContactRules="), S->RulesPath);
    FParse::Value(FCommandLine::Get(), TEXT("UCContactOut="), S->OutPath);
    FParse::Value(FCommandLine::Get(), TEXT("UCContactRun="), S->RunId);
    if (UUCSettings::Get()->ResolveScenario().IsEmpty() || S->RulesPath.IsEmpty() || S->OutPath.IsEmpty())
    {
        AddInfo(TEXT("UCCONTACT skipped: start the editor with -Scenario=c2_hangar -UCContactRules=<rules.json> -UCContactOut=<unreal.json> ")
                TEXT("[-ScenarioRecord=<record> -UCContactEnvironment=<i>]"));
        return true;
    }
    FString Error;
    if (!S->Load(Error))
    {
        AddError(Error);
        return false;
    }
    FParse::Value(FCommandLine::Get(), TEXT("UCContactEnvironment="), S->EnvironmentIndex);
    FParse::Value(FCommandLine::Get(), TEXT("UCContactPads="), S->PadsPath);
    FParse::Value(FCommandLine::Get(), TEXT("UCContactVehicle="), S->VehicleIndex);
    S->bPlacementGiven = FParse::Value(FCommandLine::Get(), TEXT("UCContactPlacement="), S->PlacementId);
    if (S->bPlacementGiven && S->PlacementId < 0) S->PlacementId = INDEX_NONE;
    FParse::Value(FCommandLine::Get(), TEXT("UCContactResting="), S->RestingPath);
    FString Override;
    S->bOverridePilot = FParse::Value(FCommandLine::Get(), TEXT("UCContactActorOverride="), Override) && Override == TEXT("pilot");
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(ViewerMap));
    Do([] { StartPIE(); });
    // The scenario runs from its record (-ScenarioRecord=<path>: a prep's candidate) with its start environment and the pilot
    // ship; the gate's environment is the record's entry it names (WP-F10 §5), loaded in place of the start one when it is
    // another.
    const TSharedRef<bool> bSwitched = MakeShared<bool>(false);
    Step(this, TEXT("the scenario running with its vehicle and the gate's environment"), 900, [this, S, bSwitched] {
        UWorld* W = PieWorld();
        const UUCScenarioSubsystem* Sc = W ? UUCScenarioSubsystem::Get(W) : nullptr;
        USCViewerSubsystem* V = W ? USCViewerSubsystem::Get(W) : nullptr;
        if (Sc && (Sc->GetState() == UUCScenarioSubsystem::EState::Refused || Sc->GetState() == UUCScenarioSubsystem::EState::Failed))
        {
            AddError(FString::Printf(TEXT("the scenario did not run: %s"), *Sc->GetProblem()));
            return true;
        }
        if (!Sc || Sc->GetState() != UUCScenarioSubsystem::EState::Running || !V || !V->GetVehicle()) return false;
        const FUCPrepared& Record = Sc->GetPrepared();
        if (!*bSwitched)
        {
            *bSwitched = true;
            S->RecordFile = UUCScenarioSubsystem::RecordPath(FCommandLine::Get(), Sc->GetId());
            const int32 Start = Sc->GetScenario().StartEnvironment;
            if (S->EnvironmentIndex == INDEX_NONE) S->EnvironmentIndex = Start;
            if (!Record.Environments.IsValidIndex(S->EnvironmentIndex))
            {
                AddError(FString::Printf(TEXT("the record %s has no environments[%d]"), *S->RecordFile, S->EnvironmentIndex));
                return true;
            }
            const FUCPrepared::FEnvironmentEntry& E = Record.Environments[S->EnvironmentIndex];
            S->EnvironmentSource = E.Source;
            S->EnvironmentLevel = E.Level;
            S->EnvironmentDigest = Record.LevelDigests.FindRef(E.Level);
            // WP-F8 §8: the vehicle entry and placement probed — the caller's, else the pilot's (old callers) — and the
            // expected level and digest from that entry, never Record.VehicleLevel.
            const FUCPrepared::FPlacementEntry* Pilot = Record.Placements.FindByPredicate([](const FUCPrepared::FPlacementEntry& P) { return P.bPilot; });
            if (S->VehicleIndex == INDEX_NONE) S->VehicleIndex = Pilot ? Pilot->VehicleIndex : 0;
            if (!S->bPlacementGiven) S->PlacementId = Pilot && Pilot->VehicleIndex == S->VehicleIndex ? Pilot->Id : INDEX_NONE;
            if (!Record.Vehicles.IsValidIndex(S->VehicleIndex) ||
                (S->PlacementId != INDEX_NONE && (!Record.Placements.IsValidIndex(S->PlacementId) || Record.Placements[S->PlacementId].VehicleIndex != S->VehicleIndex)))
            {
                AddError(FString::Printf(TEXT("the record %s has no vehicles[%d] with placement %d"), *S->RecordFile, S->VehicleIndex, S->PlacementId));
                return true;
            }
            S->VehicleLevel = Record.Vehicles[S->VehicleIndex].Level;
            S->VehicleDigest = Record.LevelDigests.FindRef(S->VehicleLevel);
            if (S->EnvironmentIndex != Start)
            {
                AddInfo(FString::Printf(TEXT("UCCONTACT environment %d (%s) in place of the start %d"), S->EnvironmentIndex, *E.Source, Start));
                V->SetEnvironment(E.Source);
                return false;
            }
        }
        if (V->IsBusy() || !V->GetEnvironment()) return false;
        // WP-F8 §8: the selected placement's ship — the loaded one when its binding is that placement (the pilot's), else
        // the placement's vehicle loaded in its place by the scenario, which binds it; the test-only override keeps the
        // pilot's actor whatever was selected (the negative case: refused before any probe).
        ASCVehicle* Ship = V->GetVehicle();
        const bool bWanted = S->PlacementId == INDEX_NONE ? V->GetLoadedShipLevel() == S->VehicleLevel : Ship && Ship->ScenarioPlacement == S->PlacementId;
        if (!S->bOverridePilot && !bWanted)
        {
            if (!S->bLoadRequested)
            {
                S->bLoadRequested = true;
                FString Why = TEXT("a vehicle without a placement is the loaded one only");
                UUCScenarioSubsystem* Mut = UUCScenarioSubsystem::Get(W);
                if (S->PlacementId == INDEX_NONE || !Mut || !Mut->LoadPlacement(S->PlacementId, Why))
                {
                    AddError(FString::Printf(TEXT("vehicles[%d] placement %d cannot be probed: %s"), S->VehicleIndex, S->PlacementId, *Why));
                    return true;
                }
                AddInfo(FString::Printf(TEXT("UCCONTACT loading placement %d (vehicles[%d]) in place of the pilot's ship"), S->PlacementId, S->VehicleIndex));
            }
            return false;
        }
        S->World = W;
        S->Frames[0].Name = TEXT("vehicle");
        S->Frames[0].Actor = V->GetVehicle();
        S->Frames[1].Name = TEXT("environment");
        S->Frames[1].Actor = V->GetEnvironment();
        return true;
    });
    // Before any probe: each probed actor's streaming level loaded exactly the record's package (the pilot's level and the
    // selected environment's), not an import or another level.
    Do([this, S] {
        const FString Expected[2] = {S->VehicleLevel, S->EnvironmentLevel};
        for (int32 I = 0; I < 2; ++I)
        {
            S->StreamedPackages[I] = UCStreamedLevel::PackageOf(S->World.Get(), S->Frames[I].Actor.Get());
            AddInfo(FString::Printf(TEXT("UCCONTACT_LEVEL %s expected=%s streamed=%s digest=%s"), *S->Frames[I].Name, *Expected[I], *S->StreamedPackages[I],
                                    I == 0 ? *S->VehicleDigest : *S->EnvironmentDigest));
            if (Expected[I].IsEmpty() || S->StreamedPackages[I] != Expected[I])
            {
                AddError(FString::Printf(TEXT("the %s frame's streaming level loaded \"%s\", the record names %s: no probe runs"), *S->Frames[I].Name,
                                         *S->StreamedPackages[I], *Expected[I]));
                S->Groups.Reset(); // no query runs against another level
            }
        }
    });
    Wait(5.0);
    Do([this, S] {
        const TSharedPtr<FJsonObject> Apertures = S->Script->GetObjectField(TEXT("apertures"));
        for (FGateFrame& F : S->Frames)
        {
            if (!F.Actor.IsValid()) continue; // the run did not reach its frames (reported)
            F.Collect(S->Log);
            F.MapDoors(Apertures->GetArrayField(F.Name), S->Log);
            F.HoldGroundStops();
        }
        S->FloorWitness(S->Log); // before any door is posed: the level as presented
        // WP-F8 §8: the placement, observed (binding and resting pose), before any probe; a failure runs no query.
        if (const FString Why = S->PlacementProblem(S->Log); !Why.IsEmpty())
        {
            AddError(FString::Printf(TEXT("vehicles[%d] placement %d: %s: no probe runs"), S->VehicleIndex, S->PlacementId, *Why));
            S->Groups.Reset();
        }
    });
    Step(this, TEXT("every query group posed and run"), 3600, [S] { return S->Advance(); });
    Do([this, S] {
        FString Error;
        for (FGateFrame& F : S->Frames) F.RestoreGroundStops();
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
