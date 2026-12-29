// WP-M1: door runtime state, access, and the data-derived room classification.
#include "SCVehicle.h"
#include "SCGrants.h"
#include "SCGangwayGround.h"
#include "Components/BoxComponent.h"
#include "Engine/OverlapResult.h"
#include "SCFirstPersonCharacter.h"
#include "SCRigComponent.h"
#include "SCViewerSubsystem.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/MeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodyInstance.h"

namespace
{
FBox DoorAperture(const ASCVehicle& Ship, const FSCDoorInteraction& Door,
    TArray<ASCVehicle::FShipDoor::FMovementCollider>& Colliders)
{
    FBox Bounds(ForceInit);
    TArray<USceneComponent*> Parts;
    Door.Rig->GetChildrenComponents(true, Parts);
    const FTransform& ShipFrame = Ship.GetActorTransform();
    const bool bSharedRig = Ship.Doors.ContainsByPredicate([&](const FSCDoorInteraction& Other) {
        return Other.Rig == Door.Rig && &Other != &Door;
    });
    for (USceneComponent* Part : Parts)
        if (UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Part);
            Primitive && Primitive->IsCollisionEnabled())
        {
            const USceneComponent* Attachment = Part;
            const USceneComponent* OwnerRig = Part->GetAttachParent();
            while (OwnerRig && !OwnerRig->IsA<USCRigComponent>())
            {
                Attachment = OwnerRig;
                OwnerRig = OwnerRig->GetAttachParent();
            }
            if (OwnerRig != Door.Rig || (bSharedRig && Attachment->GetAttachSocketName() != Door.Joint)) continue;
            const FTransform Pose = Primitive->GetComponentTransform().GetRelativeTransform(ShipFrame);
            Bounds += Primitive->CalcBounds(Pose).GetBox();
            if (!Door.bStartsOpen && Primitive->IsQueryCollisionEnabled() && Primitive->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block)
                Colliders.Add({Primitive, Attachment->GetAttachSocketName(), Pose, {}});
        }
    if (!Bounds.IsValid && !bSharedRig && Door.Rig->IsCollisionEnabled())
        Bounds = Door.Rig->CalcBounds(Door.Rig->GetComponentTransform().GetRelativeTransform(ShipFrame)).GetBox();
    return Bounds;
}

// If the owner's fragment drives this rig with one reversible clip, the authored pose samples also describe closing.
// An ambiguous fragment, shared timing, or a deformed mesh keeps the original conservative doorway bounds.
const FSCImportedClip* ReversibleDoorClip(const USCClipCatalog* Catalog, const FSCDoorInteraction& Door)
{
    if (!Catalog || !Door.bReverseClose || Door.OpenTag.IsNone() || Door.Rig->OwnerEntity.IsEmpty()) return nullptr;
    const FSCImportedClip* Selected = nullptr;
    for (const FSCImportedClip& Clip : Catalog->Clips)
    {
        if (!Clip.Owner.Equals(Door.Rig->OwnerEntity, ESearchCase::IgnoreCase)) continue;
        const FSCClipBinding* Binding = Clip.Bindings.FindByPredicate([&](const FSCClipBinding& Candidate) {
            return Candidate.Mesh == Door.Rig->GetSkeletalMeshAsset();
        });
        if (!Binding || !Clip.Fragments.ContainsByPredicate([&](const FSCClipFragment& F) {
            return F.OptionWeight > 0 && F.Fragment == Door.Fragment &&
                (F.Tags.Contains(Door.OpenTag) || F.FragmentTags.Contains(Door.OpenTag)) &&
                (F.AnimationNames.IsEmpty() || F.AnimationNames.Contains(Clip.Id));
        })) continue;
        if (Selected) return nullptr;
        Selected = &Clip;
    }
    return Selected;
}

bool SameColliderPose(const FTransform& A, const FTransform& B)
{
    return A.GetLocation().Equals(B.GetLocation(), 1.0) &&
        A.GetRotation().AngularDistance(B.GetRotation()) <= 0.001 &&
        A.GetScale3D().Equals(B.GetScale3D(), 0.001);
}

void BuildMovementSweep(const ASCVehicle& Ship, const FSCDoorInteraction& Door, ASCVehicle::FShipDoor& State)
{
    const USkeletalMesh* Mesh = Door.Rig->GetSkeletalMeshAsset();
    const FSCImportedClip* Clip = State.MovementColliders.IsEmpty() || !Mesh ? nullptr : ReversibleDoorClip(Ship.ClipCatalog, Door);
    if (!Clip) return;
    const FSCClipBinding* Binding = nullptr;
    for (const FSCClipBinding& Candidate : Clip->Bindings)
        if (Candidate.Mesh == Mesh)
        {
            if (Binding) return;
            Binding = &Candidate;
        }
    const FReferenceSkeleton& Skeleton = Mesh->GetRefSkeleton();
    const TArray<FTransform>& Reference = Skeleton.GetRefBonePose();
    if (!Binding || Binding->Tracks.IsEmpty() || Clip->LastFrame < 1 || Binding->Tracks.ContainsByPredicate([&](const FSCBoneTrack& Track) {
        // Reverse alignment can differ for mixed-length sources. Keep the bounds guard for those clips.
        return !Reference.IsValidIndex(Track.Bone) || Track.Keys.Num() != Clip->LastFrame + 1 ||
            !FMath::IsNearlyEqual(Track.Fps, Clip->Fps);
    })) return;
    const FTransform RigInShip = Door.Rig->GetComponentTransform().GetRelativeTransform(Ship.GetActorTransform());
    const FVector RigScale = RigInShip.GetScale3D().GetAbs();
    struct FPart
    {
        FTransform SocketOffset;
        FBox ShapeBounds;
        int32 Bone;
        double Radius;
    };
    TArray<FPart> Parts;
    for (const auto& Collider : State.MovementColliders)
    {
        UPrimitiveComponent* Component = Collider.Component.Get();
        const int32 Bone = Collider.Socket.IsNone() ? INDEX_NONE : Skeleton.FindBoneIndex(Collider.Socket);
        if (!Component || Component->IsA<USkeletalMeshComponent>() || (!Collider.Socket.IsNone() && !Reference.IsValidIndex(Bone))) return;
        const FBodyInstance* Body = Component->GetBodyInstance(NAME_None, false);
        if (!Body || !Body->IsValidBodyInstance()) return;
        const FTransform Socket = Bone == INDEX_NONE ? Door.Rig->GetComponentTransform() : Door.Rig->GetSocketTransform(Collider.Socket);
        const FTransform Offset = Component->GetComponentTransform().GetRelativeTransform(Socket);
        const FBox WorldBounds = Body->GetBodyBounds();
        if (!WorldBounds.IsValid) return;
        const FBox ShapeBounds = WorldBounds.InverseTransformBy(Component->GetComponentTransform());
        const FBox Bounds = ShapeBounds.TransformBy(Offset);
        if (!Bounds.IsValid) return;
        Parts.Add({Offset, ShapeBounds, Bone, Bounds.Min.GetAbs().ComponentMax(Bounds.Max.GetAbs()).Size()});
    }
    TArray<FTransform> Previous, Local, ComponentSpace;
    ComponentSpace.SetNum(Reference.Num());
    for (int32 Frame = 0; Frame <= Clip->LastFrame; ++Frame)
    {
        Local = Reference;
        for (const FSCBoneTrack& Track : Binding->Tracks)
        {
            if (Track.bPosition) Local[Track.Bone].SetTranslation(Track.Keys[Frame].GetTranslation());
            if (Track.bRotation) Local[Track.Bone].SetRotation(Track.Keys[Frame].GetRotation());
        }
        for (int32 Bone = 0; Bone < Reference.Num(); ++Bone)
        {
            const int32 Parent = Skeleton.GetParentIndex(Bone);
            ComponentSpace[Bone] = Parent == INDEX_NONE ? Local[Bone] : Local[Bone] * ComponentSpace[Parent];
        }
        for (int32 I = 0; I < Parts.Num(); ++I)
        {
            const FPart& Part = Parts[I];
            auto& Collider = State.MovementColliders[I];
            const FTransform& BonePose = Part.Bone == INDEX_NONE ? FTransform::Identity : ComponentSpace[Part.Bone];
            const FTransform Pose = Part.SocketOffset * BonePose * RigInShip;
            if (Frame == 0)
            {
                if (!SameColliderPose(Pose, Collider.ClosedPose))
                {
                    for (auto& Reset : State.MovementColliders) Reset.Sweep.Reset();
                    return;
                }
                Collider.Sweep.Reserve(Clip->LastFrame + 1);
            }
            else
            {
                // Between adjacent keys, each joint's translation is bounded by its endpoint delta and every point's
                // rotational travel is bounded by radius times angle. Apply both bounds up the parent chain.
                double Radius = Part.Radius, Travel = 0;
                for (int32 Bone = Part.Bone; Bone != INDEX_NONE; Bone = Skeleton.GetParentIndex(Bone))
                {
                    const FTransform& A = Previous[Bone];
                    const FTransform& B = Local[Bone];
                    const double Scale = A.GetScale3D().GetAbs().GetMax();
                    Radius *= Scale;
                    Travel = Travel * Scale + FVector::Dist(A.GetLocation(), B.GetLocation()) +
                        Radius * A.GetRotation().AngularDistance(B.GetRotation());
                    Radius += FMath::Max(A.GetLocation().Size(), B.GetLocation().Size());
                }
                auto& Prior = Collider.Sweep.Last();
                Prior.TravelCm = Travel * RigScale.GetMax();
                State.MovementBounds += Part.ShapeBounds.TransformBy(Prior.Pose).ExpandBy(Prior.TravelCm);
            }
            Collider.Sweep.Add({Pose, 0});
            State.MovementBounds += Part.ShapeBounds.TransformBy(Pose);
        }
        Swap(Previous, Local);
    }
}

bool PawnInDoor(const ASCVehicle& Ship, const FBox& Aperture)
{
    if (!Aperture.IsValid) return false;
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&Ship);
    const ASCFirstPersonCharacter* Player = Viewer ? Viewer->GetFirstPerson() : nullptr;
    const UCapsuleComponent* Capsule = Player ? Player->GetCapsuleComponent() : nullptr;
    if (!Capsule) return false;
    const FVector Position = Ship.GetActorTransform().InverseTransformPosition(Capsule->GetComponentLocation());
    const double Radius = Capsule->GetScaledCapsuleRadius();
    const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    return Aperture.ExpandBy(FVector(Radius, Radius, HalfHeight)).IsInsideOrOn(Position);
}

}

