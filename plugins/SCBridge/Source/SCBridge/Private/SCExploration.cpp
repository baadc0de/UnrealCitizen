// Spawn categories come from DataCore, interaction semantics from Mannequin and receiving joints.
#include "SCExploration.h"
#include "SCMeshes.h"
#include "SCVehicle.h"
#include "SCRigComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Components/PrimitiveComponent.h"
#include "Components/MeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"

const FName FSCSpawnKind::Entrance(TEXT("Entrance"));
const FName FSCSpawnKind::SeatAccess(TEXT("SeatAccess"));
const FName FSCSpawnKind::Seat(TEXT("Seat"));
const FName FSCSpawnKind::Interior(TEXT("Interior"));
const FName FSCSpawnKind::Door(TEXT("Door"));
const FName FSCSpawnKind::Hull(TEXT("Hull"));
const FName FSCSpawnKind::Selected(TEXT("Selected"));
const FName FSCSpawnKind::Hangar(TEXT("Hangar"));
const TArray<FName>& FSCSpawnKind::StartOrder()
{
    // Entrance: where the game marks one (AddEntrance). A generic DataCore Door (lockers, weapon racks,
    // bulkheads) never outranks the seat access / seat hints. Selected ("spawn where I look") is a user
    // choice, never ranked.
    static const TArray<FName> Order = {Entrance, SeatAccess, Seat, Interior, Door, Hull};
    return Order;
}
void ASCVehicle::AddSpawnPoint(FName Kind, const FString& Label, const FTransform& WorldTransform)
{
    FSCSpawnPoint Point;
    Point.Kind = Kind;
    Point.DisplayName = Label;
    Point.Transform = WorldTransform.GetRelativeTransform(GetActorTransform());
    SpawnPoints.Add(Point);
    ++SpawnRevision;
}
int32 ASCVehicle::SetSelectedSpawn(const FTransform& WorldTransform)
{
    // One user-selected location: replace, do not accumulate.
    SpawnPoints.RemoveAll([](const FSCSpawnPoint& P) { return P.Kind == FSCSpawnKind::Selected; });
    AddSpawnPoint(FSCSpawnKind::Selected, TEXT("Selected surface"), WorldTransform);
    return SpawnPoints.Num() - 1;
}
void ASCVehicle::AddItemSpawn(const FSCSceneInstance& Instance, USceneComponent* Anchor)
{
    // DataCore AttachDef.Type is the category; each type keeps its own spawn kind. The anchor's
    // transform is read in BuildExploration: helpers on rig sockets settle only after assembly.
    for (FName Kind : {FSCSpawnKind::Seat, FSCSpawnKind::SeatAccess, FSCSpawnKind::Door})
        if (Instance.ItemType.Equals(Kind.ToString(), ESearchCase::IgnoreCase))
            PendingItemSpawns.Add({Kind, Instance.EntityName, Anchor});
}
void ASCVehicle::AddEntrance(const FSCEntrance& Entrance, USceneComponent* Joint)
{
    if (Entrance.bGrounded) PendingItemSpawns.Add({FSCSpawnKind::Entrance, Entrance.Name, Joint, Entrance.Offset});
}
FBox ASCVehicle::ExplorationBounds() const
{
    FBox Box(ForceInit);
    TInlineComponentArray<UPrimitiveComponent*> Components(this);
    for (const auto* C : Components)
        if (C->IsCollisionEnabled()) Box += C->Bounds.GetBox();
    return Box.IsValid ? Box : FSCMeshes::InspectionBounds(*this);
}
void ASCVehicle::BuildExploration()
{
    Doors.Reset();
    // Item spawns first (stable order: kind:n addressing), from the assembled anchor transforms.
    TArray<FSCSpawnPoint> Items, Entrances;
    for (const auto& Pending : PendingItemSpawns)
        if (Pending.Anchor.IsValid())
        {
            FSCSpawnPoint Point;
            Point.Kind = Pending.Kind;
            Point.DisplayName = Pending.Label;
            if (Pending.Kind == FSCSpawnKind::Entrance)
            {
                // The mark hangs beside a panel or behind a ramp: TeleportToSpawn finds the floor below it.
                Point.Transform = FTransform(Pending.Offset) * Pending.Anchor->GetComponentTransform().GetRelativeTransform(GetActorTransform());
                Entrances.Add(Point);
                continue;
            }
            // Hint: the floor of the item's own geometry (bottom centre of what it carries), else its
            // anchor. Some ports sit at the vehicle origin and the item's mesh carries the offset.
            FTransform World = Pending.Anchor->GetComponentTransform();
            TArray<USceneComponent*> Parts;
            Pending.Anchor->GetChildrenComponents(true, Parts);
            // The item's box is taken in the vehicle's frame: a world box carried back into the vehicle grows by
            // the vehicle's rotation, and what is beside the seat would then count as on it.
            FBox Box(ForceInit), Local(ForceInit);
            for (const USceneComponent* Part : Parts)
                if (const auto* Primitive = Cast<UPrimitiveComponent>(Part); Primitive && Primitive->IsRegistered() && Primitive->IsCollisionEnabled())
                {
                    Box += Primitive->Bounds.GetBox();
                    Local += Primitive->CalcBounds(Primitive->GetComponentTransform().GetRelativeTransform(GetActorTransform())).GetBox();
                }
            if (Box.IsValid) World.SetLocation(FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z));
            Point.Transform = World.GetRelativeTransform(GetActorTransform());
            Point.Bounds = Local;
            // A port at the vehicle origin whose item carries no collidable geometry has no location
            // information (e.g. seat-access items whose position lives in interaction helpers): skip.
            if (!Box.IsValid && Point.Transform.GetLocation().IsNearlyZero(1))
            {
                UE_LOGF(LogTemp, Display, "EXPLORATION_SPAWN_UNLOCATED kind=%ls label=%ls", *Pending.Kind.ToString(), *Pending.Label);
                continue;
            }
            Items.Add(Point);
        }
    PendingItemSpawns.Reset();
    SpawnPoints.Insert(Items, 0);
    ++SpawnRevision;
    CollectDoors(true);
    const FBox Bounds = ExplorationBounds();
    if (Bounds.IsValid)
        AddSpawnPoint(FSCSpawnKind::Hull, TEXT("Above hull centre"), FTransform(FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Max.Z)));
    // Last, so that the other spawns keep the numbers that `sc.FP.Spawn <n>` and the recorded routes use.
    SpawnPoints.Append(Entrances);
    const int32 Posed = ApplyDoorRestPoses();
    BuildShipDoors();
    UE_LOGF(LogTemp, Display, "EXPLORATION spawns=%d doors=%d door_rest_poses=%d collision_ready=%d", SpawnPoints.Num(), Doors.Num(), Posed,
           bCollisionReady);
}
void ASCVehicle::BuildDoorInteractions()
{
    // An environment's doors (a hangar's gates and doors): the same door interactions, rest poses and door state as a vehicle
    // explored in first person, without its spawn points.
    Doors.Reset();
    CollectDoors(false);
    const int32 Posed = ApplyDoorRestPoses();
    BuildShipDoors();
    UE_LOGF(LogTemp, Display, "ENVIRONMENT_DOORS doors=%d door_rest_poses=%d", Doors.Num(), Posed);
}
namespace
{
/** The procedurals of a fragment, as the game lists them. */
TArray<TSharedPtr<FJsonObject>> Procedurals(const FSCClipFragment& Fragment)
{
    TArray<TSharedPtr<FJsonObject>> Out;
    TSharedPtr<FJsonObject> Json;
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Fragment.Json), Json) && Json && Json->TryGetArrayField(TEXT("procedurals"), List))
        for (const auto& P : *List)
            if (const TSharedPtr<FJsonObject>* Object = nullptr; P->TryGetObject(Object)) Out.Add(*Object);
    return Out;
}
} // namespace
void ASCVehicle::CollectDoors(bool bSpawnPoints)
{
    auto HasTag = [](const FSCClipFragment& F, FName Tag) { return !Tag.IsNone() && (F.FragmentTags.Contains(Tag) || F.Tags.Contains(Tag)); };
    // A door that opens and has no close of its own (nor one of the vehicle's that is for it), whose layer's time the game sets
    // itself (LayerManualUpdate): the time runs back, so it closes by its open clip in reverse, as a transition does.
    auto ClosesInReverse = [&](FName Fragment, FName OpenTag, FName CloseTag, const USCRigComponent* Rig) {
        return EligibleFragmentClips(Fragment, CloseTag, Rig).IsEmpty() &&
               EligibleFragmentClips(Fragment, OpenTag, Rig).ContainsByPredicate([&](int32 Clip) {
                   return ClipCatalog->Clips[Clip].Fragments.ContainsByPredicate([&](const FSCClipFragment& F) {
                       return F.Fragment == Fragment && HasTag(F, OpenTag) && Procedurals(F).ContainsByPredicate([](const TSharedPtr<FJsonObject>& P) {
                           FString Type;
                           return P->TryGetStringField(TEXT("type"), Type) && Type == TEXT("LayerManualUpdate");
                       });
                   });
               });
    };
    if (ClipCatalog)
        for (const auto& Clip : ClipCatalog->Clips)
            for (const auto& Fragment : Clip.Fragments)
            {
                // Whether the rig closes: a clip that is for it has the fragment's close tag (another item's says nothing about it),
                // or it closes by its open clip.
                auto Closes = [&](const USCRigComponent* Rig, FName OpenTag, FName CloseTag) {
                    const bool bClip = ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& Other) {
                        return Other.IsFor(Rig) && Other.Fragments.ContainsByPredicate([&](const FSCClipFragment& F) {
                            return F.Fragment == Fragment.Fragment && HasTag(F, CloseTag);
                        });
                    });
                    return bClip || ClosesInReverse(Fragment.Fragment, OpenTag, CloseTag, Rig);
                };
                // A door by its own data (C2 fixes): a rig the clip binds whose door record's open tag (a single-procedural door's
                // transition) is this fragment's; an open/close door must close too.
                bool bDataDoor = false;
                for (const USCRigComponent* Rig : Rigs)
                    if (const FSCDoorRecord* R = Rig ? DoorRecords.Find(Rig) : nullptr;
                        R && R->Door.bValid && Clip.BindingFor(Rig))
                    {
                        const bool bSingle = !R->Door.TransitionTag.IsNone();
                        bDataDoor |= HasTag(Fragment, bSingle ? R->Door.TransitionTag : R->Door.OpenTag) &&
                                     (bSingle || Closes(Rig, R->Door.OpenTag, R->Door.CloseTag));
                    }
                // Else the category is the Mannequin Open/Close tag pair on a rig the clip binds; no fragment or entity vocabulary.
                if (!bDataDoor && !HasTag(Fragment, TEXT("Open"))) continue;
                TArray<FName> Joints;
                for (const TSharedPtr<FJsonObject>& P : Procedurals(Fragment))
                {
                    const TSharedPtr<FJsonObject>* Params;
                    FString Joint;
                    if (P->TryGetObjectField(TEXT("params"), Params) && (*Params)->TryGetStringField(TEXT("AttachmentJoint"), Joint) && !Joint.IsEmpty())
                        Joints.AddUnique(FName(*Joint));
                }
                for (USCRigComponent* Rig : Rigs)
                {
                    const auto* Instance = Manifest.Children.FindByPredicate([&](const FSCSceneInstance& I) { return I.EntityName == Rig->OwnerEntity; });
                    const auto* Binding = Clip.BindingFor(Rig);
                    if (!Binding || (!bDataDoor && !Closes(Rig, TEXT("Open"), TEXT("Close")))) continue;
                    TArray<FName> Driven = Joints;
                    if (Driven.IsEmpty())
                        for (const auto& Track : Binding->Tracks)
                            Driven.AddUnique(Rig->GetSkeletalMeshAsset()->GetRefSkeleton().GetBoneName(Track.Bone));
                    for (FName Joint : Driven)
                    {
                        if (!Rig->DoesSocketExist(Joint)) continue;
                        if (Doors.ContainsByPredicate([&](const FSCDoorInteraction& D) { return D.Rig == Rig && D.Fragment == Fragment.Fragment; })) break;
                        FSCDoorInteraction Door;
                        Door.Rig = Rig;
                        Door.Fragment = Fragment.Fragment;
                        Door.Joint = Joint;
                        // The door's own data (SCItemDoorParams via `door`): its fragment tags, spawn state, rate and port links.
                        if (const FSCDoorRecord* Record = DoorRecords.Find(Rig); Record && Record->Door.bValid)
                        {
                            const FSCDoorTiming& D = Record->Door;
                            Door.bReverseClose = !D.TransitionTag.IsNone();
                            if (Door.bReverseClose) Door.OpenTag = D.TransitionTag;
                            else if (!D.OpenTag.IsNone()) Door.OpenTag = D.OpenTag;
                            if (!D.CloseTag.IsNone()) Door.CloseTag = D.CloseTag;
                            Door.bStartsOpen = D.bIsOpened.Get(false);
                            Door.Speed = D.bSpeedKnown && D.AnimationSpeed > 0 ? D.AnimationSpeed : 1.f;
                            Door.PortLinks = Record->PortLinks;
                        }
                        Door.bReverseClose = Door.bReverseClose || ClosesInReverse(Door.Fragment, Door.OpenTag, Door.CloseTag, Rig);
                        const FString Label = Instance ? Instance->EntityName :
                            Clip.Owner.Contains(TEXT("/")) ? FPaths::GetBaseFilename(Clip.Owner) : Joint.ToString();
                        Door.DisplayName = Label.Replace(TEXT("_"), TEXT(" "));
                        Doors.Add(Door);
                        if (bSpawnPoints) AddSpawnPoint(FSCSpawnKind::Door, Door.DisplayName, Rig->GetSocketTransform(Joint));
                        UE_LOGF(LogTemp, Display, "EXPLORATION_INTERACTION fragment=%ls owner=%ls item_type=%ls joint=%ls label=\"%ls\"",
                               *Fragment.Fragment.ToString(), *Rig->OwnerEntity, Instance ? *Instance->ItemType : TEXT("-"),
                               *Joint.ToString(), *Door.DisplayName);
                        break;
                    }
                }
            }
}
int32 ASCVehicle::ApplyDoorRestPoses()
{
    // The authored spawn state (SCItemDoorParams.IsOpened; DoorOpenState's default is DoorClosed): a door opened in the data
    // holds the end of its open fragment. A closed one that closes in reverse, with door data or without, holds the start of
    // that fragment; any other holds the end of its close fragment with door data and keeps its bind pose without.
    int32 Posed = 0;
    TSet<TPair<const USCRigComponent*, FName>> Done;
    for (const FSCDoorInteraction& D : Doors)
    {
        if (!D.Rig || Done.Contains({D.Rig.Get(), D.Fragment})) continue;
        Done.Add({D.Rig.Get(), D.Fragment});
        const FSCDoorRecord* Record = DoorRecords.Find(D.Rig.Get());
        const bool bData = Record && Record->Door.bValid;
        bool bPosed = false;
        if (D.bStartsOpen) bPosed = PlayFragmentAt(D.Fragment, D.OpenTag, D.Rig, 1.f, ESCFragmentStart::HoldLast);
        else if (D.bReverseClose) bPosed = PlayFragmentAt(D.Fragment, D.OpenTag, D.Rig, 1.f, ESCFragmentStart::HoldFirst);
        else if (bData) bPosed = PlayFragmentAt(D.Fragment, D.CloseTag, D.Rig, 1.f, ESCFragmentStart::HoldLast);
        if (bPosed || (!bData && !D.bStartsOpen))
        {
            FragmentTargets.Add({D.Rig.Get(), D.Fragment}, D.bStartsOpen ? D.OpenTag : D.CloseTag);
            UnsettledTargets.Remove({D.Rig.Get(), D.Fragment});
        }
        else
            UE_LOGF(LogTemp, Warning, "DOOR_REST owner=%ls fragment=%ls open=%d: no fragment poses the authored state; left at the bind pose, state not recorded",
                   *D.Rig->OwnerEntity, *D.Fragment.ToString(), D.bStartsOpen);
        Posed += bPosed;
    }
    if (!ScreenFaces.IsEmpty()) RefreshPanelScreens();
    return Posed;
}
bool ASCVehicle::PlayDoor(int32 Index, bool bOpen, float SpeedScale, int32 Depth, FName AsActor, const TOptional<FVector>& LocalUse, bool bCargoAccess)
{
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig) return false;
    if (PlayDoorRefuseTestHook && PlayDoorRefuseTestHook(*this, Index)) return false;
    const USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(this);
    const bool bOwnerCargoOpen = IsOwnerCargoOpen(Index, bOpen, bCargoAccess, AsActor);
    // The door that was ordered shows the lock its order was accepted with (IssueDoorGrant); a linked one's is asked for.
    const ESCShipDoorAction Action = bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close;
    if (!AsActor.IsNone() && !bOwnerCargoOpen &&
        !(Depth ? DoorOrderRefusal(Index, Action, AsActor, LocalUse) : DoorOrderRefusalAt(Index, Action, AsActor, LocalUse, IsDoorLocked(Index))).IsEmpty())
        return false;
    if (Depth > 8) // a cycle of item-port links in the data
    {
        UE_LOGF(LogTemp, Warning, "DOOR_PORT_LINK depth=%d: link chain too deep, not followed", Depth);
        return false;
    }
    // Review r9 #4 (I2, S2): a legacy owner's cargo open arms its relock in the session state current when this playback
    // starts, never in one a notification below (the door's motion, its unlock) may have swapped in.
    const uint64 RelockSerial = bOwnerCargoOpen && !IsStrictDoor(Index) ? GrantsForNew() : 0;
    // The playback-driven unlock and relock are legacy only (review r4 #10): a strict door's relock is armed by its accepted
    // cargo transition alone (IssueDoorGrant), never from the rendered lock after a playback. Review r8 #6, r9 #4 (I2): the
    // relock goes into the session state the playback started in, found again by its serial after the unlock's delegates: a
    // session that ended meanwhile arms nothing, and the replacement's never gets it. A loading platform's is its platform's.
    auto UnlockForCargo = [&] {
        if (!bOwnerCargoOpen || !IsDoorLocked(Index) || IsStrictDoor(Index)) return;
        SetDoorLocked(Index, false);
        // Bound to the state it undoes: a linked door's is the registrar's now, the ordered one's its accepted write (IssueDoorGrant).
        FDoorSnapshot Snap;
        if (SCGrants::For(*this, ESCGrantKind::Door).IsShared()) ReadDoorSnapshot(Index, SCGrants::DoorKey(*this, Index), Snap);
        if (FArbiterSession* X = Grants(RelockSerial)) X->Relocks.Add(OrderedDoor(Index), {++NextRelockId, Snap.Epoch});
    };
    // An order on a door of a loading platform is one for all of them; a lift moves the door that it drives itself.
    if (const int32 Platform = LoadingPlatformOf(Index); Platform != INDEX_NONE && !bSteppingPlatform && !IsLiftDriven(Doors[Index].Rig.Get()))
    {
        if (!OrderLoadingPlatform(Platform, bOpen, SpeedScale)) return false;
        if (const int32 Door = OrderedDoor(Index); DoorOrderBatch.Contains(Door)) DoorOrderDelivered.Add(Door);
        UnlockForCargo();
        return true;
    }
    const FSCDoorInteraction D = Doors[Index]; // a copy: the deliveries below may touch the array's owner state
    USCRigComponent* Rig = D.Rig;
    const bool bBackward = !bOpen && D.bReverseClose;
    const FName Tag = bOpen || bBackward ? D.OpenTag : D.CloseTag;
    const float Speed = (SpeedScale > 0 ? SpeedScale : D.Speed) * (bBackward ? -1.f : 1.f);
    const uint64 PriorOrder = NextOrder;
    const bool bWasAtEnd = IsDoorStateKnown(Index) && IsDoorRecordedOpen(Index) == bOpen; // before the fragment records its tag
    const int32 OuterOrder = OrderingDoor;
    OrderingDoor = Index; // this door's move is reported below, once; other doors its fragment drives stop
    const bool bStarted = PlayFragmentAt(D.Fragment, Tag, Rig, Speed, ESCFragmentStart::CurrentPose);
    OrderingDoor = OuterOrder;
    if (!bStarted) return false;
    // WP-A1: the door's move (its effects listen); it arrives when the playback it started ends.
    StartDoorMotion(Index, bOpen, PriorOrder, bWasAtEnd);
    if (DoorOrderBatch.Contains(Index)) DoorOrderDelivered.Add(Index);
    if (ShipDoors.IsValidIndex(Index))
    {
        FShipDoor& State = ShipDoors[Index];
        State.GroundLastSample = INDEX_NONE;
        if (bOpen && !State.GroundProbes.IsEmpty())
            for (FSCClipPlayback& P : Playback)
                if (P.TargetRig.Get() == Rig && P.Order > PriorOrder) P.OpeningGangway = Index;
        const bool bOwnerEgress = Link && Link->RoleOf(AsActor, this) == ESCShipRole::Owner &&
            State.Group == ESCShipDoorGroup::Exterior && LocalUse.IsSet() && IsInsideLightArea(LocalUse.GetValue());
        State.bActorOpenedWithoutAccess = bOpen && !AsActor.IsNone() && IsDoorLocked(Index) && !bOwnerCargoOpen && !bOwnerEgress;
    }
    UnlockForCargo();
    FragmentTargets.Add({Rig, D.Fragment}, bOpen ? D.OpenTag : D.CloseTag);
    UnsettledTargets.Remove({Rig, D.Fragment});    if (!ScreenFaces.IsEmpty()) RefreshPanelScreens();
    UpdateTickEnabled();
    // The door's own interaction goes on to the items of the vehicle ports its links name (the C2's front hatch: its Open and
    // Close reach the front doors and the ramp).
    for (const FSCItemPortLink& L : D.PortLinks)
    {
        bool bSourceOpen = false, bSourceToggle = false, bTargetOpen = false, bTargetToggle = false;
        if (!FSCInteractionNetwork::DoorVerb(L.SourceSlot, bSourceOpen, bSourceToggle) || bSourceToggle || bSourceOpen != bOpen) continue;
        const TWeakObjectPtr<USCRigComponent>* Target = PortRigs.Find(L.TargetPort);
        const int32 TargetDoor = Target ? DoorForRig(Target->Get()) : INDEX_NONE;
        bool bHandled = false;
        if (TargetDoor != INDEX_NONE && FSCInteractionNetwork::DoorVerb(L.TargetSlot, bTargetOpen, bTargetToggle))
        {
            if (bTargetToggle) bTargetOpen = !IsDoorOpen(TargetDoor);
            // A batch order (sc.Doors.Play) gives its doors their own targets: a link does not reverse one of them.
            if (const bool* Wanted = DoorOrderBatch.Find(OrderedDoor(TargetDoor)); Wanted && *Wanted != bTargetOpen) continue;
            // A strict linked door is presentation here: the cargo access (its unlock and relock) is not forwarded to it
            // (review r4 #10); its registrar state is its own orders'.
            bHandled = IsDoorOrderMet(TargetDoor, bTargetOpen) ||
                       PlayDoor(TargetDoor, bTargetOpen, 0.f, Depth + 1, AsActor, LocalUse, bCargoAccess && !IsStrictDoor(TargetDoor));
        }
        UE_LOGF(LogTemp, Display, "DOOR_PORT_LINK source=%ls slot=%ls port=%ls target=%ls target_slot=%ls handled=%d depth=%d", *Rig->OwnerEntity,
               *L.SourceSlot.ToString(), *L.TargetPort, Target && Target->IsValid() ? *(*Target)->OwnerEntity : TEXT("-"), *L.TargetSlot.ToString(),
               bHandled, Depth);
    }
    return true;
}
int32 ASCVehicle::NearestDoor(FVector Position, float Reach) const
{
    int32 Best = INDEX_NONE;
    double Distance = FMath::Square(Reach);
    for (int32 I = 0; I < Doors.Num(); ++I)
    {
        const auto& D = Doors[I];
        if (!D.Rig || IsLiftDriven(D.Rig.Get())) continue;
        const double Candidate = FVector::DistSquared(Position, D.Rig->GetSocketLocation(D.Joint));
        if (Candidate <= Distance) { Distance = Candidate; Best = I; }
    }
    return Best;
}
USCRigComponent* ASCVehicle::DoorForPanel(const USceneComponent* Panel) const
{
    const TObjectPtr<USCRigComponent>* Rig = Panel ? DoorControls.Find(const_cast<USceneComponent*>(Panel)) : nullptr;
    return Rig ? Rig->Get() : nullptr;
}
float ASCVehicle::PanelReachOf(const USceneComponent* Panel) const
{
    return Panel ? PanelReach.FindRef(const_cast<USceneComponent*>(Panel)) : 0.f;
}
void ASCVehicle::SetPanelReach(const USceneComponent* Panel, float Metres)
{
    if (!Panel || !(Metres > 0)) return;
    float& Reach = PanelReach.FindOrAdd(const_cast<USceneComponent*>(Panel));
    Reach = FMath::Max(Reach, Metres * 100.f);
    MaxPanelReach = FMath::Max(MaxPanelReach, Reach);
}
int32 ASCVehicle::FindInteraction(FVector Eye, FVector Direction, float Reach, const AActor* Ignore, FSCInteractionPick* Pick) const
{
    // What the crosshair is on (the ray itself bounds the reach): the nearest rig owning the hit part.
    // Doors are large and their driven joints (hinges, hydraulics) can sit metres from the surface the
    // player faces, so joint distance alone misses them. The ray runs as far as the farthest-operated door panel: a panel
    // is used from as far as its own UI allows (PanelReach; the C2's exterior pads sit 3.5-4 m above a standing player's
    // eye), anything else only within Reach.
    FSCInteractionPick Local;
    FSCInteractionPick& Out = Pick ? *Pick : Local;
    Out = FSCInteractionPick();
    Out.Reach = Reach;
    FHitResult Hit;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCInteract), true, Ignore);
    const float Longest = FMath::Max(Reach, MaxPanelReach);
    const bool bHit = GetWorld() && GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + Direction.GetSafeNormal() * Longest, ECC_Visibility, Params);
    if (bHit)
    {
        Out.Hit = GetNameSafe(Hit.GetComponent());
        Out.Distance = Hit.Distance;
    }
    if (bHit && Hit.GetActor() == this)
    {
        // A door panel (pad) operates its door, wherever the panel stands, within the panel's own reach: the panel's own
        // parts only (a rig mounted under the panel is another item: it keeps Reach).
        bool bCrossedRig = false;
        for (const USceneComponent* C = Hit.GetComponent(); C; C = C->GetAttachParent())
        {
            if (USCRigComponent* Door = DoorForPanel(C))
            {
                const float PadReach = bCrossedRig ? Reach : FMath::Max(Reach, PanelReachOf(C));
                const int32 Index = DoorForRig(Door);
                if (Index != INDEX_NONE && Hit.Distance <= PadReach)
                {
                    Out.Via = TEXT("panel");
                    Out.Reach = PadReach;
                    int32 Aim = INDEX_NONE;
                    FString Node;
                    FName Button;
                    const bool bAimed = AimPanelButton(Eye, Direction, PadReach, Ignore, Aim, Node, &Button);
                    // The lock's place is the default picture's: another button that the face shows there counts instead (a
                    // pad without power is one button all over).
                    Out.bLockControl = (Button.IsNone() || Button == FName(TEXT("LockDoor")) || Button == FName(TEXT("UnlockDoor"))) &&
                                       AimDoorPanelLock(C, Eye, Direction, PadReach, IsDoorLocked(Index));
                    // A light button; every other one is the door's.
                    if (bAimed && !Out.bLockControl)
                    {
                        Out.Pad = DoorPanelLocks.IndexOfByPredicate(
                            [&](const FSCFloorPanel& P) { return P.Anchor.Get() == C && P.Face == PanelAims[Aim].Face && P.SwitchesLights(Button); });
                        if (Out.Pad != INDEX_NONE) Out.PadButton = Button;
                    }
                    return Index;
                }
            }
            bCrossedRig |= C->IsA<USCRigComponent>();
        }
    }
    if (bHit && Hit.GetActor() == this && Hit.Distance <= Reach)
    {
        FName Socket = NAME_None;
        const USCRigComponent* Rig = nullptr;
        for (const USceneComponent* C = Hit.GetComponent(); C && !Rig; C = C->GetAttachParent())
        {
            Rig = Cast<USCRigComponent>(C);
            if (!Rig) Socket = C->GetAttachSocketName();
        }
        TArray<int32> OnRig;
        for (int32 I = 0; Rig && !IsLiftDriven(Rig) && I < Doors.Num(); ++I)
            if (Doors[I].Rig == Rig) OnRig.AddUnique(I);
        if (OnRig.Num() == 1) { Out.Via = TEXT("rig"); return OnRig[0]; } // the entity is the interaction (a door, a seat)
        if (OnRig.Num() > 1)
        {
            // Several fragments drive one rig (root-entity panels): the one whose driven joint carries
            // the hit part, else the driven joint nearest to the hit within reach.
            const auto& Ref = Rig->GetSkeletalMeshAsset()->GetRefSkeleton();
            for (int32 Bone = Ref.FindBoneIndex(Socket); Bone != INDEX_NONE; Bone = Ref.GetParentIndex(Bone))
                for (int32 I : OnRig)
                    if (Ref.GetBoneName(Bone) == Doors[I].Joint) { Out.Via = TEXT("rig"); return I; }
            int32 Best = INDEX_NONE;
            double Distance = FMath::Square(Reach);
            for (int32 I : OnRig)
            {
                const double Candidate = FVector::DistSquared(Hit.ImpactPoint, Rig->GetSocketLocation(Doors[I].Joint));
                if (Candidate <= Distance) { Distance = Candidate; Best = I; }
            }
            if (Best != INDEX_NONE) { Out.Via = TEXT("rig"); return Best; }
        }
    }
    const int32 Nearest = NearestDoor(Eye, Reach);
    if (Nearest != INDEX_NONE) Out.Via = TEXT("nearest");
    return Nearest;
}
bool ASCVehicle::IsDoorOpen(int32 Index) const
{
    const int32 Platform = LoadingPlatformOf(Index);
    return Platform != INDEX_NONE && LoadingPlatforms[Platform].bMoving ? LoadingPlatforms[Platform].bOpen : IsDoorRecordedOpen(Index);
}
bool ASCVehicle::IsDoorRecordedOpen(int32 Index) const
{
    return Doors.IsValidIndex(Index) && FragmentTargets.FindRef({Doors[Index].Rig.Get(), Doors[Index].Fragment}) == Doors[Index].OpenTag;
}
bool ASCVehicle::IsLayerMovingOnRig(const FSCClipPlayback& P, const USCRigComponent* Rig, int32 Door, bool bIncludePaused) const
{
    return Rig && (!P.bPaused || (bIncludePaused && !P.bScrubbed)) && AppliesTo(P, Rig) && ClipCatalog && ClipCatalog->Clips.IsValidIndex(P.Clip) &&
        ClipCatalog->Clips[P.Clip].Bindings.ContainsByPredicate([&](const FSCClipBinding& B) { return B.Mesh == Rig->GetSkeletalMeshAsset(); }) &&
        (!(P.bPreview || P.bTransportEdited) || !IsCoveredOnRig(P, Rig, Door));
}