void ASCVehicle::RememberGangwayStop(int32 Index)
{
    FShipDoor& Door = ShipDoors[Index];
    Door.GroundLastSample = INDEX_NONE;
    if (Door.MovementColliders.IsEmpty() || Door.MovementColliders.ContainsByPredicate([](const auto& C) {
        return C.Sweep.IsEmpty() || !C.Component.IsValid();
    })) return;
    const FSCImportedClip* Clip = ReversibleDoorClip(ClipCatalog, Doors[Index]);
    const FSCClipPlayback* Held = nullptr;
    for (const auto& P : HeldPlayback)
        if (P.OpeningGangway == Index)
        {
            if (Held || &ClipCatalog->Clips[P.Clip] != Clip || P.Speed <= 0) return;
            Held = &P;
        }
    if (!Held) return;
    Door.GroundLastSample = FMath::FloorToInt(Held->Frame);
    for (auto& C : Door.MovementColliders)
        C.GroundPose = C.Component->GetComponentTransform().GetRelativeTransform(GetActorTransform());
}

bool ASCVehicle::DoorwayOccupied(int32 Index) const
{
    if (!ShipDoors.IsValidIndex(Index)) return false;
    const FShipDoor& Door = ShipDoors[Index];
    const UWorld* World = GetWorld();
    const FTransform& ShipFrame = GetActorTransform();
    FBox Aperture = Door.Aperture;
    Aperture += Door.MovementBounds;
    for (const auto& Collider : Door.MovementColliders)
        if (const UPrimitiveComponent* Part = Collider.Component.Get())
        {
            const FBodyInstance* Body = Part->GetBodyInstance(NAME_None, false);
            Aperture += Body && Body->IsValidBodyInstance() ? Body->GetBodyBounds().InverseTransformBy(ShipFrame) :
                Part->CalcBounds(Part->GetComponentTransform().GetRelativeTransform(ShipFrame)).GetBox();
        }
    if (!World || !Aperture.IsValid) return false;
    if (PawnInDoor(*this, Aperture)) return true;
    const FVector Half = Aperture.GetExtent() * ShipFrame.GetScale3D().GetAbs();
    FCollisionObjectQueryParams Objects;
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    Objects.AddObjectTypesToQuery(ECC_PhysicsBody);
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(SCSecureDoorway), false, this);
    TArray<FOverlapResult> Hits;
    World->OverlapMultiByObjectType(Hits, ShipFrame.TransformPosition(Aperture.GetCenter()), ShipFrame.GetRotation(),
        Objects, FCollisionShape::MakeBox(Half), Params);
    return Hits.ContainsByPredicate([&](const FOverlapResult& Hit) {
        // A doorway blocker (DoorwayBlockerTag; UnrealCitizen: a cargo box) by its box root.
        const AActor* Blocker = Hit.GetActor();
        const UBoxComponent* Box = Blocker && Blocker->ActorHasTag(DoorwayBlockerTag) ? Cast<UBoxComponent>(Blocker->GetRootComponent()) : nullptr;
        if (!Box) return false;
        const FVector Scale = ShipFrame.GetScale3D();
        if (Door.MovementColliders.IsEmpty() || Scale.X <= 0 ||
            !FMath::IsNearlyEqual(Scale.X, Scale.Y) || !FMath::IsNearlyEqual(Scale.X, Scale.Z)) return true;
        const FVector Position = Box->GetComponentLocation();
        const FQuat Rotation = Box->GetComponentQuat();
        const FCollisionShape Shape = FCollisionShape::MakeBox(Box->GetScaledBoxExtent());
        return Door.MovementColliders.ContainsByPredicate([&](const FShipDoor::FMovementCollider& Collider) {
            const UPrimitiveComponent* Part = Collider.Component.Get();
            const FBodyInstance* Body = Part ? Part->GetBodyInstance(NAME_None, false) : nullptr;
            // Narrow only from the fully open authored pose. Interrupted motion and other pose layers keep the bounds guard.
            if (!Body || !Body->IsValidBodyInstance() || Collider.Sweep.IsEmpty()) return true;
            const bool bGrounded = Collider.Sweep.IsValidIndex(Door.GroundLastSample);
            const FTransform& EndPose = bGrounded ? Collider.GroundPose : Collider.Sweep.Last().Pose;
            if (!SameColliderPose(Part->GetComponentTransform().GetRelativeTransform(ShipFrame), EndPose))
                return true;
            if (Body->OverlapTest(Position, Rotation, Shape)) return true;
            const FTransform Current = Body->GetUnrealWorldTransform();
            const FTransform BodyOffset = Current.GetRelativeTransform(Part->GetComponentTransform());
            // The last interval retains its full conservative travel allowance when contact was between two keys.
            const int32 Count = bGrounded ? Door.GroundLastSample + 1 : Collider.Sweep.Num();
            return MakeArrayView(Collider.Sweep).Left(Count).ContainsByPredicate([&](const FShipDoor::FMovementCollider::FSample& Sample) {
                const FTransform Pose = BodyOffset * Sample.Pose * ShipFrame;
                // Map the grown box to the collider's current physics frame without changing the live door pose.
                const FVector InCurrent = Current.TransformPositionNoScale(Pose.InverseTransformPositionNoScale(Position));
                const FQuat InCurrentRotation = Current.GetRotation() * Pose.GetRotation().Inverse() * Rotation;
                const FVector Half = Box->GetScaledBoxExtent() + FVector(Sample.TravelCm * Scale.X);
                return Body->OverlapTest(InCurrent, InCurrentRotation, FCollisionShape::MakeBox(Half));
            });
        });
    });
}

void ASCVehicle::RememberDoorPanelLabel(const USCRigComponent* Rig, const FSCUiBinding& Binding)
{
    USCRigComponent* Key = const_cast<USCRigComponent*>(Rig);
    if (Rig && !Binding.DoorLabel.IsEmpty() && !DoorPanelLabels.Contains(Key)) DoorPanelLabels.Add(Key, Binding.DoorLabel);
}

void ASCVehicle::BuildShipDoors()
{
    ShipDoors.Reset(Doors.Num());
    TArray<FString> Labels;
    for (const FSCDoorInteraction& Door : Doors)
    {
        FShipDoor& Data = ShipDoors.AddDefaulted_GetRef();
        FString Label = Door.DisplayName;
        if (Door.Rig)
        {
            const FSCDoorRecord* Record = DoorRecords.Find(Door.Rig.Get());
            Data.bLocked = Record && Record->Door.bIsLocked.Get(false);
            Data.Aperture = DoorAperture(*this, Door, Data.MovementColliders);
            BuildMovementSweep(*this, Door, Data);
            const FSCSceneInstance* Source = Manifest.Children.FindByPredicate([&](const FSCSceneInstance& Item) {
                return Item.EntityName == Door.Rig->OwnerEntity;
            });
            if (Source)
            {
                Data.bRamp = SCGangwayGround::IsRampRole(Source->ItemType, Source->ItemSubType,
                    Source->PortPath.IsEmpty() ? FString() : Source->PortPath.Last());
                if (Data.bRamp) BuildGangwayProbes(ShipDoors.Num() - 1);
                if (!Source->DisplayName.IsEmpty()) Label = Source->DisplayName;
                else if (!Source->PortPath.IsEmpty())
                {
                    Label = Source->PortPath.Last();
                    Label.RemoveFromStart(TEXT("hardpoint_"), ESearchCase::IgnoreCase);
                    Label.ReplaceInline(TEXT("_"), TEXT(" "));
                    if (!Label.IsEmpty()) Label[0] = FChar::ToUpper(Label[0]);
                }
            }
            if (Data.Aperture.IsValid && !LightAreas.IsEmpty())
            {
                const FVector Extent = Data.Aperture.GetExtent();
                int32 Axis = Extent.Y < Extent.X ? 1 : 0;
                if (Extent.Z < Extent[Axis]) Axis = 2;
                const FVector Centre = Data.Aperture.GetCenter();
                // Probe each side of the opening. Start close to its faces and allow a gap between authored room volumes.
                for (double Gap : {10.0, 25.0, 50.0})
                {
                    FVector Offset(ForceInit);
                    Offset[Axis] = Extent[Axis] + Gap;
                    const FString A = LightRoomAt(GetActorTransform().TransformPosition(Centre + Offset));
                    const FString B = LightRoomAt(GetActorTransform().TransformPosition(Centre - Offset));
                    const ESCShipDoorGroup Estimate = FSCShipDoorPolicy::Classify(true, A, B);
                    if (Estimate != ESCShipDoorGroup::Other)
                    {
                        Data.Group = Estimate;
                        Data.GroupSource = TEXT("room_volumes");
                        if (Estimate == ESCShipDoorGroup::Interior) break; // a room on either side is stronger evidence
                    }
                }
            }
            if (const FString* PanelLabel = DoorPanelLabels.Find(Door.Rig.Get())) Label = *PanelLabel;
        }
        Labels.Add(MoveTemp(Label));
    }
    for (int32 Id = 0; Id < ShipDoors.Num(); ++Id) // one lock for a loading platform and its gates
        if (ShipDoors[Id].bLocked) ShipDoors[OrderedDoor(Id)].bLocked = true;
    SCHangarWaypoints::NumberDuplicates(Labels);
    for (int32 Id = 0; Id < ShipDoors.Num(); ++Id) ShipDoors[Id].Label = MoveTemp(Labels[Id]);
    RefreshPanelScreens();
}

FString ASCVehicle::ShipDoorLabel(int32 Index) const
{
    if (ShipDoors.IsValidIndex(Index) && !ShipDoors[Index].Label.IsEmpty()) return ShipDoors[Index].Label;
    return Doors.IsValidIndex(Index) ? Doors[Index].DisplayName : FString();
}

bool ASCVehicle::IsDoorLocked(int32 Index) const
{
    Index = OrderedDoor(Index);
    return ShipDoors.IsValidIndex(Index) && ShipDoors[Index].bLocked;
}

bool ASCVehicle::SetDoorLocked(int32 Index, bool bLocked)
{
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig || IsLiftControlled(Index)) return false;
    Index = OrderedDoor(Index);
    if (!ShipDoors.IsValidIndex(Index)) ShipDoors.SetNum(Doors.Num());
    if (FArbiterSession* S = Grants()) S->Secure.Remove(Index); // a lock set (or an unlock accepted) ends a pending secure
    FShipDoor& Door = ShipDoors[Index];
    if (Door.bLocked == bLocked) return true;
    Door.bLocked = bLocked;
    OnDoorMotion.Broadcast(this, Index, false, bLocked ? EDoorMotion::Locked : EDoorMotion::Unlocked); // WP-A1
    RefreshPanelScreens();
    return true;
}