bool ASCVehicle::IsDoorPlaying(int32 Index, bool bOnceOnly, bool bIncludePaused) const
{
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig || !ClipCatalog) return false;
    if (const int32 Platform = LoadingPlatformOf(Index); Platform != INDEX_NONE && LoadingPlatforms[Platform].bMoving) return true;
    const FSCDoorInteraction& D = Doors[Index];
    return Playback.ContainsByPredicate([&](const FSCClipPlayback& P) {
        return (!bOnceOnly || P.Loop == ESCClipLoop::Once) && IsLayerMovingOnRig(P, D.Rig, Index, bIncludePaused) &&
               (ClipCatalog->Clips[P.Clip].Fragments.ContainsByPredicate([&](const FSCClipFragment& F) { return F.Fragment == D.Fragment; }) ||
                (P.bPreview && ClipDrivesDoor(Index, P.Clip)));
    });
}
bool ASCVehicle::ToggleDoor(int32 Index)
{
    if (!Doors.IsValidIndex(Index)) return false;
    const auto& D = Doors[Index];
    // The press is the door's own (its DoorAnimationSpeed), from its current pose, and goes on along its port links. Its
    // action comes from the state orders resolve against (strict: the registrar's, never the rendered pose; WP-F9 §5).
    if (!ToggleShipDoor(Index, false, ShipLinkPlayer()).IsEmpty()) return false;
    UE_LOGF(LogTemp, Display, "FIRST_PERSON_DOOR fragment=%ls owner=%ls joint=%ls open=%d label=\"%ls\"", *D.Fragment.ToString(),
           D.Rig ? *D.Rig->OwnerEntity : TEXT("-"), *D.Joint.ToString(), IsDoorOpen(Index), *D.DisplayName);
    return true;
}