FName ASCVehicle::ShipLinkPlayer() const
{
    if (const USCShipLinkSubsystem* ShipLink = USCShipLinkSubsystem::Get(this)) return ShipLink->GetPlayer();
    return TEXT("you");
}

FString ASCVehicle::DoorOrderRefusal(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse) const
{
    bool bLocked = false;
    if (!RegistrarDoorLock(Index, bLocked)) return TEXT("Grant service unavailable");
    return DoorOrderRefusalAt(Index, Action, Actor, LocalUse, bLocked);
}

FString ASCVehicle::DoorOrderRefusalAt(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse, bool bLocked) const
{
    // Access checks (role, cargo, an occupied doorway, a pending secure) are this instance's; the lock is the caller's: the
    // registrar's bit for a shared order, the door's own otherwise. A loading platform's doors refuse for each other.
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig) return TEXT("No such door");
    if (IsLiftControlled(Index)) return TEXT("Lift-controlled door");
    const USCShipLinkSubsystem* ShipLink = USCShipLinkSubsystem::Get(this);
    const ESCShipRole ActorRole = ShipLink ? ShipLink->RoleOf(Actor, this) : ESCShipRole::None;
    const bool bLocalInside = LocalUse.IsSet() && IsInsideLightArea(LocalUse.GetValue());
    if (HasCargoRelock(Index))
    {
        if (Action == ESCShipDoorAction::Open && ActorRole != ESCShipRole::Owner) return TEXT("Locked");
        if (Action == ESCShipDoorAction::Lock || Action == ESCShipDoorAction::Unlock) return TEXT("Door in use by cargo");
    }
    if (Action == ESCShipDoorAction::Close)
        if (const FString Why = DoorInUse(Index); !Why.IsEmpty()) return Why;
    if (IsSecurePending(Index) && Action == ESCShipDoorAction::Open) return TEXT("Securing");
    for (const int32 Door : DoorsTogether(Index))
        if (const FString Why = FSCShipDoorPolicy::Refusal(ActorRole, Action, bLocked, ShipDoors.IsValidIndex(Door) ? ShipDoors[Door].Group : ESCShipDoorGroup::Other,
                                                           bLocalInside); !Why.IsEmpty())
            return Why;
    return {};
}

FString ASCVehicle::ExecuteDoorOrder(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse, bool bCheck,
                                     TOptional<bool> bLockedNow)
{
    if (bCheck)
        if (const FString Refusal = DoorOrderRefusalAt(Index, Action, Actor, LocalUse, bLockedNow.Get(IsDoorLocked(Index))); !Refusal.IsEmpty())
            return Refusal;
    if (Action == ESCShipDoorAction::Lock || Action == ESCShipDoorAction::Unlock)
        return SetDoorLocked(Index, Action == ESCShipDoorAction::Lock) ? FString() : FString(TEXT("Lock unavailable"));
    const bool bOpen = Action == ESCShipDoorAction::Open;
    if (IsDoorOrderMet(Index, bOpen)) return {};
    return PlayDoor(Index, bOpen, 0.f, 0, Actor, LocalUse) ? FString() : FString(TEXT("Door cannot move"));
}

FString ASCVehicle::OrderShipDoor(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse,
                                  TFunction<void(const FString& Result)> OnOutcome)
{
    // Refusals are checked at the head of the door's queue, against the state the orders before it leave (an open after an
    // unlock) and, for a shared order, the registrar's bits: nothing is refused here from the local door.
    return RequestDoorGrant(Index, Action, Actor, LocalUse, MoveTemp(OnOutcome), true);
}

bool ASCVehicle::IsStrictDoor(int32 Index) const
{
    return Doors.IsValidIndex(Index) && SCGrants::IsBundleWorld(this) && SCGrants::For(*this, ESCGrantKind::Door).IsShared();
}

FString ASCVehicle::ToggleShipDoor(int32 Index, bool bLockControl, FName Actor, const TOptional<FVector>& LocalUse)
{
    if (!IsStrictDoor(Index))
    {
        bool bLocked = false; // a shared door's: the registrar's
        if (bLockControl && !RegistrarDoorLock(Index, bLocked)) return TEXT("Grant service unavailable");
        const ESCShipDoorAction Action = bLockControl ? (bLocked ? ESCShipDoorAction::Unlock : ESCShipDoorAction::Lock)
                                                      : (IsDoorOpen(Index) ? ESCShipDoorAction::Close : ESCShipDoorAction::Open);
        return OrderShipDoor(Index, Action, Actor, LocalUse);
    }
    // One snapshot gives the decision and the fence; unavailable, the press is refused (nothing is decided from the rig).
    FDoorSnapshot Snap;
    if (!ReadDoorSnapshot(Index, SCGrants::DoorKey(*this, Index), Snap))
    {
        UE_LOG(LogTemp, Display, TEXT("DOOR_TOGGLE_REFUSED door=%d: the registrar's state is unavailable"), Index);
        return TEXT("Grant service unavailable");
    }
    const ESCShipDoorAction Action = bLockControl ? (Snap.Bits.bLocked ? ESCShipDoorAction::Unlock : ESCShipDoorAction::Lock)
                                                  : (Snap.Bits.bOpen ? ESCShipDoorAction::Close : ESCShipDoorAction::Open);
    return RequestDoorGrant(Index, Action, Actor, LocalUse, {}, true, Snap.Epoch);
}

FString ASCVehicle::RequestDoorGrant(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse,
                                     TFunction<void(const FString&)> OnOutcome, bool bCheck, TOptional<uint64> FenceEpoch, TFunction<void(uint64)> OnGrantedEpoch,
                                     bool bOnlyAfterOwnWrite)
{
    FDoorGrant Grant;
    Grant.Fence = FenceEpoch;
    Grant.OnGrantedEpoch = MoveTemp(OnGrantedEpoch);
    Grant.bOnlyAfterOwnWrite = bOnlyAfterOwnWrite;
    Grant.Action = Action;
    Grant.Actor = Actor;
    Grant.LocalUse = LocalUse;
    Grant.bCheck = bCheck;
    if (OnOutcome) Grant.Waiters.Add(MoveTemp(OnOutcome));
    const TOptional<FString> Inline = EnqueueDoorGrant(Index, MoveTemp(Grant));
    return Inline.IsSet() ? Inline.GetValue() : FString();
}

bool ASCVehicle::FencedDoorPlay(int32 Index, bool bOpen, FName Actor, bool bCargoAccess, float Speed, TFunction<void(const FString& Result)> OnOutcome,
                                TOptional<uint64> FenceEpoch)
{
    if (!Doors.IsValidIndex(Index)) return false;
    FDoorGrant Grant;
    Grant.Fence = FenceEpoch;
    Grant.Action = bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close;
    Grant.Actor = Actor;
    Grant.bCheck = false;
    Grant.bPlay = true;
    Grant.bPlayOpen = bOpen;
    Grant.bCargoAccess = bCargoAccess;
    Grant.Speed = Speed;
    Grant.Lift = EmittingLift; // a lift's own consequence: dropped if that lift's control ends first
    if (const FLiftGrant* L = EmittingLift != INDEX_NONE ? LiftGrantOf(EmittingLift) : nullptr) Grant.LiftFence = L->Fence;
    if (OnOutcome) Grant.Waiters.Add(MoveTemp(OnOutcome));
    const TOptional<FString> Inline = EnqueueDoorGrant(Index, MoveTemp(Grant));
    return !Inline.IsSet() || Inline->IsEmpty();
}

bool ASCVehicle::IsLockOrder(const FDoorGrant& Grant)
{
    return !Grant.bPlay && (Grant.Action == ESCShipDoorAction::Lock || Grant.Action == ESCShipDoorAction::Unlock);
}

ASCVehicle::FDoorBits ASCVehicle::DoorGrantTarget(const FDoorGrant& Grant, const FDoorBits& Base)
{
    // The order's own bit; the other one from Base (the registrar's snapshot, or the local door with the immediate arbiter).
    FDoorBits Out = Base;
    if (IsLockOrder(Grant))
    {
        Out.bLocked = Grant.Action == ESCShipDoorAction::Lock;
        return Out;
    }
    Out.bOpen = Grant.bPlay ? Grant.bPlayOpen : Grant.Action == ESCShipDoorAction::Open;
    Out.bAtRest = false;
    return Out;
}

bool ASCVehicle::DoorGrantSatisfied(const FDoorGrant& Grant, const FDoorBits& Base)
{
    const FDoorBits Want = DoorGrantTarget(Grant, Base);
    return IsLockOrder(Grant) ? Base.bLocked == Want.bLocked : !Base.bAtRest && Base.bOpen == Want.bOpen;
}

int64 ASCVehicle::FDoorBits::Value() const { return bAtRest ? SCGrants::DoorRestValue(bLocked) : SCGrants::DoorValue(bOpen, bLocked); }

TOptional<FString> ASCVehicle::EnqueueDoorGrant(int32 Index, FDoorGrant&& Grant)
{
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig)
    {
        for (const TFunction<void(const FString&)>& W : Grant.Waiters) W(TEXT("No such door"));
        return FString(TEXT("No such door"));
    }
    Index = OrderedDoor(Index); // a loading platform is one door to the registrar, locks included
    // Review r9 (S2): new work goes into the current session's state (swapped first when the session changed, #10); review
    // r10 #4: the one whose generation is sampled below, found again by its serial after the admission's calls.
    const uint64 Serial = GrantsForNew();
    // A stable id for the order: its outcome, and its correction's, complete this order and no other.
    Grant.OrderId = ++NextDoorOrderId;
    Grant.Session = SCGrants::ForNew(this).SessionGeneration(); // review r7 #12: stamped with its session
    // Review r8 #7 (I2): in a bundle world a shared door's order made while its arbiter has no live session belongs to none:
    // refused here, never carried into the next session. Elsewhere an arbiter may have no sessions (0): it takes the order.
    const bool bGated = SCGrants::RefusesNew(*this);
    if (!Grant.Session && SCGrants::ForNew(this).IsShared() && (bGated || SCGrants::IsBundleWorld(this)))
    {
        // Review r10 (I4): the admission gate's refusal (a ship registering or leaving) told as one, apart from no session.
        const TCHAR* Why = bGated ? TEXT("Ship not accepting orders") : TEXT("Grant service unavailable");
        for (const TFunction<void(const FString&)>& W : Grant.Waiters) W(Why);
        return FString(Why);
    }
    // Behind a pending one it waits its turn. One for the same action joins the last queued, if it would end the same way
    // (the same lift consequence under the same lift fence, or neither): a dropped lift consequence takes no other order.
    FArbiterSession* State = Grants(Serial);
    if (!State)
    {
        for (const TFunction<void(const FString&)>& W : Grant.Waiters) W(TEXT("Grant session ended"));
        return FString(TEXT("Grant session ended"));
    }
    FArbiterSession& S = *State;
    if (TArray<FDoorGrant>* Queue = S.DoorGrants.Find(Index))
    {
        FDoorGrant& Last = Queue->Last();
        // An order with its own fence or a follow-up (a toggle, a secure close) joins none and is joined by none: its fence
        // and its continuation are its own.
        if (Last.bPlay == Grant.bPlay && Last.Action == Grant.Action && Last.bCargoAccess == Grant.bCargoAccess && !Last.bInFlight && Last.Session == Grant.Session &&
            Last.Lift == Grant.Lift && Last.LiftFence == Grant.LiftFence && !Last.Fence.IsSet() && !Grant.Fence.IsSet() && !Last.OnGrantedEpoch &&
            !Grant.OnGrantedEpoch)
        {
            Last.Waiters.Append(MoveTemp(Grant.Waiters));
            return {};
        }
        Queue->Add(MoveTemp(Grant));
        return {};
    }
    // Every order, a no-op included, is resolved at the head of the queue (IssueDoorGrant).
    S.DoorGrants.Add(Index).Add(MoveTemp(Grant));
    // The immediate arbiter decides inside the call: the order's own result is the call's.
    return IssueDoorGrant(Index);
}

bool ASCVehicle::PresentDoorBits(int32 Index, const FDoorBits& Bits)
{
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig) return false;
    bool bChanged = false;
    if (IsDoorLocked(Index) != Bits.bLocked) bChanged |= SetDoorLocked(Index, Bits.bLocked);
    if (!Bits.bAtRest && !IsDoorOrderMet(Index, Bits.bOpen)) bChanged |= PlayDoor(Index, Bits.bOpen);
    if (bChanged)
        UE_LOG(LogTemp, Display, TEXT("DOOR_REMOTE door=%d open=%d locked=%d at_rest=%d label=\"%s\""), Index, Bits.bOpen, Bits.bLocked, Bits.bAtRest,
               *ShipDoorLabel(Index));
    return bChanged;
}

bool ASCVehicle::ReadDoorSnapshot(int32 Index, const FSCGrantKey& Key, FDoorSnapshot& Out) const
{
    // One read of the registrar gives the value and the epoch together. False: unavailable (no session, the denying
    // arbiter, a failed read), held (doors are never claimed), or a value that is no door state.
    if (FailDoorSnapshotReadsForTests > 0)
    {
        --FailDoorSnapshotReadsForTests;
        return false;
    }
    Index = OrderedDoor(Index); // Key names the platform for each of its gates: what was never written is the platform's too
    FSCGrantView View;
    if (!Doors.IsValidIndex(Index) || !SCGrants::For(this).Read(Key, View) || View.Holder) return false;
    Out.Epoch = View.Epoch;
    Out.bWritten = View.Value != 0;
    // Never written: every instance's door is at its authored rest (bStartsOpen from the asset, unlocked); the first write
    // establishes the registrar's value. A loading platform's rest is none of its two ends.
    Out.Bits = FDoorBits{Doors[Index].bStartsOpen, false, LoadingPlatformOf(Index) != INDEX_NONE};
    if (!Out.bWritten) return true;
    Out.Bits.bAtRest = View.Value == SCGrants::DoorRestValue(false) || View.Value == SCGrants::DoorRestValue(true);
    Out.Bits.bLocked = View.Value == SCGrants::DoorRestValue(true);
    return Out.Bits.bAtRest || SCGrants::DecodeDoor(View.Value, Out.Bits.bOpen, Out.Bits.bLocked);
}

bool ASCVehicle::RegistrarDoorLock(int32 Door, bool& bOutLocked, TOptional<uint64>* OutFence) const
{
    // Review r9 #19, r10 #12: the registrar read as IssueDoorGrant reads it (ReadDoorSnapshot: never written is the authored
    // rest, unlocked), for every shared door (a legacy one too), and an unavailable snapshot stays unavailable (never the
    // rendered bit). A strict door's epoch is the fence a caller binds its own check to (elsewhere an order is resolved at the
    // head of its queue, behind this instance's own writes: no fence). A local door: its own lock.
    bOutLocked = IsDoorLocked(Door);
    if (OutFence) OutFence->Reset();
    if (!Doors.IsValidIndex(Door) || !SCGrants::For(*this, ESCGrantKind::Door).IsShared()) return true;
    FDoorSnapshot Snap;
    if (!ReadDoorSnapshot(Door, SCGrants::DoorKey(*this, Door), Snap)) return false;
    bOutLocked = Snap.Bits.bLocked;
    if (OutFence && IsStrictDoor(Door)) *OutFence = Snap.Epoch;
    return true;
}

bool ASCVehicle::SyncDoorFromRegistrar(int32 Index, const FSCGrantKey& Key)
{
    // Presentation only: the door shows the registrar's value (a refused presentation is tried again by the watch).
    FDoorSnapshot Snap;
    if (!ReadDoorSnapshot(Index, Key, Snap) || !Snap.bWritten) return false;
    PresentDoorBits(Index, Snap.Bits);
    return true;
}

bool ASCVehicle::IsOwnerCargoOpen(int32 Index, bool bOpen, bool bCargoAccess, FName Actor) const
{
    // As PlayDoor decides it: the owner's cargo access opens a locked door and unlocks it for the cargo (relocked after).
    const USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(this);
    return bOpen && bCargoAccess && Link && Link->RoleOf(Actor, this) == ESCShipRole::Owner && Doors.IsValidIndex(Index) &&
           !IsLiftControlled(Index) && !IsSecurePending(Index);
}

bool ASCVehicle::LiftAuthorityNow(int32 LiftIndex, uint64 Fence) const { return LiftAuthority(LiftIndex, Fence) == ELiftAuthority::Holds; }

ASCVehicle::ELiftAuthority ASCVehicle::LiftAuthority(int32 LiftIndex, uint64 Fence) const
{
    // Read from the registrar now (never the cached hold): this actor holds the lift under that fence, unexpired. The lift's
    // own arbiter (WP-F9 §5, per resource): an environment's lift in a bundle world is local, so its operator always holds
    // it (the per-actor arbiter would read a lift key the shared arbiter never holds and drop the lift's consequences).
    ISCArbiter& Arbiter = SCGrants::For(*this, ESCGrantKind::Lift);
    if (!Arbiter.IsShared()) return ELiftAuthority::Holds;
    if (!Lifts.IsValidIndex(LiftIndex)) return ELiftAuthority::Lost;
    FSCGrantView View;
    if (!Arbiter.Read(SCGrants::LiftKey(*this, LiftIndex), View)) return ELiftAuthority::Unknown; // review r10: no read, no verdict
    return View.Holder == Arbiter.Actor() && View.Holder != 0 && (!Fence || View.Epoch == Fence) && (!View.Expires || View.Expires > View.Tick)
        ? ELiftAuthority::Holds
        : ELiftAuthority::Lost;
}

TFunction<void(TFunction<void()> Submit)> ASCVehicle::DoorCorrectionTestHook;
TFunction<bool(const ASCVehicle&, int32)> ASCVehicle::PlayDoorRefuseTestHook;
TFunction<void(const ASCVehicle&, int32, uint64)> ASCVehicle::BeforeTerminalLockTestHook;
int32 ASCVehicle::FailDoorSnapshotReadsForTests = 0;
TFunction<bool(const ASCVehicle&, int32)> ASCVehicle::PresentedWriteTestHook;

TOptional<ASCVehicle::FDoorGrant> ASCVehicle::TakeDoorHead(int32 Index, uint64 Serial, uint64 OrderId)
{
    TOptional<FDoorGrant> Out;
    FArbiterSession* S = Grants(Serial);
    TArray<FDoorGrant>* Queue = S ? S->DoorGrants.Find(Index) : nullptr;
    if (!Queue || Queue->IsEmpty() || (*Queue)[0].OrderId != OrderId) return Out;
    Out = MoveTemp((*Queue)[0]);
    Queue->RemoveAt(0);
    if (Queue->IsEmpty()) S->DoorGrants.Remove(Index);
    return Out;
}