int32 ASCVehicle::DoorForRig(const USCRigComponent* Rig) const
{
    for (int32 I = 0; Rig && I < Doors.Num(); ++I)
        if (Doors[I].Rig == Rig) return I;
    return INDEX_NONE;
}
bool ASCVehicle::IsDoorOpenedBySensor(int32 Door) const
{
    const FArbiterSession* S = Grants();
    return S && S->SensorOpened.Contains(Door);
}

void ASCVehicle::MarkOpenedBySensorForTests(int32 Door, float ExitDelay)
{
    FSensorDoorState& State = SensorDoorStates.FindOrAdd(Door);
    State.LastInside = 0;
    State.ExitDelay = ExitDelay;
    // As if the sensor's own open had been accepted at the epoch the registrar shows now.
    FDoorSnapshot Snap;
    if (SCGrants::For(*this, ESCGrantKind::Door).IsShared()) ReadDoorSnapshot(Door, SCGrants::DoorKey(*this, Door), Snap);
    const uint64 Serial = GrantsForNew();
    if (FArbiterSession* S = Grants(Serial)) S->SensorOpened.Add(Door, Snap.Epoch);
}

void ASCVehicle::UpdateDoorSensors(const FVector& PlayerWorld, double Now)
{
    for (const FSCDoorSensor& Sensor : DoorSensors)
    {
        const USceneComponent* Anchor = Sensor.Anchor.Get();
        if (!Anchor || !Sensor.Box.IsInsideOrOn(Anchor->GetComponentTransform().InverseTransformPosition(PlayerWorld))) continue;
        for (const auto& Rig : Sensor.Doors)
        {
            const int32 Door = DoorForRig(Rig.Get());
            // A lift's doors open and close with its carriage (WP-P5): a sensor reopening one would undo the handshake.
            if (Door == INDEX_NONE || IsLiftDriven(Rig.Get())) continue;
            FSensorDoorState& State = SensorDoorStates.FindOrAdd(Door);
            State.LastInside = Now;
            State.ExitDelay = FMath::Max(State.ExitDelay, Sensor.ExitDelay);
            // An order of this instance still waits for its grant: asked again after it (these orders join none).
            if ((IsDoorStateKnown(Door) && IsDoorOpen(Door)) || IsDoorGrantPending(Door)) continue;
            // Review r9 #7, r10 #14 (I2): the sensor's open counts only once its own write is accepted (never an open another actor
            // made, which the snapshot already shows), in the session it was made in. Strict, the registrar holds it open from
            // then on, whether or not the door took it here; elsewhere a door that did not take it was not opened.
            const uint64 Serial = GrantsForNew();
            const TSharedRef<TOptional<uint64>> Accepted = MakeShared<TOptional<uint64>>();
            RequestDoorGrant(Door, ESCShipDoorAction::Open, ShipLinkPlayer(), PlayerWorld,
                             [Weak = TWeakObjectPtr<ASCVehicle>(this), Door, Serial, Accepted](const FString& Why) {
                                 ASCVehicle* Self = Weak.Get();
                                 if (!Self || !Accepted->IsSet() || !(Why.IsEmpty() || Self->IsStrictDoor(Door))) return;
                                 if (FArbiterSession* S = Self->Grants(Serial)) S->SensorOpened.Add(Door, Accepted->GetValue());
                             },
                             true, {}, [Accepted](uint64 Epoch) { *Accepted = Epoch; }, /*bOnlyAfterOwnWrite=*/true);
        }
    }
    TArray<int32> Left;
    for (const auto& [Door, State] : SensorDoorStates)
        if (IsDoorOpenedBySensor(Door) && State.LastInside < Now && Now - State.LastInside > State.ExitDelay) Left.Add(Door);
    for (const int32 Door : Left)
    {
        uint64 Opened = 0;
        if (FArbiterSession* S = Grants(); !S || !S->SensorOpened.RemoveAndCopyValue(Door, Opened)) continue;
        // Review r9 #7: an explicit close (never a toggle, which resolves against the registrar and would open a door the
        // registrar already shows closed). Shared, it follows the sensor's own open: fenced on that write's epoch, so a write
        // of another actor since then keeps the door as it left it, and never decided from the rendered door.
        if (SCGrants::For(*this, ESCGrantKind::Door).IsShared()) RequestDoorGrant(Door, ESCShipDoorAction::Close, ShipLinkPlayer(), {}, {}, true, Opened);
        else if (!IsDoorStateKnown(Door) || IsDoorOpen(Door)) OrderShipDoor(Door, ESCShipDoorAction::Close, ShipLinkPlayer());
    }
}