TOptional<FString> ASCVehicle::IssueDoorGrant(int32 Index)
{
    TOptional<FString> First; // the result of the first order handled here, when it is decided inside this call
    const FArbiterSession* State = Grants();
    if (!State) return First;
    // I3: every call below may run outside code (the provider, the arbiter, a waiter, a delegate, a door-use query), which may
    // answer the head, move it or end the session. So the queue is never held: the order waiting at its head is found anew
    // before each use, and named by its id.
    const uint64 Serial = State->Serial;
    auto Waiting = [&]() -> FDoorGrant* {
        TArray<FDoorGrant>* Queue = DoorQueue(Index, Serial);
        return Queue && !Queue->IsEmpty() && !(*Queue)[0].bInFlight ? &(*Queue)[0] : nullptr;
    };
    auto AnswerHead = [&](uint64 OrderId, const FString& Answer) {
        const TOptional<FDoorGrant> Done = TakeDoorHead(Index, Serial, OrderId);
        if (!Done) return;
        if (!First.IsSet()) First = Answer;
        for (const TFunction<void(const FString&)>& W : Done->Waiters) W(Answer);
    };
    if (!Waiting()) return First;
    // The denying arbiter while the ship's placement is not registered or is being torn down (review r4 #4, #5).
    ISCArbiter& Arbiter = SCGrants::ForNew(this);
    const bool bShared = Arbiter.IsShared();
    const FSCGrantKey Key = SCGrants::DoorKey(*this, Index);
    // Review r7 #12: orders made in another session (a restart since) are that session's: settled with their waiters before
    // anything is written here.
    const uint64 SessionNow = Arbiter.SessionGeneration();
    while (const FDoorGrant* Head = Waiting())
    {
        if (!Head->Session || Head->Session == SessionNow) break;
        UE_LOG(LogTemp, Display, TEXT("DOOR_GRANT door=%d id=%016llx order=%llu settled: made in session %llu, the arbiter's is now %llu"), Index,
               (unsigned long long)Key.Id, (unsigned long long)Head->OrderId, (unsigned long long)Head->Session, (unsigned long long)SessionNow);
        AnswerHead(Head->OrderId, TEXT("Grant session ended"));
    }
    if (!Waiting()) return First;
    // The state every order is resolved from. Shared: one successfully decoded registrar snapshot (both bits and the
    // epoch), never the local door. A read that fails refuses the queued orders (no write at a guessed epoch, no no-op
    // success). The immediate arbiter: the local door, as before N5b.
    FDoorSnapshot Snap;
    if (!bShared)
    {
        Snap.Bits = FDoorBits{IsDoorOpen(Index), IsDoorLocked(Index)};
        Snap.bWritten = true;
    }
    else if (!ReadDoorSnapshot(Index, Key, Snap))
    {
        UE_LOG(LogTemp, Warning, TEXT("DOOR_GRANT door=%d id=%016llx: the registrar's state is unavailable; its queued orders are refused"), Index,
               (unsigned long long)Key.Id);
        while (const FDoorGrant* Head = Waiting()) AnswerHead(Head->OrderId, TEXT("Grant service unavailable"));
        return First;
    }
    else if (Snap.bWritten) PresentDoorBits(Index, Snap.Bits); // presentation only (it notifies)
    // Orders refused or already satisfied by that state are answered without a write. Shared, a door never written always
    // takes its first write. A satisfied lock order still clears a pending secure close (an unlock accepted while it plays).
    // A lift's consequence goes only while this actor still holds that lift under its fence (read now, not the cache).
    TOptional<FDoorGrant> Issued;
    while (const FDoorGrant* Waits = Waiting())
    {
        const FDoorGrant Head = *Waits;
        const ELiftAuthority Lift = Head.Lift == INDEX_NONE ? ELiftAuthority::Holds : LiftAuthority(Head.Lift, Head.LiftFence);
        FString Answer = Lift == ELiftAuthority::Holds ? FString() : FString(Lift == ELiftAuthority::Unknown ? TEXT("Grant service unavailable") : TEXT("Lift control ended"));
        if (Answer.IsEmpty() && Head.bCheck) Answer = DoorOrderRefusalAt(Index, Head.Action, Head.Actor, Head.LocalUse, Snap.Bits.bLocked);
        // A local preview between endpoints has no known door state. A close still has to move it.
        const bool bCanSkipMotion = bShared || IsLockOrder(Head) || IsDoorOrderMet(Index, DoorGrantTarget(Head, Snap.Bits).bOpen);
        const bool bMet = Answer.IsEmpty() && Snap.bWritten && bCanSkipMotion && DoorGrantSatisfied(Head, Snap.Bits);
        // The owner's cargo open of a locked door is a two-bit transition: open and unlocked (the relock is a later lock order).
        const bool bCargoUnlock = Answer.IsEmpty() && Head.bPlay && Snap.Bits.bLocked && IsOwnerCargoOpen(Index, Head.bPlayOpen, Head.bCargoAccess, Head.Actor);
        FDoorGrant* Still = Waiting();
        if (!Still || Still->OrderId != Head.OrderId) continue; // answered or moved under the checks above: resolved again
        if (Answer.IsEmpty() && !bMet)
        {
            Still->bInFlight = true;
            Still->bCargoUnlock = bCargoUnlock;
            Issued = *Still;
            break;
        }
        if (bMet && IsLockOrder(Head))
            if (FArbiterSession* X = Grants(Serial)) X->Secure.Remove(Index);
        AnswerHead(Head.OrderId, Answer);
        // Review r2 finding 5: an order the snapshot already satisfies goes on as one granted at that snapshot's epoch (a
        // secure close queued behind another close: its lock, fenced on the epoch that shows the door closed).
        // Not after its session: a waiter above may have ended it.
        if (bMet && Head.OnGrantedEpoch && !Head.bOnlyAfterOwnWrite && Grants(Serial)) Head.OnGrantedEpoch(Snap.Epoch);
    }
    if (!Issued) return First;
    // The target: the order's bit, the other from the snapshot (an open keeps the registrar's lock, a lock keeps its open),
    // written in one atomic write conditional on the snapshot's epoch: any write after it wins, and this one is denied.
    FDoorBits Target = DoorGrantTarget(*Issued, Snap.Bits);
    if (Issued->bCargoUnlock) Target.bLocked = false;
    const FDoorBits Base = Snap.Bits;
    const uint64 OrderId = Issued->OrderId;
    const TOptional<uint64> Fence = Issued->Fence;
    int64 Written = Target.Value();
    // The write's value and its provenance (WP-F9 §5): the order's target over the registrar's snapshot, by its producer.
    const FName Producer = Key.Kind == ESCGrantKind::ShipDoor ? FName(TEXT("ship_door_order")) : FName(TEXT("door_order"));
    FSCGrantValue Value = FSCGrantValue::Decided(Written, Producer);
#if WITH_DEV_AUTOMATION_TESTS
    if (PresentedWriteTestHook && PresentedWriteTestHook(*this, Index))
    {
        // Tests: the door's rendered state at the production write site (the negative control the audit must name).
        Written = SCGrants::DoorValue(IsDoorOpen(Index), IsDoorLocked(Index));
        Value = FSCGrantValue::PresentedForTests(Written, Producer);
    }
#endif
    const TSharedRef<TOptional<FString>> Inline = MakeShared<TOptional<FString>>();
    const TSharedRef<bool> bReturned = MakeShared<bool>(false);
    const TWeakObjectPtr<ASCVehicle> Weak(this);
    // Answers the head order if it is still this one (a dropped lift consequence was answered already), then the next one is
    // resolved from a new snapshot.
    auto Finish = [Weak, Index, Inline, bReturned, OrderId, Serial](const FString& Result, const FSCGrantOutcome& O) {
        ASCVehicle* Self = Weak.Get();
        if (!Self) return;
        if (const TOptional<FDoorGrant> Done = Self->TakeDoorHead(Index, Serial, OrderId)) // review r9 (S2): this order's session only
        {
            const TArray<FDoorGrant>* Behind = Self->DoorQueue(Index, Serial);
            if (!O.bImmediate)
                UE_LOG(LogTemp, Display, TEXT("DOOR_GRANT door=%d id=%016llx order=%llu action=%d play=%d granted=%d superseded=%d epoch=%llu current=%llu tick=%llu result=\"%s\" queued=%d"),
                       Index, (unsigned long long)SCGrants::DoorId(*Self, Index), (unsigned long long)OrderId, int32(Done->Action), Done->bPlay, O.bGranted,
                       O.bSuperseded, (unsigned long long)O.Epoch, (unsigned long long)O.CurrentEpoch, (unsigned long long)O.Tick, *Result, Behind ? Behind->Num() : 0);
            if (!*bReturned) *Inline = Result;
            for (const TFunction<void(const FString&)>& W : Done->Waiters) W(Result);
        }
        // A failing session starts nothing: the orders behind are settled when it ends.
        if (!O.bSessionFailing && Self->DoorQueue(Index, Serial)) Self->IssueDoorGrant(Index);
    };
    // A write made from an observed snapshot is fenced on that snapshot's epoch (WP-F9 §5): a competing write since makes
    // it fail its fence, and the door stays as that write left it.
    const uint64 Request = Arbiter.WriteValueAt(Key, Value, Fence.Get(Snap.Epoch), [Weak, Index, Key, Target, Base, Written, OrderId, Serial, Finish](const FSCGrantOutcome& O) {
        ASCVehicle* Self = Weak.Get();
        TArray<FDoorGrant>* Q = Self ? Self->DoorQueue(Index, Serial) : nullptr;
        if (!Q || Q->IsEmpty() || (*Q)[0].OrderId != OrderId) return; // dropped meanwhile (its lift's control ended, a swap)
        const FDoorGrant Head = (*Q)[0]; // a copy: presenting a value below may play the door
        if (!O.IsDecided())
        {
            Finish(O.UndecidedReason(), O); // review r10 (I4): never told as another actor's write
            return;
        }
        if (O.bSessionFailing)
        {
            // The order is answered by its decision; the door does not move for it and nothing follows it.
            Finish(O.bGranted ? FString() : FString(O.bSuperseded ? TEXT("Door order superseded") : TEXT("Door in use")), O);
            return;
        }
        if (!O.bGranted)
        {
            // Contention: another actor's write came first (denied) or won after this one (superseded). This one does not
            // move the door; the order is resolved again against a new snapshot: satisfied by it, it succeeds.
            FDoorSnapshot Now;
            const bool bRead = Self->ReadDoorSnapshot(Index, Key, Now);
            if (bRead && Now.bWritten) Self->PresentDoorBits(Index, Now.Bits);
            const bool bSatisfied = bRead && Now.bWritten && DoorGrantSatisfied(Head, Now.Bits) &&
                (!Head.bCheck || Self->DoorOrderRefusalAt(Index, Head.Action, Head.Actor, Head.LocalUse, Now.Bits.bLocked).IsEmpty());
            // Satisfied by the write that won, it goes on at the epoch that shows it (as an order satisfied at issue does).
            if (bSatisfied && Head.OnGrantedEpoch && !Head.bOnlyAfterOwnWrite && Self->DoorQueue(Index, Serial)) Head.OnGrantedEpoch(Now.Epoch);
            Finish(bSatisfied ? FString() : FString(!bRead ? TEXT("Grant service unavailable") : O.bSuperseded ? TEXT("Door order superseded") : TEXT("Door in use")), O);
            return;
        }
        if (Head.OnGrantedEpoch) Head.OnGrantedEpoch(O.Epoch); // accepted: its follow-up is fenced on this terminal epoch
        FString Result;
        FDoorBits Taken = Target;
        if (!O.bImmediate && Head.Lift != INDEX_NONE && !Self->LiftAuthorityNow(Head.Lift, Head.LiftFence))
        {
            // Granted, but the lift it is a consequence of is no longer this actor's: nothing moves, and the registrar is put
            // back to the state the write found (conditional on this write's fence, so a later write still wins).
            Result = TEXT("Lift control ended");
            Taken = Base;
        }
        else if (IsLockOrder(Head))
        {
            // A lock order checks access first and only then changes the lock. Refused, nothing changed: the registrar is put
            // back to the prior lock.
            Result = Self->ExecuteDoorOrder(Index, Head.Action, Head.Actor, Head.LocalUse, Head.bCheck, Base.bLocked);
            Taken.bLocked = Result.IsEmpty() ? Self->IsDoorLocked(Index) : Base.bLocked;
        }
        else
        {
            // The written lock is presented first (the cargo open unlocks the door itself, PlayDoor, and arms its relock), then
            // the order moves the door (its access checks are this instance's).
            if (!O.bImmediate && !Head.bCargoUnlock && Self->IsDoorLocked(Index) != Target.bLocked) Self->SetDoorLocked(Index, Target.bLocked);
            // Review r3 #4: strict, the accepted cargo transition (open and unlocked in the registrar) arms the relock, bound to its
            // epoch (r4 #9), whatever the playback below does: a refused fragment never leaves the door unlocked with nothing
            // to lock it again. Elsewhere the playback arms it (PlayDoor), and a refused one is corrected in the registrar.
            // Review r9 (S2): in this order's own session state, found again after the lock's presentation above.
            if (Head.bCargoUnlock && Self->IsStrictDoor(Index))
            {
                if (FArbiterSession* X = Self->Grants(Serial)) X->Relocks.Add(Index, {++Self->NextRelockId, O.Epoch});
                Self->UpdateTickEnabled(); // the relock is ticked, also when nothing plays
            }
            Result = Head.bPlay
                ? (Self->PlayDoor(Index, Head.bPlayOpen, Head.Speed, 0, Head.Actor, {}, Head.bCargoAccess) ? FString() : FString(TEXT("Door cannot move")))
                : Self->ExecuteDoorOrder(Index, Head.Action, Head.Actor, Head.LocalUse, Head.bCheck, Target.bLocked);
            // The relock that the playback armed is bound to this write too.
            if (FArbiterSession* X = Head.bCargoUnlock && !O.bImmediate ? Self->Grants(Serial) : nullptr)
                if (FArbiterSession::FRelock* Relock = X->Relocks.Find(Index)) Relock->Epoch = O.Epoch;
            // What the door took: its open as it shows it; the lock as written, or (the cargo open) as the play left it.
            Taken.bOpen = Self->IsDoorOpen(Index);
            Taken.bAtRest = Base.bAtRest && !Result.IsEmpty();
            if (Head.bCargoUnlock) Taken.bLocked = Self->IsDoorLocked(Index);
        }
        const int64 Shown = Taken.Value();
        if (O.bImmediate || Shown == Written)
        {
            Finish(Result, O);
            return;
        }
        // WP-F9 §5 (no write-back): strict, the registrar keeps the accepted target; a door that does not take it writes no
        // correction, reports the failure locally and presents the registrar's value when it next syncs.
        if (SCGrants::IsBundleWorld(Self))
        {
            ++Self->DoorPresentationFailures;
            UE_LOG(LogTemp, Warning, TEXT("DOOR_PRESENTATION_FAILED door=%d id=%016llx target=%lld shown=%lld result=\"%s\""), Index, (unsigned long long)Key.Id,
                   (long long)Written, (long long)Shown, *Result);
            Self->SyncDoorFromRegistrar(Index, Key);
            Finish(Result, O);
            return;
        }
        // Granted but not taken as written (refused or changed when it came to move): the resource is corrected to what the
        // door took, conditional on the epoch this write left (its terminal fence). A write of another actor after it wins:
        // the correction is denied and the door presents that newer value. The order behind waits for the correction, which
        // completes this order (OrderId) only. Review r9 #4: written only while the order is still this session's head.
        auto Submit = [Weak, Index, Key, Shown, Result, O, Finish, OrderId, Serial] {
            ASCVehicle* S = Weak.Get();
            if (!S) return;
            TArray<FDoorGrant>* Queued = S->DoorQueue(Index, Serial);
            if (!Queued || Queued->IsEmpty() || (*Queued)[0].OrderId != OrderId) return; // its session ended (settled), or it was dropped
            SCGrants::For(S).WriteAt(Key, Shown, O.Epoch, [Weak, Index, Key, Shown, Result, O, Finish](const FSCGrantOutcome& C) {
                ASCVehicle* T = Weak.Get();
                if (!T) return;
                ++T->DoorCorrections;
                if (!C.bGranted && !C.bUnknown)
                {
                    ++T->DoorCorrectionsDenied;
                    T->SyncDoorFromRegistrar(Index, Key);
                }
                UE_LOG(LogTemp, Display, TEXT("DOOR_CORRECTION door=%d id=%016llx fence=%llu value=%lld granted=%d current=%llu"), Index,
                       (unsigned long long)Key.Id, (unsigned long long)O.Epoch, (long long)Shown, C.bGranted, (unsigned long long)C.CurrentEpoch);
                Finish(Result, O);
            });
        };
        if (DoorCorrectionTestHook) DoorCorrectionTestHook(MoveTemp(Submit));
        else Submit();
    });
    // The write's request (a shared one is decided later): a lift's consequence still unsent can be abandoned.
    if (TArray<FDoorGrant>* Q = DoorQueue(Index, Serial); Request && Q && !Q->IsEmpty() && (*Q)[0].OrderId == OrderId) (*Q)[0].Request = Request;
    *bReturned = true;
    return First.IsSet() ? First : *Inline;
}

void ASCVehicle::DropLiftDoorWrites(int32 LiftIndex)
{
    const FArbiterSession* State = Grants();
    if (!State) return;
    const uint64 Serial = State->Serial;
    TArray<int32> Queued;
    State->DoorGrants.GetKeys(Queued);
    for (const int32 Index : Queued)
    {
        FArbiterSession* S = Grants(Serial); // found again: the waiters of the door before may call out (I3)
        TArray<FDoorGrant>* Q = S ? S->DoorGrants.Find(Index) : nullptr;
        if (!Q) continue;
        TArray<FDoorGrant> Dropped; // taken out first, then abandoned and answered
        bool bHeadDropped = false;
        for (int32 I = Q->Num() - 1; I >= 0; --I)
        {
            FDoorGrant& G = (*Q)[I];
            if (G.Lift != LiftIndex) continue;
            bHeadDropped |= G.bInFlight;
            Dropped.Add(MoveTemp(G));
            Q->RemoveAt(I);
        }
        if (Q->IsEmpty()) S->DoorGrants.Remove(Index);
        for (const FDoorGrant& G : Dropped)
        {
            // Abandoned before it is sent; one admitted is decided as it is, and its callback (bound to this order's id) no
            // longer completes anything.
            if (G.bInFlight && G.Request) SCGrants::For(this).Abandon(G.Request);
            for (const TFunction<void(const FString&)>& W : G.Waiters) W(TEXT("Lift control ended"));
        }
        if (!Dropped.IsEmpty())
            UE_LOG(LogTemp, Display, TEXT("DOOR_GRANT door=%d dropped=%d in_flight=%d: lift %d's control ended"), Index, Dropped.Num(), bHeadDropped, LiftIndex);
        if (bHeadDropped && DoorQueue(Index, Serial)) IssueDoorGrant(Index);
    }
}

int32 ASCVehicle::PresentGrantedDoors(uint64 ShipId)
{
    int32 Changed = 0;
    for (int32 Index = 0; Index < Doors.Num(); ++Index)
    {
        // Not while this instance's own order for the door waits: its outcome presents the latest value itself.
        if (OrderedDoor(Index) != Index || IsDoorGrantPending(Index)) continue;
        // WP-F9 §4.1: a registered incarnation's doors are its handle's (SCGrants::DoorKey).
        const FSCGrantKey Key = RegisteredHandle() ? SCGrants::DoorKey(*this, Index) : FSCGrantKey{ESCGrantKind::Door, SCGrants::DoorId(*this, Index, ShipId)};
        FDoorSnapshot Snap;
        if (Key.Id && ReadDoorSnapshot(Index, Key, Snap) && Snap.bWritten) Changed += PresentDoorBits(Index, Snap.Bits);
    }
    return Changed;
}

bool ASCVehicle::ApplyGrantedDoorState(int32 Index, bool bOpen, bool bLocked, bool bAtRest)
{
    // Not while this instance's own order for the door waits: its outcome presents the latest value itself. A loading
    // platform presents as one door, its platform's.
    Index = OrderedDoor(Index);
    if (!Doors.IsValidIndex(Index) || !Doors[Index].Rig || IsDoorGrantPending(Index)) return false;
    return PresentDoorBits(Index, FDoorBits{bOpen, bLocked, bAtRest});
}