bool ASCVehicle::SetPaint(int32 Index)
{
    if (Index != INDEX_NONE && !Manifest.Paints.IsValidIndex(Index)) return false;
    // A prepared (cooked) vehicle keeps no paint slots: its paint was baked in by the prep step (a scenario's skin).
    if (PaintSlots.IsEmpty() && !Manifest.Paints.IsEmpty())
    {
        UE_LOGF(LogTemp, Warning, "PAINT index=%d refused: the vehicle has no paint slots (a prepared vehicle carries the paint it was prepared with)",
               Index);
        return false;
    }
    int32 Swapped = 0;
    PaintColorOverrides.Reset(); // custom colours belong to the paint they were set on (SetPaintColors)
    CustomPaintMaterials.Reset();
    for (const FSCPaintSlot& Entry : PaintSlots)
    {
        UMeshComponent* C = Entry.Component.Get();
        if (!C) continue;
        UMaterialInterface* Material = Index == INDEX_NONE ? Entry.Default.Get() : Entry.Paints.IsValidIndex(Index) ? Entry.Paints[Index].Get() : nullptr;
        if (!Material) Material = Entry.Default.Get(); // the paint leaves this slot as authored
        if (Material && C->GetMaterial(Entry.Slot) != Material) { C->SetMaterial(Entry.Slot, Material); ++Swapped; }
    }
    ActivePaint = Index;
    ReapplyEngineGlow();
    UE_LOGF(LogTemp, Display, "PAINT index=%d label=\"%ls\" palette=%ls slots=%d swapped=%d", Index,
           Index == INDEX_NONE ? TEXT("default") : *Manifest.Paints[Index].Label(), Index == INDEX_NONE ? *Manifest.Root.PaletteId : *Manifest.Paints[Index].PaletteId,
           PaintSlots.Num(), Swapped);
    return true;
}