TArray<FSCShipDoorResult> ASCVehicle::SecureShip(FName Actor)
{
    TArray<FSCShipDoorResult> Results;
    const uint64 Serial = GrantsForNew(); // the whole secure is this session's
    for (int32 Id = 0; Id < ShipDoors.Num(); ++Id)
    {
        if (ShipDoors[Id].Group != ESCShipDoorGroup::Exterior || IsLiftDriven(Doors[Id].Rig.Get())) continue;
        FSCShipDoorResult& Result = Results.AddDefaulted_GetRef();
        Result.Door = Id;
        Result.Refusal = Grants(Serial) ? DoorOrderRefusal(Id, ESCShipDoorAction::Lock, Actor) : FString(TEXT("Grant session ended"));
        if (!Result.Refusal.IsEmpty()) continue;
        if (IsStrictDoor(Id))
        {
            // WP-F9 §5 (secure and lock sequencing): the door's state is the registrar snapshot's, never IsDoorOpen.
            FDoorSnapshot Snap;
            if (!ReadDoorSnapshot(Id, SCGrants::DoorKey(*this, Id), Snap))
            {
                Result.Refusal = TEXT("Grant service unavailable");
                continue;
            }
            if (!Snap.Bits.bOpen && Snap.Bits.bLocked) continue; // satisfied: nothing written
            if (!Snap.Bits.bOpen)
            {
                // Closed and unlocked: no close is needed; the lock goes directly, fenced on the observed epoch. Review r9 #18:
                // pending only when it was queued (an order refused at once, the admission gate's included, is told).
                Result.Refusal = RequestDoorGrant(Id, ESCShipDoorAction::Lock, Actor, {}, {}, false, Snap.Epoch);
                Result.bPending = Result.Refusal.IsEmpty() && IsDoorGrantPending(Id);
                continue;
            }
            // Open: the close is ordered (the doorway-occupied check is a local veto), and the lock follows its granted
            // outcome, fenced on the close's terminal epoch; a denied close drops the lock.
            if (IsAnyDoorwayOccupied(Id))
            {
                Result.Refusal = TEXT("Doorway occupied");
                continue;
            }
            const TWeakObjectPtr<ASCVehicle> Weak(this);
            Result.Refusal = RequestDoorGrant(Id, ESCShipDoorAction::Close, Actor, {}, {}, true, Snap.Epoch, [Weak, Id, Actor](uint64 Terminal) {
                if (ASCVehicle* Self = Weak.Get())
                {
                    // A copy: the hook may clear itself (review r3 #11).
                    if (const TFunction<void(const ASCVehicle&, int32, uint64)> Hook = BeforeTerminalLockTestHook) Hook(*Self, Id, Terminal);
                    Self->RequestDoorGrant(Id, ESCShipDoorAction::Lock, Actor, {}, {}, false, Terminal);
                }
            });
            Result.bPending = Result.Refusal.IsEmpty(); // review r9 #18: queued work only
            continue;
        }
        if ((!IsDoorStateKnown(Id) || IsDoorOpen(Id)) && IsAnyDoorwayOccupied(Id))
        {
            Result.Refusal = TEXT("Doorway occupied");
            continue;
        }
        // A close that waits for its grant is pending like one that plays; a denied one drops the pending lock. Review r9 #5:
        // the secure operation has an identity, and its close's waiter clears only that operation (never a later one's).
        const uint64 SecureId = ++NextSecureId;
        const int32 Ordered = OrderedDoor(Id); // a loading platform's secure is its platform's
        Result.Refusal = OrderShipDoor(Id, ESCShipDoorAction::Close, Actor, {}, [Weak = TWeakObjectPtr<ASCVehicle>(this), Ordered, SecureId](const FString& Why) {
            ASCVehicle* Self = Weak.Get();
            FArbiterSession* X = Self && !Why.IsEmpty() ? Self->Grants() : nullptr;
            if (X && X->Secure.FindRef(Ordered) == SecureId) X->Secure.Remove(Ordered);
        });
        if (!Result.Refusal.IsEmpty()) continue;
        const bool bWaits = IsDoorPlaying(Id) || IsDoorGrantPending(Id);
        if (FArbiterSession* X = Grants(Serial); !X) Result.Refusal = TEXT("Grant session ended"); // by a listener of the close: no lock is left
        else if (bWaits)
        {
            X->Secure.Add(Ordered, SecureId); // its session's (S2), settled when that ends
            Result.bPending = true;
        }
        else if (IsDoorStateKnown(Id) && !IsDoorOpen(Id)) RequestDoorGrant(Id, ESCShipDoorAction::Lock, Actor, {}, {}, false);
    }
    return Results;
}

void ASCVehicle::FinishSecureOrders()
{
    const FArbiterSession* State = Grants();
    if (!State || State->Secure.IsEmpty()) return;
    const uint64 Serial = State->Serial;
    TArray<int32> Pending;
    State->Secure.GetKeys(Pending);
    for (const int32 Index : Pending)
    {
        if (IsDoorPlaying(Index) || IsDoorGrantPending(Index)) continue;
        FArbiterSession* X = Grants(Serial); // found after the calls above, and again for each door (I3)
        if (!X || !X->Secure.Remove(Index)) continue;
        // The lock after the close is the same door's fenced write (WP-N5b).
        if (IsDoorStateKnown(Index) && !IsDoorOpen(Index)) RequestDoorGrant(Index, ESCShipDoorAction::Lock, ShipLinkPlayer(), {}, {}, false);
    }
}

const FName ASCVehicle::DoorwayBlockerTag(TEXT("SCDoorwayBlocker"));

namespace
{
TArray<TPair<FName, ASCVehicle::FDoorUseQuery>>& DoorUseQueries()
{
    static TArray<TPair<FName, ASCVehicle::FDoorUseQuery>> Queries;
    return Queries;
}
} // namespace
void ASCVehicle::AddDoorUseQuery(FName Name, FDoorUseQuery Query)
{
    RemoveDoorUseQuery(Name);
    DoorUseQueries().Emplace(Name, MoveTemp(Query));
}
void ASCVehicle::RemoveDoorUseQuery(FName Name) { DoorUseQueries().RemoveAll([&](const auto& Q) { return Q.Key == Name; }); }
FString ASCVehicle::DoorInUse(int32 Index) const
{
    for (const int32 Door : DoorsTogether(Index))
    {
        for (const auto& [Name, Query] : DoorUseQueries())
            if (FString Why = Query(*this, Door); !Why.IsEmpty()) return Why;
        // A lift looks at the hull's doors in its way before it leaves, and passes them then.
        const USCRigComponent* Rig = Doors.IsValidIndex(Door) ? Doors[Door].Rig.Get() : nullptr;
        for (const TSharedPtr<FSCLift>& Lift : Lifts)
            if (Rig && Lift && Lift->State == ESCLiftState::Moving && Lift->GatewayDoors.ContainsByPredicate([&](const FSCLiftDoor& D) { return D.Rig.Get() == Rig; }))
                return TEXT("The lift is moving");
    }
    return FString();
}

uint64 ASCVehicle::ArbiterGeneration() const { return SCGrants::For(this).SessionGeneration(); }

void ASCVehicle::StampGrantRegistration(uint64 Handle, uint64 Generation, TMap<FString, uint32> SeatLocal)
{
    GrantHandle = Handle;
    GrantShipGeneration = Generation;
    GrantSeatLocal = MoveTemp(SeatLocal);
    // The world's arbiter's session (never the vehicle's own arbiter choice, which reads this registration).
    GrantStampGeneration = SCGrants::For(static_cast<const UObject*>(this)).SessionGeneration();
}

void ASCVehicle::ClearGrantRegistration()
{
    GrantHandle = GrantShipGeneration = GrantStampGeneration = 0;
    GrantSeatLocal.Reset();
}

uint64 ASCVehicle::RegisteredHandle() const
{
    // Review r10 #5 (I2, I5): the registration of the arbiter session that stamped it, and of no later one.
    return GrantHandle && GrantStampGeneration == SCGrants::For(static_cast<const UObject*>(this)).SessionGeneration() ? GrantHandle : 0;
}

uint64 ASCVehicle::RegisteredGeneration() const { return RegisteredHandle() ? GrantShipGeneration : 0; }

const uint32* ASCVehicle::RegisteredSeatLocal(const FString& PoseIdLower) const { return RegisteredHandle() ? GrantSeatLocal.Find(PoseIdLower) : nullptr; }

const ASCVehicle::FArbiterSession* ASCVehicle::Grants(uint64 Serial) const
{
    const uint64 Generation = ArbiterGeneration(); // the provider is outside code: asked before the state is looked at (I3)
    return ArbiterState && ArbiterState->Generation == Generation && (!Serial || ArbiterState->Serial == Serial) ? ArbiterState.Get() : nullptr;
}

ASCVehicle::FArbiterSession* ASCVehicle::Grants(uint64 Serial) { return const_cast<FArbiterSession*>(const_cast<const ASCVehicle*>(this)->Grants(Serial)); }

uint64 ASCVehicle::GrantsForNew()
{
    const uint64 Generation = ArbiterGeneration();
    if (ArbiterState && ArbiterState->Generation != Generation)
    {
        TArray<TFunction<void()>> Answers;
        SwapArbiterSession(Generation, Answers, false);
        DeliverSettled(Answers); // outside code: it may end this state too, or the actor's
    }
    if (!ArbiterState)
    {
        ArbiterState = MakeUnique<FArbiterSession>();
        ArbiterState->Generation = Generation;
        ArbiterState->Serial = ++NextArbiterSerial;
    }
    return ArbiterState->Serial;
}

TArray<ASCVehicle::FDoorGrant>* ASCVehicle::DoorQueue(int32 Index, uint64 Serial)
{
    FArbiterSession* S = Grants(Serial);
    return S ? S->DoorGrants.Find(Index) : nullptr;
}

ASCVehicle::FLiftGrant* ASCVehicle::LiftGrantIn(int32 LiftIndex, uint64 Serial)
{
    FArbiterSession* S = Grants(Serial);
    return S ? S->LiftGrants.Find(LiftIndex) : nullptr;
}

bool ASCVehicle::IsDoorGrantPending(int32 Index) const
{
    const FArbiterSession* S = Grants();
    return S && S->DoorGrants.Contains(OrderedDoor(Index));
}

bool ASCVehicle::IsSecurePending(int32 Door) const
{
    const FArbiterSession* S = Grants();
    return S && S->Secure.Contains(OrderedDoor(Door));
}

bool ASCVehicle::HasCargoRelock(int32 Door) const
{
    const FArbiterSession* S = Grants();
    return S && S->Relocks.Contains(OrderedDoor(Door));
}

void ASCVehicle::SetSecurePendingForTests(int32 Door, bool bOn)
{
    Door = OrderedDoor(Door);
    const uint64 Serial = GrantsForNew();
    FArbiterSession* S = Grants(Serial);
    if (S && bOn) S->Secure.Add(Door, ++NextSecureId);
    else if (S) S->Secure.Remove(Door);
}

void ASCVehicle::SetCargoRelockForTests(int32 Door, bool bOn)
{
    Door = OrderedDoor(Door);
    const uint64 Serial = GrantsForNew();
    // As if the cargo's own open had been accepted at the epoch the registrar shows now.
    FDoorSnapshot Snap;
    if (bOn && SCGrants::For(*this, ESCGrantKind::Door).IsShared()) ReadDoorSnapshot(Door, SCGrants::DoorKey(*this, Door), Snap);
    FArbiterSession* S = Grants(Serial);
    if (S && bOn) S->Relocks.Add(Door, {++NextRelockId, Snap.Epoch});
    else if (S) S->Relocks.Remove(Door);
}

const ASCVehicle::FLiftGrant* ASCVehicle::LiftGrantOf(int32 LiftIndex) const
{
    const FArbiterSession* S = Grants();
    return S ? S->LiftGrants.Find(LiftIndex) : nullptr;
}

int32 ASCVehicle::SwapArbiterSession(uint64 Generation, TArray<TFunction<void()>>& Out, bool bEnd)
{
    TUniquePtr<FArbiterSession> Old = MoveTemp(ArbiterState);
    ArbiterState = MakeUnique<FArbiterSession>();
    ArbiterState->Generation = Generation;
    ArbiterState->Serial = ++NextArbiterSerial;
    if (!Old) return 0;
    const FString Why = bEnd ? TEXT("Vehicle removed") : TEXT("Grant session ended");
    int32 Settled = 0;
    // Door orders: an order made in a session (stamped), and every order when the actor goes, is settled with its waiters; a
    // local order (stamp 0, the immediate arbiter's) is carried into the new state, and a door whose head it becomes is issued
    // at the owner's delivery point (#10: never stranded behind a settled head). A write still in flight is answered by its
    // arbiter later; its completion finds no order of its id in this state and does nothing.
    for (TPair<int32, TArray<FDoorGrant>>& Door : Old->DoorGrants)
    {
        TArray<FDoorGrant> Carried;
        for (FDoorGrant& G : Door.Value)
        {
            if (!bEnd && !G.Session)
            {
                G.bInFlight = false;
                Carried.Add(MoveTemp(G));
                continue;
            }
            for (const TFunction<void(const FString&)>& W : G.Waiters) Out.Add([W, Why] { W(Why); });
            ++Settled;
        }
        if (Carried.IsEmpty()) continue;
        ArbiterState->DoorGrants.Add(Door.Key, MoveTemp(Carried));
        Out.Add([Weak = TWeakObjectPtr<ASCVehicle>(this), Index = Door.Key, Serial = ArbiterState->Serial] {
            if (ASCVehicle* Self = Weak.Get(); Self && Self->DoorQueue(Index, Serial)) Self->IssueDoorGrant(Index);
        });
    }
    // A pending secure lock, a cargo relock, a sensor's open, lift claims and follows: the session's, settled with it (a
    // local arbiter's secure lock and relock are carried while the actor stays: they belong to no session).
    if (!bEnd && !Old->Generation)
    {
        ArbiterState->Secure = MoveTemp(Old->Secure);
        ArbiterState->Relocks = MoveTemp(Old->Relocks);
    }
    // The stops a shared lift still has to serve were ordered in that session too (as a loading platform's remaining steps).
    TArray<int32> Shared;
    if (!bEnd && Old->Generation)
        for (int32 L = 0; L < Lifts.Num(); ++L)
            if (!Lifts[L]->Queue.IsEmpty() && (Old->LiftGrants.Contains(L) || Old->LiftFollows.Contains(L))) Shared.Add(L);
    if (!Shared.IsEmpty())
        Out.Add([Weak = TWeakObjectPtr<ASCVehicle>(this), Shared = MoveTemp(Shared), Serial = ArbiterState->Serial] {
            for (const int32 L : Shared)
                if (ASCVehicle* Self = Weak.Get()) Self->CancelSettledLiftStops(L, Serial);
        });
    Settled += Old->Secure.Num() + Old->Relocks.Num() + Old->SensorOpened.Num() + Old->LiftGrants.Num() + Old->LiftFollows.Num();
    if (Settled)
    {
        UE_LOG(LogTemp, Display, TEXT("ARBITER_SESSION_SETTLED vehicle=%s generation=%llu->%llu items=%d answers=%d end=%d"), *GetName(),
               (unsigned long long)Old->Generation, (unsigned long long)Generation, Settled, Out.Num(), bEnd);
        UpdateTickEnabled();
    }
    return Settled;
}

void ASCVehicle::DeliverSettled(TArray<TFunction<void()>>& Answers)
{
    for (TFunction<void()>& A : Answers) SCGrants::PostAnswer(this, MoveTemp(A));
    Answers.Reset();
}

int32 ASCVehicle::SettleArbiterSession(TArray<TFunction<void()>>& OutAnswers)
{
    // Review r8, r9 (I2, S2): the per-session state swapped at the adoption, nothing outside run here (the answers and the
    // issue of an exposed local order go to OutAnswers, the owner's delivery point).
    const uint64 Generation = ArbiterGeneration();
    if (!ArbiterState || ArbiterState->Generation == Generation) return 0;
    return SwapArbiterSession(Generation, OutAnswers, false);
}

void ASCVehicle::RestoreCargoDoorLocks()
{
    const FArbiterSession* State = Grants();
    if (!State || State->Relocks.IsEmpty()) return;
    const uint64 Serial = State->Serial;
    TArray<int32> Armed;
    State->Relocks.GetKeys(Armed);
    for (const int32 Id : Armed)
    {
        // WP-N5b: the cargo close and relock are the door's fenced writes; one waiting for its grant is not asked again. A
        // relock is this session's (S2: a previous session's went with it; review r6 #12, r7 #13).
        if (!DoorInUse(Id).IsEmpty() || IsDoorGrantPending(Id)) continue;
        // Review r10 #4 (I3): found again by its serial after each call-out (the use queries above, the snapshot read
        // below), and the relock checked by its identity before it is consumed or bound again.
        const FArbiterSession* Now = Grants(Serial);
        const FArbiterSession::FRelock* Found = Now ? Now->Relocks.Find(Id) : nullptr;
        if (!Found) continue;
        const FArbiterSession::FRelock Bound = *Found;
        auto Consume = [this, Id, Serial, Bound] {
            if (FArbiterSession* S = Grants(Serial); S && S->Relocks.Contains(Id) && S->Relocks[Id].Id == Bound.Id) S->Relocks.Remove(Id);
        };
        const TWeakObjectPtr<ASCVehicle> Weak(this);
        auto Relocked = [Weak, Id, Serial, Bound](const FString& Why) {
            if (ASCVehicle* Self = Weak.Get(); Self && Why.IsEmpty())
                if (FArbiterSession* S = Self->Grants(Serial); S && S->Relocks.Contains(Id) && S->Relocks[Id].Id == Bound.Id) S->Relocks.Remove(Id);
        };
        FDoorSnapshot Snap;
        TOptional<uint64> Fence;
        if (SCGrants::For(*this, ESCGrantKind::Door).IsShared())
        {
            if (!ReadDoorSnapshot(Id, SCGrants::DoorKey(*this, Id), Snap)) continue;
            Fence = Snap.Epoch;
            if (const FArbiterSession* After = Grants(Serial); !After || !After->Relocks.Contains(Id) || After->Relocks[Id].Id != Bound.Id) continue;
            // Review r4 #9: a write since the relock's own (another actor reopening or closing the door) supersedes it: the
            // relock is consumed and the door stays as that write left it (WP-F9 §5, §9: the competing reopen wins). Outside a
            // bundle world only a reopening does: a door somebody closed is still locked again.
            if (Snap.Epoch != Bound.Epoch && (IsStrictDoor(Id) || Snap.Bits.bOpen))
            {
                UE_LOG(LogTemp, Display, TEXT("DOOR_RELOCK door=%d id=%016llx consumed: epoch %llu superseded its %llu (open=%d locked=%d)"), Id,
                       (unsigned long long)SCGrants::DoorKey(*this, Id).Id, (unsigned long long)Snap.Epoch, (unsigned long long)Bound.Epoch, Snap.Bits.bOpen,
                       Snap.Bits.bLocked);
                Consume();
                continue;
            }
        }
        if (IsStrictDoor(Id))
        {
            // WP-F9 §5 (cargo close and relock): as the secure order, from the registrar snapshot; in use and occupied stay
            // local vetoes, retried on a later frame.
            if (!Snap.Bits.bOpen && Snap.Bits.bLocked) Consume();
            else if (!Snap.Bits.bOpen) RequestDoorGrant(Id, ESCShipDoorAction::Lock, ShipLinkPlayer(), {}, Relocked, false, Snap.Epoch);
            else if (!IsAnyDoorwayOccupied(Id))
                // Its lock follows the relock's own close only (review r4 #9): a close satisfied by another actor's write is
                // that write, which consumes the relock at the next tick (the epoch moved).
                RequestDoorGrant(Id, ESCShipDoorAction::Close, ShipLinkPlayer(), {}, {}, false, Snap.Epoch, [Weak, Id, Serial, Bound, Relocked](uint64 Terminal) {
                    if (ASCVehicle* Self = Weak.Get())
                    {
                        // The relock's own close: its lock follows at the close's terminal epoch, and so does the binding.
                        FArbiterSession* S = Self->Grants(Serial);
                        if (!S || !S->Relocks.Contains(Id) || S->Relocks[Id].Id != Bound.Id) return;
                        S->Relocks[Id].Epoch = Terminal;
                        if (const TFunction<void(const ASCVehicle&, int32, uint64)> Hook = BeforeTerminalLockTestHook) Hook(*Self, Id, Terminal);
                        Self->RequestDoorGrant(Id, ESCShipDoorAction::Lock, Self->ShipLinkPlayer(), {}, Relocked, false, Terminal);
                    }
                }, /*bOnlyAfterOwnWrite=*/true);
            continue;
        }
        if (!IsDoorStateKnown(Id) || IsDoorOpen(Id))
        {
            if (!IsAnyDoorwayOccupied(Id)) FencedDoorPlay(Id, false, NAME_None, false, 0.f, {}, Fence);
            continue;
        }
        if (IsDoorPlaying(Id)) continue;
        RequestDoorGrant(Id, ESCShipDoorAction::Lock, ShipLinkPlayer(), {}, Relocked, false);
    }
}

bool ASCVehicle::AimDoorPanelLock(const USceneComponent* Panel, const FVector& Eye, const FVector& Direction, double Reach, bool bLocked) const
{
    for (const FSCFloorPanel& Face : DoorPanelLocks)
    {
        if (Face.Anchor.Get() != Panel || !Face.Component.IsValid()) continue;
        const FTransform Frame = Face.Frame();
        const FVector LocalEye = Frame.InverseTransformPosition(Eye);
        const FVector Dir = Frame.InverseTransformVectorNoScale(Direction.GetSafeNormal());
        double Distance = 0;
        FVector2f UV;
        if (!Face.Geometry.Raycast(LocalEye, Dir, Reach, Distance, UV)) continue;
        const int32 Option = Face.Layout.OptionAt(FVector2D(UV.X, UV.Y) - Face.UVBase);
        if (Face.Layout.Options.IsValidIndex(Option))
        {
            const FName Correct = bLocked ? TEXT("UnlockDoor") : TEXT("LockDoor");
            const FName Hit = Face.Layout.Options[Option].Interaction;
            if (Hit == Correct) return true;
            // The package has clickable rectangles for the default render. In the locked image the other
            // state-machine action occupies the same lock control when the panel authors UnlockDoor.
            if (bLocked && Hit == FName(TEXT("LockDoor")) && Face.StateTypes.ContainsByPredicate([](const FSCUiStateType& Type) {
                return Type.Name == TEXT("DoorLockState") && Type.Next(TEXT("UnlockDoor"), TEXT("DoorLocked")) != nullptr;
            })) return true;
        }
    }
    return false;
}
