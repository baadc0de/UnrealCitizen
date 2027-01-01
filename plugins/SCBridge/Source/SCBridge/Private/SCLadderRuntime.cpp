// Authored ladder actions, sampled in the ladder's moving frame.
#include "SCLadderRuntime.h"
#include "SCFirstPersonCharacter.h"
#include "SCPlayerBody.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Algo/BinarySearch.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCLadder, Log, All);

namespace
{
const FName MountBottom(TEXT("mount_bottom")), MountTop(TEXT("mount_top")), Climb(TEXT("climb"));
const FName DismountBottom(TEXT("dismount_bottom"));
const FName JumpLaunch(TEXT("jump_launch")), JumpFall(TEXT("jump_fall"));
const FName SlideLoop(TEXT("slide_loop")), SlideDismount(TEXT("slide_dismount"));
const FName SlideEnter[2] = {TEXT("slide_enter_left"), TEXT("slide_enter_right")};
const FName SlideStop[2] = {TEXT("slide_stop_left"), TEXT("slide_stop_right")};
const FName LookAround[2] = {TEXT("look_left"), TEXT("look_right")};
const FName MountJump[2] = {TEXT("mount_jump_left"), TEXT("mount_jump_right")};
const FName MountFall[2] = {TEXT("mount_fall_left"), TEXT("mount_fall_right")};
// A middle deck's sides, named from the climber, in the order in which the client tries them.
const FName MiddleSides[] = {TEXT("Left"), TEXT("Right"), TEXT("Front")};
const FVector MiddleOutward[] = {FVector(0, 1, 0), FVector(0, -1, 0), FVector(1, 0, 0)}; // in the ladder's frame
const FName MountMiddle[][2] = {
    {TEXT("mount_left_left"), TEXT("mount_left_right")},
    {TEXT("mount_right_left"), TEXT("mount_right_right")},
    {TEXT("mount_front_left"), TEXT("mount_front_right")}
};
const FName DismountMiddle[][2] = {
    {TEXT("dismount_mid_left_left"), TEXT("dismount_mid_left_right")},
    {TEXT("dismount_mid_right_left"), TEXT("dismount_mid_right_right")}
};
// cm: a record counts a middle deck's height in the client's rungs (pl_ladder.distanceBetweenRungs,
// StarCitizen.exe 4.10.201.48085 sub_145be1fc0), whatever spacing the mesh has.
constexpr float RecordRung = 25.f;
// Middle decks are for a climber on the ladder's +X side.
constexpr float MiddleFacing = -1.f;

const FName DismountTop[3][2] = {
    {TEXT("dismount_back_left"), TEXT("dismount_back_right")},
    {TEXT("dismount_left_left"), TEXT("dismount_left_right")},
    {TEXT("dismount_right_left"), TEXT("dismount_right_right")}
};

bool Faces(const FVector& A, const FVector& B, float Degrees)
{
    return Degrees <= 0.f || FVector::DotProduct(A, B) >= FMath::Cos(FMath::DegreesToRadians(Degrees));
}

bool AtMiddleDeck(FName State)
{
    for (const auto& Feet : MountMiddle) if (State == Feet[0] || State == Feet[1]) return true;
    for (const auto& Feet : DismountMiddle) if (State == Feet[0] || State == Feet[1]) return true;
    return false;
}

bool CanSlide(const FSCLadderDefinition& Data)
{
    return Data.bSlideable && Data.SlideMaxSpeed > 0.f &&
        Data.Actions.Contains(SlideLoop) && Data.Actions.Contains(SlideDismount) &&
        Data.Actions.Contains(SlideEnter[0]) && Data.Actions.Contains(SlideEnter[1]) &&
        Data.Actions.Contains(SlideStop[0]) && Data.Actions.Contains(SlideStop[1]);
}

bool CanJump(const FSCLadderDefinition& Data)
{
    return Data.JumpYawCutoff > 0 && Data.JumpPitchCutoff > 0 && Data.JumpForward.Y > 0;
}

/** The contact (half a climb cycle apart) at the rung nearest to a height, or at the rung below that one, or above. */
float ContactAt(float Height, const FSCLadderDefinition& Ladder, float Cycle, bool bAbove = false)
{
    const float Rung = Cycle / Ladder.TravelInRungs, Step = Cycle * .5f;
    return bAbove ? FMath::CeilToFloat((Height - Rung * .5f) / Step) * Step : FMath::FloorToFloat((Height + Rung * .5f) / Step) * Step;
}

bool RightFoot(float Height, float Cycle)
{
    return FMath::RoundToInt(Height / (Cycle * .5f)) % 2 == 0;
}

float FootHeight(float Height, float Cycle, const FSCLadderDefinition& Ladder)
{
    return FMath::Clamp(FMath::GridSnap(Height, Cycle * .5f), Ladder.StopBottom * 100.f, Ladder.Height * 100.f);
}

float MiddleHeight(int32 Rung, float TopOffset)
{
    return Rung * RecordRung - TopOffset;
}

FPlane DeckPlane(const FSCLadderAnchor& Ladder, const FVector& Centre, double HalfHeight)
{
    return FPlane(Centre - FVector::UpVector * HalfHeight, Ladder.Anchor->GetUpVector());
}

bool AtClimbingLine(const FTransform& Anchor, const FVector& At, const FVector& Contact, double Radius)
{
    const FVector Offset = Anchor.InverseTransformVectorNoScale(At - Contact);
    return Offset.SizeSquared2D() <= FMath::Square(Radius);
}

void IgnoreLadderGeometry(FCollisionQueryParams& Params, const FSCLadderAnchor& Ladder)
{
    if (USceneComponent* Geometry = Ladder.Geometry.Get())
    {
        TArray<USceneComponent*> Parts;
        Geometry->GetChildrenComponents(true, Parts);
        Parts.Add(Geometry);
        for (USceneComponent* Part : Parts)
            if (auto* Primitive = Cast<UPrimitiveComponent>(Part)) Params.AddIgnoredComponent(Primitive);
    }
}

FTransform LadderBodyOffset(const ASCFirstPersonCharacter& Character)
{
    FTransform Offset = Character.Body->BodyFrame().GetRelativeTransform(Character.GetActorTransform());
    Offset.SetScale3D(FVector::OneVector);
    return Offset;
}

FTransform ClimbingFrame(const FSCLadderAnchor& Ladder, float Height, float Sign, const FTransform& BodyOffset, float TopOffset)
{
    const FTransform Frame = Ladder.Anchor->GetComponentTransform();
    const FVector Forward = Frame.GetUnitAxis(EAxis::X) * Sign;
    const FQuat Rotation = FRotationMatrix::MakeFromXZ(Forward, Frame.GetUnitAxis(EAxis::Z)).ToQuat();
    const FVector Root = Frame.TransformPosition(FVector(-Sign * Ladder.Data.HorizontalOffset * 100.f, 0,
        Height + TopOffset));
    return FTransform(Rotation, Root - Rotation.RotateVector(BodyOffset.GetLocation()));
}

FTransform ActionMotion(const ASCFirstPersonCharacter& Character, const FSCPlayerClip& Clip, float Seconds,
    const FTransform& BodyOffset)
{
    return BodyOffset.Inverse() * Character.Body->GetAnimator().ActionRootDelta(Clip, Seconds) * BodyOffset;
}

/** The body Clock seconds into an action that starts at From and ends at To. PositionAdjust takes up what the clip's own travel leaves. */
FTransform AlignedAction(const ASCFirstPersonCharacter& Character, const FSCPlayerClip& Clip, const FSCLadderAction& Motion,
    const FTransform& From, const FTransform& To, const FTransform& BodyOffset, float Clock)
{
    const FTransform Align = ActionMotion(Character, Clip, Clip.Duration, BodyOffset).Inverse() * To;
    const float Adjust = Motion.PositionAdjust > 0.f ? FMath::Min(Clock / Motion.PositionAdjust, 1.f) : 1.f;
    FTransform Warped;
    Warped.Blend(From, Align, Adjust);
    return ActionMotion(Character, Clip, FMath::Min(Clock * Motion.Speed, Clip.Duration), BodyOffset) * Warped;
}
}

bool FSCLadderRuntime::OwnsMovement() const { return Phase != EPhase::Walk; }

FSCLadderRuntime::FApproach FSCLadderRuntime::FindApproach(const ASCFirstPersonCharacter& Character, bool bAutomatic,
    FMount* Plan, FString* Refusal) const
{
    if (!Character.Vehicle || !Character.Body->HasBody() || Character.bNoclip || Character.bIsCrouched ||
        Character.bMenuOpen || Character.bTeleportMenuOpen || RemountDelay > 0.f) return {};
    const auto* Movement = Character.GetCharacterMovement();
    const bool bGround = Movement->IsMovingOnGround();
    if (!bGround && !Movement->IsFalling()) return {};
    const FVector Feet = Character.GetActorLocation() -
        FVector::UpVector * Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FRotator Heading(0, Character.GetViewRotation().Yaw, 0);
    const FVector Forward = Heading.Vector();
    const FVector Input = (Forward * Character.Move.X + FRotationMatrix(Heading).GetUnitAxis(EAxis::Y) * Character.Move.Y).GetSafeNormal();
    if (bAutomatic && Input.IsNearlyZero()) return {};
    FApproaches Candidates;
    ASCVehicle* Hangar = Character.GetHangar();
    for (ASCVehicle* Vehicle : {Character.Vehicle.Get(), Hangar == Character.Vehicle ? nullptr : Hangar})
    {
        if (!IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed()) continue;
        for (int32 I = 0; I < Vehicle->LadderAnchors.Num(); ++I)
        {
            const FSCLadderAnchor& Ladder = Vehicle->LadderAnchors[I];
            const USceneComponent* Anchor = Ladder.Anchor.Get();
            const auto& Data = Ladder.Data;
            if (!Anchor || !Anchor->IsRegistered() || (bAutomatic && !Data.bAutoMount)) continue;
            const FTransform Frame = Anchor->GetComponentTransform();
            const FVector Local = Frame.InverseTransformPosition(Feet);
            auto Consider = [&](EEntry Entry, float Sign, FVector Target, double Radius, float FacingAngle, float ApproachAngle, float At)
            {
                const FVector Towards = Frame.TransformPosition(Target) - Feet;
                const double Distance = Towards.SizeSquared();
                if (Distance > FMath::Square(Radius)) return;
                const FVector Direction = (Frame.TransformPosition(FVector(0, 0, Target.Z)) - Feet).GetSafeNormal2D();
                if (!Direction.IsNearlyZero() && (!Faces(Forward, Direction, FacingAngle) ||
                    (bAutomatic && !Faces(Input, Direction, ApproachAngle)))) return;
                Candidates.Add({I, Vehicle, Entry, Sign, At, INDEX_NONE, Distance});
            };
            const double Top = Data.Height * 100.0;
            if (bGround)
            {
                for (const bool bTop : {false, true})
                {
                    const auto& Params = bTop ? Data.Top : Data.Bottom;
                    const double Radius = Character.IsRunning() ? Params.WalkRunRadius.Y : Params.WalkRunRadius.X;
                    Consider(bTop ? EEntry::Top : EEntry::Bottom, Local.X <= 0 ? 1.f : -1.f,
                        FVector(Params.RadiusOffset * 100.f, 0, bTop ? Top : 0), Radius * 100,
                        Params.FacingAngle, Params.ApproachAngle, 0);
                }
                AddMiddleApproaches(Candidates, {I, Vehicle, EEntry::Middle, MiddleFacing}, Ladder,
                    Local, Frame.InverseTransformVectorNoScale(Forward),
                    bAutomatic ? Frame.InverseTransformVectorNoScale(Input) : FVector::ZeroVector);
            }
            else if (Local.Z > Data.StopBottom * 100.0 && Local.Z < Top &&
                FMath::Abs(Local.Y) <= Character.GetCapsuleComponent()->GetScaledCapsuleRadius() && Data.MiddleForward > 0)
            {
                const bool bRising = FVector::DotProduct(Movement->Velocity, Frame.GetUnitAxis(EAxis::Z)) > 0;
                const float Sign = Local.X <= 0 ? 1.f : -1.f;
                Consider(bRising ? EEntry::Jump : EEntry::Fall, Sign,
                    FVector(-Sign * Data.HorizontalOffset * 100, 0, Local.Z), Data.MiddleForward * 100,
                    Data.Bottom.FacingAngle, Data.Bottom.ApproachAngle, float(Local.Z));
            }
        }
    }
    if (Candidates.IsEmpty()) return {};
    // Ends take precedence over middle decks (StarCitizen.exe 4.10.201.48085 sub_145bef4d0).
    Candidates.StableSort([](const FApproach& A, const FApproach& B)
    {
        const bool bMiddleA = A.Entry == EEntry::Middle, bMiddleB = B.Entry == EEntry::Middle;
        if (bMiddleA != bMiddleB) return bMiddleB;
        if (A.Distance != B.Distance) return A.Distance < B.Distance;
        return A.HeightError < B.HeightError;
    });
    const FTransform BodyOffset = LadderBodyOffset(Character);
    const TCHAR* NearestReason = nullptr;
    double ReasonDistance = TNumericLimits<double>::Max();
    for (const FApproach& Approach : Candidates)
    {
        if (!bAutomatic && Approach.Entry == EEntry::Middle && Character.AimsAtInteraction()) break;
        const FSCLadderAnchor& Ladder = Approach.Vehicle->LadderAnchors[Approach.Index];
        const TCHAR* Reason = nullptr;
        if (const auto Mount = CheckMount(Character, Ladder, Approach, BodyOffset, Reason))
        {
            if (Plan) *Plan = *Mount;
            return Approach;
        }
        if (Refusal && Approach.Distance < ReasonDistance)
        {
            NearestReason = Reason;
            ReasonDistance = Approach.Distance;
        }
    }
    if (Refusal && NearestReason) *Refusal = NearestReason;
    return {};
}

void FSCLadderRuntime::AddMiddleApproaches(FApproaches& Candidates, FApproach Approach, const FSCLadderAnchor& Ladder,
    const FVector& Feet, const FVector& Forward, const FVector& Input) const
{
    // StarCitizen.exe 4.10.201.48085 sub_145be1fc0: feet within a rung of the entry point and within its radius, the player
    // within the approach angle of the entry's outward direction, and the point within the facing angle of his view.
    const auto& Entries = Ladder.Data.MidEntries;
    const FVector Look = Forward.GetSafeNormal2D(), Walk = Input.GetSafeNormal2D();
    Approach.Distance = Feet.SizeSquared2D();
    for (int32 Side = 0; Side < UE_ARRAY_COUNT(MiddleSides); ++Side)
        for (int32 I = 0; I < Entries.Num(); ++I)
        {
            const FSCLadderMidEntry& Entry = Entries[I];
            const double HeightError = FMath::Abs(Feet.Z - Entry.Rung * RecordRung);
            if (Entry.Direction != MiddleSides[Side] || HeightError > RecordRung) continue;
            const FVector Away = Feet + MiddleOutward[Side] * (Entry.RadiusOffset * 100.f);
            const FVector From = Away.GetSafeNormal2D();
            if (From.IsZero() || Away.Size2D() > Entry.Radius * 100.f || !Faces(From, MiddleOutward[Side], Entry.ApproachAngle) ||
                !Faces(Look, -From, Entry.FacingAngle) || (!Walk.IsZero() && !Faces(Walk, -From, Entry.FacingAngle))) continue;
            Approach.MidEntry = I;
            Approach.HeightError = HeightError;
            Candidates.Add(Approach);
        }
}

bool FSCLadderRuntime::HaveClips(ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data)
{
    if (Kit.Get() != Character.Body->GetKit())
    {
        Request.Cancel();
        Clips.Reset();
        bLoading = bClipLoadFailed = false;
        Kit = Character.Body->GetKit();
    }
    if (bClipLoadFailed) return false;
    if (bLoading)
    {
        auto Result = Request.Take();
        if (!Result.IsSet()) return false;
        bLoading = false;
        bClipLoadFailed = !Result->Error.IsEmpty();
        if (bClipLoadFailed)
        {
            UE_LOGF(LogSCLadder, Warning, "LADDER_CLIPS %ls", *Result->Error);
            return false;
        }
        for (auto& [Name, Clip] : Result->Clips) Clips.Add(Name, MoveTemp(Clip));
    }
    TArray<FString> Missing;
    for (const auto& [State, Motion] : Data.Actions)
        if (!Clips.Contains(Motion.Clip)) Missing.AddUnique(Motion.Clip.ToString());
    if (Missing.IsEmpty()) return true;
    bLoading = Request.Start(*Character.Body, USCViewerSubsystem::Get(&Character), MoveTemp(Missing), TEXT("SCLadderClipsPackage="));
    bClipLoadFailed = !bLoading;
    return false;
}

bool FSCLadderRuntime::FindTopContact(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
    const FTransform& BodyOffset, FMount& Mount, const TCHAR*& Reason) const
{
    const FSCPlayerClip* Clip = LoadedClip(Character, Ladder.Data, MountTop);
    const float Top = Ladder.Data.Height * 100.f;
    const FTransform Motion = Clip ? ActionMotion(Character, *Clip, Clip->Duration, BodyOffset) : FTransform::Identity;
    // Before the clip arrives the prompt can still check the mouth. The mount uses the full
    // authored reach when it commits to the transition.
    Mount.Height = Clip ? Top + float(Motion.GetLocation().Z) :
        FMath::Max(0.f, Top - float(Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
    if (Mount.Height < 0.f || Mount.Height > Top) return false;

    Reason = TEXT("The ladder shaft is blocked");
    double Best = TNumericLimits<double>::Max();
    for (const float Side : {1.f, -1.f})
    {
        const FTransform Contact = ClimbingFrame(Ladder, Mount.Height, Side, BodyOffset, Mount.TopOffset);
        const FTransform Entry = Motion.Inverse() * Contact;
        const double Distance = FVector::DistSquared2D(Entry.GetLocation(), Character.GetActorLocation());
        if (Distance >= Best || TopPathBlocked(Character, Ladder, Mount.Height, Side, BodyOffset, Mount.TopOffset)) continue;
        if (TopApproachBlocked(Character, Ladder, Contact.GetLocation()))
        {
            Reason = TEXT("No clear path across the deck");
            continue;
        }
        Best = Distance;
        Mount.FacingSign = Side;
    }
    return Best < TNumericLimits<double>::Max();
}

bool FSCLadderRuntime::TopApproachBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
    const FVector& Contact) const
{
    const FVector From = Character.GetActorLocation();
    if (!Ladder.Data.bIgnoreStaticCollision) return PathBlocked(Character, Ladder, From, Contact, true);

    const auto* Capsule = Character.GetCapsuleComponent();
    const FPlane Deck = DeckPlane(Ladder, From, Capsule->GetScaledCapsuleHalfHeight());
    if (Deck.Z <= UE_KINDA_SMALL_NUMBER) return true;
    // The opening is above the contact along the shaft, even when the ship rolls.
    const FVector Mouth = Contact + Deck.GetNormal() * (Deck.PlaneDot(From) - Deck.PlaneDot(Contact));
    // Keep walking clearance on the deck. Near the mouth, allow the capsule the cage admits.
    const FVector Across = Mouth - From;
    const double Distance = Across.Size();
    const double Width = 2. * Capsule->GetScaledCapsuleRadius();
    if (Distance <= Width) return PathBlocked(Character, Ladder, From, Mouth, true, Deck);
    const FVector Edge = Mouth - Across * (Width / Distance);
    return PathBlocked(Character, Ladder, From, Edge, false, Deck) ||
        PathBlocked(Character, Ladder, Edge, Mouth, true, Deck);
}

bool FSCLadderRuntime::TopPathBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
    float At, float Sign, const FTransform& BodyOffset, float TopOffset) const
{
    const FVector Contact = ClimbingFrame(Ladder, At, Sign, BodyOffset, TopOffset).GetLocation();
    const FVector Mouth = ClimbingFrame(Ladder, Ladder.Data.Height * 100.f, Sign, BodyOffset, TopOffset).GetLocation();
    return PathBlocked(Character, Ladder, Contact, Contact, true) ||
        PathBlocked(Character, Ladder, Contact, Mouth, true);
}

const FSCPlayerClip* FSCLadderRuntime::LoadedClip(const ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data, FName State) const
{
    const FSCLadderAction* Motion = Data.Actions.Find(State);
    const auto* Clip = Motion && Kit.Get() == Character.Body->GetKit() ? Clips.Find(Motion->Clip) : nullptr;
    return Clip ? Clip->Get() : nullptr;
}

bool FSCLadderRuntime::ActionBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
    const FSCLadderAction& Motion, const FTransform& From, const FTransform& To, const FTransform& BodyOffset,
    const FPlane& Deck, bool bMount) const
{
    const FSCPlayerClip& Clip = *Clips.FindChecked(Motion.Clip);
    const double Radius = Character.GetCapsuleComponent()->GetScaledCapsuleRadius();
    const FVector Contact = (bMount ? To : From).GetLocation();
    const FTransform Anchor = Ladder.Anchor->GetComponentTransform();
    const int32 Last = FMath::Max(1, FMath::CeilToInt(Clip.Duration * Clip.Fps));
    FVector At = From.GetLocation();
    for (int32 Frame = 1; Frame <= Last; ++Frame)
    {
        const float Clock = Clip.Duration / Motion.Speed * Frame / Last;
        const FVector Next = AlignedAction(Character, Clip, Motion, From, To, BodyOffset, Clock).GetLocation();
        if (Frame < Last && FVector::Dist(At, Next) < Radius * .5) continue;
        const bool bInShaft = AtClimbingLine(Anchor, At, Contact, Radius) && AtClimbingLine(Anchor, Next, Contact, Radius);
        if (PathBlocked(Character, Ladder, At, Next, bInShaft, Deck)) return true;
        At = Next;
    }
    return false;
}

bool FSCLadderRuntime::FindMiddleContact(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
    const FSCLadderMidEntry& Entry, const FTransform& BodyOffset, FMount& Mount) const
{
    const auto& Data = Ladder.Data;
    const FTransform From = Character.GetActorTransform();
    const FPlane Deck = DeckPlane(Ladder, From.GetLocation(), Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    const auto& Feet = MountMiddle[MakeArrayView(MiddleSides).Find(Entry.Direction)];
    const FSCPlayerClip* Clip = LoadedClip(Character, Data, Feet[0]);
    if (!Clip || Mount.Cycle <= 0.f)
    {
        // Before the clip arrives the prompt can still check the level part of the way.
        FVector Over = ClimbingFrame(Ladder, MiddleHeight(Entry.Rung, Mount.TopOffset), MiddleFacing, BodyOffset, Mount.TopOffset).GetLocation();
        Over.Z = From.GetLocation().Z;
        if (Deck.Z > UE_KINDA_SMALL_NUMBER)
            Over.Z += (Deck.PlaneDot(From.GetLocation()) - Deck.PlaneDot(Over)) / Deck.Z;
        Mount.Action = Feet[0];
        return Data.Actions.Contains(Mount.Action) && !PathBlocked(Character, Ladder, From.GetLocation(), Over, false, Deck);
    }
    // The clip decides how far the body goes down from the deck, and the rungs where it ends. In front a foot still stands on
    // the deck while PositionAdjust works, and a contact below the clip's end would pull it into the floor. The client counts
    // whole steps instead (sub_1459d0510): one step (0.5 m) lower in front.
    const float AuthoredDrop = float(ActionMotion(Character, *Clip, Clip->Duration, BodyOffset).GetLocation().Z);
    Mount.Height = ContactAt(MiddleHeight(Entry.Rung, Mount.TopOffset) + AuthoredDrop, Data, Mount.Cycle,
        Entry.Direction == MiddleSides[2]);
    if (Mount.Height < Data.StopBottom * 100.f || Mount.Height > Data.Height * 100.f) return false;
    Mount.Action = Feet[RightFoot(Mount.Height, Mount.Cycle)];
    const FSCLadderAction* Motion = Data.Actions.Find(Mount.Action);
    if (!Motion || Motion->Speed <= 0.f || !LoadedClip(Character, Data, Mount.Action)) return false;
    const FTransform Contact = ClimbingFrame(Ladder, Mount.Height, MiddleFacing, BodyOffset, Mount.TopOffset);
    return !PathBlocked(Character, Ladder, Contact.GetLocation(), Contact.GetLocation(), true) &&
        !ActionBlocked(Character, Ladder, *Motion, From, Contact, BodyOffset, Deck, true);
}

TOptional<FSCLadderRuntime::FStepOff> FSCLadderRuntime::FindLanding(const ASCFirstPersonCharacter& Character,
    const FSCLadderAnchor& Ladder, bool bRight, float At) const
{
    if (At < Ladder.Data.StopBottom * 100.f || At > Ladder.Data.Height * 100.f) return {};
    const FName State = DismountMiddle[bRight][RightFoot(At + ClimbPhase, Cycle)];
    const FSCLadderAction* Motion = Ladder.Data.Actions.Find(State);
    const FSCPlayerClip* Clip = LoadedClip(Character, Ladder.Data, State);
    if (!Clip || Motion->Speed <= 0.f) return {};
    const double HalfHeight = Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FTransform Contact = OnLadder(Ladder, At);
    FTransform Target = RootMotion(Character, *Clip, Clip->Duration) * Contact;
    const TOptional<FVector> Stands = StandingPlace(Character, Target.GetLocation());
    if (!Stands) return {};
    Target.SetLocation(*Stands);
    if (PathBlocked(Character, Ladder, Character.GetActorLocation(), Contact.GetLocation(), true) ||
        ActionBlocked(Character, Ladder, *Motion, Contact, Target, BodyInActor, DeckPlane(Ladder, *Stands, HalfHeight), false)) return {};
    return FStepOff{bRight, At, State, Target.GetRelativeTransform(Ladder.Anchor->GetComponentTransform())};
}

TOptional<FVector> FSCLadderRuntime::StandingPlace(const ASCFirstPersonCharacter& Character, const FVector& Centre, double ExtraDrop) const
{
    // ResolveSpawn also asks for a free way of two capsule widths from there, which a deck beside a ladder need not have.
    const auto* Capsule = Character.GetCapsuleComponent();
    const auto* Movement = Character.GetCharacterMovement();
    const FVector Feet = FVector::UpVector * Capsule->GetScaledCapsuleHalfHeight(), Reach = FVector::UpVector * Movement->MaxStepHeight;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLadderLanding), false, &Character);
    Character.AddGridIgnores(Params, Centre, Feet.Z);
    const FCollisionResponseParams Responses(Capsule->GetCollisionResponseToChannels());
    const UWorld& World = *Character.GetWorld();
    FHitResult Floor;
    if (!World.LineTraceSingleByChannel(Floor, Centre - Feet + Reach, Centre - Feet - Reach - FVector::UpVector * ExtraDrop,
        ECC_Pawn, Params, Responses) || !Movement->IsWalkable(Floor)) return {};
    // The lower hemisphere needs more vertical clearance where it touches a ramp.
    const double SlopeClearance = Capsule->GetScaledCapsuleRadius() * (1. / Floor.ImpactNormal.Z - 1.);
    const FVector Stands = Floor.ImpactPoint + Feet + FVector::UpVector * (SlopeClearance + UCharacterMovementComponent::MAX_FLOOR_DIST);
    if (World.OverlapBlockingTestByChannel(Stands, FQuat::Identity, ECC_Pawn, Capsule->GetCollisionShape(), Params, Responses)) return {};
    return Stands;
}

TOptional<FSCLadderRuntime::FStepOff> FSCLadderRuntime::FindStepOff(const ASCFirstPersonCharacter& Character,
    const FSCLadderAnchor& Ladder) const
{
    if ((Phase != EPhase::Climb && Phase != EPhase::Look) || FacingSign != MiddleFacing) return {};
    const auto& Data = Ladder.Data;
    const float Rung = Cycle / Data.TravelInRungs;
    const bool bLooksRight = RelativeView.Yaw > 0;
    TOptional<FStepOff> Best;
    float BestHeightError = TNumericLimits<float>::Max();
    for (const bool bRight : {bLooksRight, !bLooksRight})
        for (const FSCLadderMidEntry& Entry : Data.MidEntries)
        {
            // Within the reach of the get-off below the deck, or a rung above it (sub_1459c22c0).
            const float Deck = MiddleHeight(Entry.Rung, RungTopOffset), Below = Data.StopTop[bRight ? 2 : 1] * 100.f + Rung;
            if (Entry.Direction != MiddleSides[bRight] || Height < Deck - Below || Height >= Deck + Rung) continue;
            const float HeightError = FMath::Abs(Height - Deck);
            if (HeightError >= BestHeightError) continue;
            if (auto Found = FindLanding(Character, Ladder, bRight, ContactAt(Deck, Data, Cycle)))
            {
                Best = Found;
                BestHeightError = HeightError;
            }
        }
    return Best;
}

TOptional<float> FSCLadderRuntime::HighestDeck(const FSCLadderAnchor& Ladder) const
{
    const auto& Data = Ladder.Data;
    if (!Data.bEndsAtHighestDeck || Data.TopExits != FIntVector::ZeroValue || FacingSign != MiddleFacing) return {};
    int32 Rung = 0;
    for (const FSCLadderMidEntry& Entry : Data.MidEntries)
        if (Entry.Direction == MiddleSides[0] || Entry.Direction == MiddleSides[1]) Rung = FMath::Max(Rung, Entry.Rung);
    if (Rung == 0) return {};
    return ContactAt(MiddleHeight(Rung, RungTopOffset), Data, Cycle);
}

FTransform FSCLadderRuntime::OnLadder(const FSCLadderAnchor& Ladder, float Z) const
{
    return ClimbingFrame(Ladder, Z, FacingSign, BodyInActor, RungTopOffset);
}

FTransform FSCLadderRuntime::RootMotion(const ASCFirstPersonCharacter& Character, const FSCPlayerClip& Clip, float Seconds) const
{
    return ActionMotion(Character, Clip, Seconds, BodyInActor);
}

float FSCLadderRuntime::ClimbSample(const FSCPlayerClip& Clip, float Shift) const
{
    const float Distance = FMath::Fmod(Height + ClimbPhase + Shift, Cycle);
    const int32 Next = Algo::UpperBound(ClimbHeights, Distance);
    if (Next <= 0) return 0.f;
    if (Next >= ClimbHeights.Num()) return Clip.Duration;
    const float A = ClimbHeights[Next - 1], B = ClimbHeights[Next];
    return FMath::Min((Next - 1 + (Distance - A) / (B - A)) / Clip.Fps, Clip.Duration);
}

void FSCLadderRuntime::StartAction(const FSCLadderAnchor& Ladder, FName State, EPhase NewPhase)
{
    bBlendClimb = NewPhase == EPhase::Climb && Phase == EPhase::Mount;
    Phase = NewPhase;
    Action = State;
    ActionClock = 0;
    if (NewPhase != EPhase::Climb) StepOff.Reset();
    UE_LOGF(LogSCLadder, Display, "LADDER_STATE id=%ls state=%ls clip=%ls height_cm=%.2f",
        *Ladder.EntityId, *State.ToString(), *Ladder.Data.Actions.FindChecked(State).Clip.ToString(), Height);
}

bool FSCLadderRuntime::CanMount(const ASCFirstPersonCharacter& Character, FString* Refusal) const
{
    if (bClipLoadFailed && Kit.Get() == Character.Body->GetKit()) return false;
    return FindApproach(Character, false, nullptr, Refusal).Index != INDEX_NONE;
}

TOptional<FSCLadderRuntime::FMount> FSCLadderRuntime::CheckMount(const ASCFirstPersonCharacter& Character,
    const FSCLadderAnchor& Ladder, const FApproach& Approach, const FTransform& BodyOffset, const TCHAR*& Reason) const
{
    Reason = TEXT("No clear path to the ladder");
    const auto& Data = Ladder.Data;
    const bool bTop = Approach.Entry == EEntry::Top;
    const bool bAirCatch = Approach.Entry == EEntry::Jump || Approach.Entry == EEntry::Fall;
    FMount Mount{bTop ? MountTop : MountBottom, Data.MountBottom * 100.f, Approach.FacingSign};
    const FSCPlayerClip* Loop = LoadedClip(Character, Data, Climb);
    if (Loop)
    {
        Mount.ClipRise = float(ActionMotion(Character, *Loop, Loop->Duration, BodyOffset).GetLocation().Z);
        if (!FMath::IsFinite(Mount.ClipRise) || Mount.ClipRise <= UE_KINDA_SMALL_NUMBER) return {};
    }
    const float MeshCycle = Ladder.Rungs.Pitch * Data.TravelInRungs;
    // Fine repeated mesh detail is not climbable rung spacing. The loop gives its own scale.
    const bool bUseMesh = MeshCycle > UE_KINDA_SMALL_NUMBER &&
        (!Loop || (MeshCycle >= Mount.ClipRise * .5f && MeshCycle <= Mount.ClipRise * 2.f));
    Mount.Cycle = bUseMesh ? MeshCycle : Mount.ClipRise;
    Mount.TopOffset = bUseMesh ? Ladder.Rungs.TopOffset : 0.f;
    if (Approach.Entry == EEntry::Middle)
    {
        if (!FindMiddleContact(Character, Ladder, Data.MidEntries[Approach.MidEntry], BodyOffset, Mount)) return {};
        return Mount;
    }

    const FVector From = Character.GetActorLocation();
    if (bAirCatch)
    {
        double BestAdjust = TNumericLimits<double>::Max();
        Mount.Action = NAME_None;
        const float ApproachHeight = Approach.Height - Mount.TopOffset;
        const auto& Variants = Approach.Entry == EEntry::Jump ? MountJump : MountFall;
        for (const bool bRight : {false, true})
        {
            const FSCLadderAction* Entry = Data.Actions.Find(Variants[bRight]);
            if (!Entry || Entry->Speed <= 0.f) continue;
            const FSCPlayerClip* Clip = LoadedClip(Character, Data, Variants[bRight]);
            if (!Clip || Mount.Cycle <= 0.f)
            {
                if (Mount.Action.IsNone())
                {
                    Mount.Action = Variants[bRight];
                    Mount.Height = ApproachHeight;
                }
                continue;
            }
            const float Authored = ApproachHeight + float(ActionMotion(Character, *Clip, Clip->Duration, BodyOffset).GetLocation().Z);
            const float Offset = bRight ? 0.f : Mount.Cycle * .5f;
            const float OnRung = FMath::GridSnap(Authored - Offset, Mount.Cycle) + Offset;
            const double Adjust = FMath::Abs(OnRung - Authored);
            if (OnRung < Data.StopBottom * 100.f || OnRung > Data.Height * 100.f || Adjust >= BestAdjust) continue;
            BestAdjust = Adjust;
            Mount.Action = Variants[bRight];
            Mount.Height = OnRung;
        }
    }
    const FSCLadderAction* Motion = Data.Actions.Find(Mount.Action);
    if (!Motion || Motion->Speed <= 0.f) return {};
    if (bTop)
    {
        if (!FindTopContact(Character, Ladder, BodyOffset, Mount, Reason)) return {};
        return Mount;
    }
    if (Mount.Height < 0.f || Mount.Height > Data.Height * 100.f) return {};
    const FVector Target = ClimbingFrame(Ladder, Mount.Height, Mount.FacingSign, BodyOffset, Mount.TopOffset).GetLocation();
    if (PathBlocked(Character, Ladder, From, Target, !bAirCatch)) return {};
    return Mount;
}

bool FSCLadderRuntime::TryMount(ASCFirstPersonCharacter& Character, bool bAutomatic)
{
    if (bClipLoadFailed && Kit.Get() == Character.Body->GetKit()) return false;
    FMount Mount;
    FApproach Approach = FindApproach(Character, bAutomatic, &Mount);
    if (Approach.Index == INDEX_NONE) return false;
    const bool bWasLoading = bLoading;
    if (!HaveClips(Character, Approach.Vehicle->LadderAnchors[Approach.Index].Data)) return bLoading;
    if (bWasLoading)
    {
        // The freshly loaded clips replace the provisional reach and path estimates.
        Approach = FindApproach(Character, bAutomatic, &Mount);
        if (Approach.Index == INDEX_NONE) return false;
        if (!HaveClips(Character, Approach.Vehicle->LadderAnchors[Approach.Index].Data)) return bLoading;
    }

    const FSCLadderAnchor& Ladder = Approach.Vehicle->LadderAnchors[Approach.Index];
    const auto& Data = Ladder.Data;
    const FSCPlayerClip& Loop = *Clips.FindChecked(Data.Actions.FindChecked(Climb).Clip);
    if (Mount.ClipRise <= UE_KINDA_SMALL_NUMBER) return false;
    const ESCWeaponState Weapon = Character.Body->GetWeaponState();
    if (Weapon == ESCWeaponState::Armed) Character.Body->RequestSlot(INDEX_NONE);
    if (Weapon != ESCWeaponState::Unarmed) return true;

    BodyInActor = LadderBodyOffset(Character);
    Cycle = Mount.Cycle;
    RungTopOffset = Mount.TopOffset;
    Height = Mount.Height;
    ClimbPhase = 0.f;
    FacingSign = Mount.FacingSign;
    const bool bAirCatch = Approach.Entry == EEntry::Jump || Approach.Entry == EEntry::Fall;
    // Convert clip rise to the mesh's rung spacing. Invert the sampled curve to keep
    // the climb in phase with the rungs when the pinned root advances at a different rate.
    ClimbHeights.Reset();
    ClimbHeights.Add(0.f);
    for (int32 Frame = 1, Last = FMath::CeilToInt(Loop.Duration * Loop.Fps); Frame <= Last; ++Frame)
    {
        const float Time = FMath::Min(Frame / Loop.Fps, Loop.Duration);
        const float Rise = float(RootMotion(Character, Loop, Time).GetLocation().Z) * (Cycle / Mount.ClipRise);
        ClimbHeights.Add(FMath::Clamp(Rise, ClimbHeights.Last(), Cycle));
    }
    if (Approach.Entry == EEntry::Bottom)
    {
        const auto& Animator = Character.Body->GetAnimator();
        const auto& Entry = *Clips.FindChecked(Data.Actions.FindChecked(Mount.Action).Clip);
        const auto Mounted = Animator.ActionFootLead(Entry, Entry.Duration);
        const auto Current = Animator.ActionFootLead(Loop, ClimbSample(Loop));
        const auto Other = Animator.ActionFootLead(Loop, ClimbSample(Loop, Cycle * .5f));
        if (Mounted && Current && Other && FMath::Abs(*Mounted - *Other) < FMath::Abs(*Mounted - *Current))
            ClimbPhase = Cycle * .5f;
    }
    Host = Approach.Vehicle;
    Active = Approach.Index;
    PreviousAnchor = Ladder.Anchor->GetComponentTransform();
    AnchorInHost = PreviousAnchor.GetRelativeTransform(Host->GetActorTransform());
    const FTransform StartWorld = Character.GetActorTransform();
    Start = StartWorld.GetRelativeTransform(PreviousAnchor);
    LastHostFrame = Host->GetActorTransform();
    ReturnToApproach.Reset();
    if (bAirCatch)
        AirApproachInAnchor = Start.GetLocation();
    else
        ReturnToApproach = StartWorld.GetRelativeTransform(LastHostFrame);
    AnchorVelocity = FVector::ZeroVector;
    Velocity = 0.f;
    RelativeView = FRotator::ZeroRotator;
    bNeedFreshInput = Approach.Entry != EEntry::Bottom;
    bSlideHeld = false;
    Airborne = {};
    Character.ClearViewHold();
    Character.Body->SetAiming(false);
    Character.Body->SetTrigger(false);
    Character.SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
    Character.GetCharacterMovement()->StopMovementImmediately();
    Character.GetCharacterMovement()->DisableMovement();
    SavedCollision = Character.GetCapsuleComponent()->GetCollisionEnabled();
    Character.GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    bSavedControllerYaw = Character.bUseControllerRotationYaw;
    Character.bUseControllerRotationYaw = false;
    bManualPending = false;
    StartAction(Ladder, Mount.Action, EPhase::Mount);
    return true;
}

bool FSCLadderRuntime::PathBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
    FVector From, FVector To, bool bOnLadder, TOptional<FPlane> Deck) const
{
    const auto* Capsule = Character.GetCapsuleComponent();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLadderPath), false, &Character);
    IgnoreLadderGeometry(Params, Ladder);
    Character.AddGridIgnores(Params, To, Capsule->GetScaledCapsuleHalfHeight());
    float Radius = Capsule->GetScaledCapsuleRadius();
    float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    // Inside the cage the narrower capsule follows the ladder's axis.
    const bool bInCage = bOnLadder && Ladder.Data.bIgnoreStaticCollision;
    const FQuat Rotation = bInCage ? Ladder.Anchor->GetComponentQuat() : FQuat::Identity;
    if (bInCage)
        Radius = FMath::Min(Radius, Ladder.Data.HorizontalOffset * 50.f);
    if (Deck && Deck->Z > UE_KINDA_SMALL_NUMBER)
    {
        const double Alignment = bInCage ? 1. : Deck->Z;
        const double Clearance = FMath::Min(Deck->PlaneDot(From), Deck->PlaneDot(To)) / Alignment;
        const double Below = HalfHeight - Clearance + Radius * (1. / Alignment - 1.);
        const double Shorter = FMath::Clamp(Below * .5, 0., double(HalfHeight - Radius));
        const FVector Raise = Rotation.GetAxisZ() * Shorter;
        From += Raise;
        To += Raise;
        HalfHeight -= float(Shorter);
    }
    const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius, HalfHeight - UE_KINDA_SMALL_NUMBER);
    UWorld& World = *Character.GetWorld();
    const FCollisionResponseParams Responses(Capsule->GetCollisionResponseToChannels());
    if (From.Equals(To))
        return World.OverlapBlockingTestByChannel(To, Rotation, ECC_Pawn, Shape, Params, Responses);
    FHitResult Hit;
    const bool bBlocked = World.SweepSingleByChannel(Hit, From, To, Rotation, ECC_Pawn, Shape, Params, Responses);
    UE_CLOGF(bBlocked && Phase == EPhase::Mount, LogSCLadder, Verbose, "LADDER_MOUNT_BLOCKED part=%ls normal=%ls penetrating=%d",
        *GetNameSafe(Hit.GetComponent()), *Hit.ImpactNormal.ToCompactString(), Hit.bStartPenetrating);
    return bBlocked;
}

bool FSCLadderRuntime::TryDismount(ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, bool bTop, bool bSlide)
{
    const int32 Choices = bTop ? 3 : 1;
    const auto& Data = Ladder.Data;
    for (int32 Direction = 0; Direction < Choices; ++Direction)
    {
        if (bTop)
        {
            if (!Data.TopExits[Direction] || Height < float((Data.Height - Data.StopTop[Direction]) * 100.)) continue;
            if (Data.bIgnoreStaticCollision && TopPathBlocked(Character, Ladder, Height, FacingSign, BodyInActor, RungTopOffset)) return false;
        }
        const FName State = bTop ? TopExitAction(Character, Data, Direction) : (bSlide ? SlideDismount : DismountBottom);
        const FSCLadderAction* Motion = Data.Actions.Find(State);
        if (!Motion || Motion->Speed <= 0.f) continue;
        const FSCPlayerClip& Clip = *Clips.FindChecked(Motion->Clip);
        const FTransform Current = OnLadder(Ladder, Height);
        FTransform Target = RootMotion(Character, Clip, Clip.Duration) * Current;
        if (bTop)
        {
            const FTransform Anchor = Ladder.Anchor->GetComponentTransform();
            const FVector Up = Anchor.GetUnitAxis(EAxis::Z);
            double ExtraDrop = 0.;
            if (Up.Z >= Character.GetCharacterMovement()->GetWalkableFloorZ())
            {
                const FVector Feet = Target.GetLocation() -
                    FVector::UpVector * Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
                const FVector Top = Anchor.TransformPosition(FVector(0, 0, Data.Height * 100.));
                const double AboveDeck = (Feet - Top).Dot(Up) / Up.Z;
                const double Rise = (Target.GetLocation() - Current.GetLocation()).Dot(Up);
                // Reach the deck plane plus a step. Bound the extension by the clip's rise and the measured rung offset.
                const double Limit = (FMath::Max(0., Rise) + FMath::Abs(RungTopOffset)) / Up.Z;
                ExtraDrop = FMath::Clamp(AboveDeck, 0., Limit);
            }
            const auto Stands = StandingPlace(Character, Target.GetLocation(), ExtraDrop);
            if (!Stands) continue;
            Target.SetLocation(*Stands);
        }
        else
        {
            const FVector ExpectedFeet = Target.GetLocation() -
                FVector::UpVector * Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
            FVector Centre;
            bool bCrouched = false;
            if (!Character.ResolveSpawn(ExpectedFeet, Centre, bCrouched) || bCrouched) continue;
            Target.SetLocation(Centre);
        }
        const FTransform Anchor = Ladder.Anchor->GetComponentTransform();
        Start = Current.GetRelativeTransform(Anchor);
        End = Target.GetRelativeTransform(Anchor);
        RemountDelay = bTop ? Data.Top.RemountDelay : Data.Bottom.RemountDelay;
        bTopDismount = bTop;
        StartAction(Ladder, State, EPhase::Dismount);
        return true;
    }
    return false;
}

FName FSCLadderRuntime::TopExitAction(const ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data, int32 Direction) const
{
    const auto& Variants = DismountTop[Direction];
    const bool bRight = RightFoot(Height + ClimbPhase, Cycle);
    const FName Preferred = Variants[bRight], Alternative = Variants[!bRight];
    const auto* Loop = LoadedClip(Character, Data, Climb);
    const auto* First = LoadedClip(Character, Data, Preferred);
    const auto* Second = LoadedClip(Character, Data, Alternative);
    if (!Loop || !Second || Data.Actions.FindChecked(Alternative).Speed <= 0.f) return Preferred;
    if (!First || Data.Actions.FindChecked(Preferred).Speed <= 0.f) return Alternative;
    // The clips' actual foot poses can differ from their fragment tags.
    const auto& Animator = Character.Body->GetAnimator();
    const auto Current = Animator.ActionFootLead(*Loop, ClimbSample(*Loop));
    const auto A = Animator.ActionFootLead(*First, 0.f), B = Animator.ActionFootLead(*Second, 0.f);
    return Current && A && B && FMath::Abs(*Current - *B) < FMath::Abs(*Current - *A) ? Alternative : Preferred;
}

bool FSCLadderRuntime::ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels)
{
    if (!OwnsMovement()) return false;
    SetRelativeView(Character, RelativeView + FRotator(-Pixels.Y * .2, Pixels.X * .2, 0));
    return true;
}

void FSCLadderRuntime::SetView(ASCFirstPersonCharacter& Character, const FRotator& WorldView)
{
    SetRelativeView(Character, (Character.GetActorQuat().Inverse() * WorldView.Quaternion()).Rotator());
}

void FSCLadderRuntime::SetRelativeView(ASCFirstPersonCharacter& Character, FRotator View)
{
    if (!Host.IsValid() || !Host->LadderAnchors.IsValidIndex(Active)) return;
    const FSCLadderDefinition& Data = Host->LadderAnchors[Active].Data;
    RelativeView.Yaw = FMath::Clamp(View.Yaw, -double(Data.HorizontalView), double(Data.HorizontalView));
    RelativeView.Pitch = FMath::Clamp(View.Pitch, -double(Data.DownView), double(Data.UpView));
    if (Character.Controller)
        Character.Controller->SetControlRotation((Character.GetActorQuat() * RelativeView.Quaternion()).Rotator());
}

void FSCLadderRuntime::Jump(ASCFirstPersonCharacter& Character)
{
    if (Phase != EPhase::Climb && Phase != EPhase::Look && Phase != EPhase::Slide && Phase != EPhase::SlideEnter) return;
    if (!Host.IsValid() || !Host->LadderAnchors.IsValidIndex(Active)) return;
    const FSCLadderAnchor& Ladder = Host->LadderAnchors[Active];
    const auto& Data = Ladder.Data;
    if (!Ladder.Anchor.IsValid() || !CanJump(Data)) return;
    const double Yaw = FMath::Clamp(RelativeView.Yaw, -double(Data.JumpYawCutoff), double(Data.JumpYawCutoff));
    const double Pitch = FMath::Clamp(RelativeView.Pitch / Data.JumpPitchCutoff, -1.0, 1.0);
    const double ForwardSpeed = FMath::Lerp(Data.JumpForward.Y, Data.JumpForward.X, FMath::Abs(Yaw) / Data.JumpYawCutoff);
    const double UpSpeed = FMath::Lerp(Data.JumpUp.X, Data.JumpUp.Y, (Pitch + 1.0) * .5);
    const FVector Away = -Character.GetActorForwardVector().GetSafeNormal2D().RotateAngleAxis(-Yaw, FVector::UpVector);
    const FVector Launch = (Away * ForwardSpeed + FVector::UpVector * UpSpeed) * 100;
    auto* Move = Character.GetCharacterMovement();
    const double Gravity = -Move->GetGravityZ();
    if (Gravity <= UE_KINDA_SMALL_NUMBER) return;
    // Check both halves of the hop near the ladder. CMC owns collision and gravity after release.
    const FVector From = Character.GetActorLocation();
    const double ApexTime = Launch.Z / Gravity;
    const FVector Apex = From + Launch * ApexTime - FVector::UpVector * (.5 * Gravity * FMath::Square(ApexTime));
    const FVector To = From + FVector(Launch.X, Launch.Y, 0) * (2 * ApexTime);
    if (PathBlocked(Character, Ladder, From, Apex, false) || PathBlocked(Character, Ladder, Apex, To, false)) return;

    RemountDelay = FMath::Max(Data.Bottom.RemountDelay, Data.Top.RemountDelay);
    Restore(Character, true);
    Move->Velocity = Launch + AnchorVelocity;
    Character.Body->PlayJumpTakeoff();
    Airborne = Data.Actions.FindRef(JumpLaunch);
    FallLoop = Data.Actions.FindRef(JumpFall);
    if (Airborne.Clip.IsNone()) Airborne = FallLoop;
    ActionClock = 0.f;
    UpdateAirbornePose(Character, 0.f);
}

void FSCLadderRuntime::UpdateAirbornePose(ASCFirstPersonCharacter& Character, float Delta)
{
    if (Airborne.Clip.IsNone()) return;
    if (Kit.Get() != Character.Body->GetKit() || !Character.GetCharacterMovement()->IsFalling())
    {
        Character.Body->SetSeatAction(nullptr, 0.f, 1.f, 0.f);
        Airborne = {};
        return;
    }
    const FSCPlayerClip* Clip = Clips.FindChecked(Airborne.Clip).Get();
    ActionClock += Delta;
    if (!Airborne.bLoop && ActionClock * Airborne.Speed >= Clip->Duration && !FallLoop.Clip.IsNone())
    {
        Airborne = FallLoop;
        ActionClock = 0.f;
        Clip = Clips.FindChecked(Airborne.Clip).Get();
    }
    const float Time = ActionClock * Airborne.Speed;
    const float Sample = Airborne.bLoop && Clip->Duration > 0.f ? FMath::Fmod(Time, Clip->Duration) : FMath::Min(Time, Clip->Duration);
    const float Blend = Airborne.Blend > 0.f ? FMath::Min(ActionClock / Airborne.Blend, 1.f) : 1.f;
    Character.Body->SetSeatAction(Clip, Sample, Blend, 0.f);
}

void FSCLadderRuntime::Restore(ASCFirstPersonCharacter& Character, bool bFalling)
{
    Phase = EPhase::Walk;
    Active = INDEX_NONE;
    StepOff.Reset();
    Character.Body->SetSeatAction(nullptr, 0.f, 1.f, 0.f);
    Character.bUseControllerRotationYaw = bSavedControllerYaw;
    Character.GetCapsuleComponent()->SetCollisionEnabled(SavedCollision);
    Character.SetActorRotation(FRotator(0, Character.GetActorRotation().Yaw, 0));
    Character.GetCharacterMovement()->SetMovementMode(bFalling ? MOVE_Falling : MOVE_Walking);
    Character.ClearInput();
    UE_LOGF(LogSCLadder, Display, "LADDER_STATE state=%ls", bFalling ? TEXT("falling") : TEXT("walking"));
}

TOptional<FVector> FSCLadderRuntime::AirReleasePlace(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder) const
{
    const auto* Capsule = Character.GetCapsuleComponent();
    const FVector Centre = Character.GetActorLocation();
    const FCollisionShape Shape = Capsule->GetCollisionShape();
    const FCollisionResponseParams Responses(Capsule->GetCollisionResponseToChannels());
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLadderRelease), false, &Character);
    Character.AddGridIgnores(Params, Centre, Capsule->GetScaledCapsuleHalfHeight());
    UWorld& World = *Character.GetWorld();
    auto Blocked = [&](const FVector& At) {
        return World.OverlapBlockingTestByChannel(At, FQuat::Identity, ECC_Pawn, Shape, Params, Responses);
    };
    if (Blocked(Centre))
    {
        FCollisionQueryParams Shaft = Params;
        IgnoreLadderGeometry(Shaft, Ladder);
        auto FindClear = [&](FVector Outside) -> TOptional<FVector> {
            FHitResult Hit;
            if (World.SweepSingleByChannel(Hit, Centre, Outside, FQuat::Identity, ECC_Pawn, Shape, Shaft, Responses))
            {
                if (Hit.bStartPenetrating) return {};
                Outside = Hit.Location;
            }
            if (Blocked(Outside) ||
                !World.SweepSingleByChannel(Hit, Outside, Centre, FQuat::Identity, ECC_Pawn, Shape, Params, Responses)) return {};
            if (!Blocked(Hit.Location)) return Hit.Location;

            // Sweep contact can itself overlap. Close the gap from the known clear side.
            FVector Contact = Hit.Location;
            for (int32 Step = 0; Step < 8; ++Step)
            {
                const FVector Between = (Outside + Contact) * .5;
                if (Blocked(Between)) Contact = Between;
                else Outside = Between;
            }
            return Outside;
        };

        // A ladder cage can leave less room directly behind the player than along the way in.
        const double Radius = Capsule->GetScaledCapsuleRadius();
        const FVector Away = -FacingSign * PreviousAnchor.GetUnitAxis(EAxis::X).GetSafeNormal2D();
        TOptional<FVector> Clear = FindClear(Centre + Away * Radius);
        const FVector Approach = PreviousAnchor.TransformPosition(AirApproachInAnchor);
        if (!Clear && FVector::DistSquared2D(Approach, Centre) <= FMath::Square(2. * Radius) &&
            FMath::Abs(Approach.Z - Centre.Z) <= Capsule->GetScaledCapsuleHalfHeight())
            Clear = FindClear(Approach);
        return Clear;
    }
    return Centre;
}

void FSCLadderRuntime::Recover(ASCFirstPersonCharacter& Character, bool bVoluntary)
{
    if (!OwnsMovement()) return;
    if (Character.IsActorBeingDestroyed() || !Character.GetWorld())
    {
        Restore(Character);
        return;
    }
    const bool bHostAlive = Host.IsValid() && !Host->IsActorBeingDestroyed();
    const FSCLadderAnchor* Ladder = bHostAlive && Host->LadderAnchors.IsValidIndex(Active) ? &Host->LadderAnchors[Active] : nullptr;
    RemountDelay = Ladder ? FMath::Max(Ladder->Data.Bottom.RemountDelay, Ladder->Data.Top.RemountDelay) : 0.f;
    if (!ReturnToApproach && Ladder)
    {
        if (const auto Clear = AirReleasePlace(Character, *Ladder))
        {
            Character.SetActorLocation(*Clear, false, nullptr, ETeleportType::TeleportPhysics);
            Restore(Character, true);
            Character.GetCharacterMovement()->Velocity = AnchorVelocity;
            return;
        }
        if (bVoluntary)
        {
            UE_LOGF(LogSCLadder, Verbose, "LADDER_RELEASE_BLOCKED id=%ls height_cm=%.2f", *Ladder->EntityId, Height);
            return;
        }
    }

    TOptional<FTransform> Safe;
    if (ReturnToApproach) Safe = *ReturnToApproach * (bHostAlive ? Host->GetActorTransform() : LastHostFrame);
    const bool bClear = Character.StandAgain(Safe);
    Restore(Character);
    if (!bClear) Character.ToggleNoclip();
}

void FSCLadderRuntime::Stop(ASCFirstPersonCharacter& Character)
{
    Recover(Character);
    if (!Airborne.Clip.IsNone()) Character.Body->SetSeatAction(nullptr, 0.f, 1.f, 0.f);
    Airborne = {};
    Request.Cancel();
    bLoading = bClipLoadFailed = bManualPending = false;
    Clips.Reset();
    Kit.Reset();
}

bool FSCLadderRuntime::Interact(ASCFirstPersonCharacter& Character)
{
    if (OwnsMovement())
    {
        if (StepOff || (Phase == EPhase::Dismount && AtMiddleDeck(Action))) return true; // already getting off
        if (Host.IsValid() && Host->LadderAnchors.IsValidIndex(Active) && Host->LadderAnchors[Active].Anchor.IsValid())
            StepOff = FindStepOff(Character, Host->LadderAnchors[Active]);
        if (!StepOff) Recover(Character, true);
        else if (Phase == EPhase::Look) StartAction(Host->LadderAnchors[Active], Climb, EPhase::Climb);
        return true;
    }
    const bool bHandled = TryMount(Character, false);
    bManualPending = bHandled && !OwnsMovement();
    return bHandled;
}

FSCPromptOption FSCLadderRuntime::ActivePrompt(const ASCFirstPersonCharacter& Character) const
{
    if (StepOff || (Phase == EPhase::Dismount && AtMiddleDeck(Action))) return {};
    if (Host.IsValid() && Host->LadderAnchors.IsValidIndex(Active) && Host->LadderAnchors[Active].Anchor.IsValid())
    {
        const auto& Ladder = Host->LadderAnchors[Active];
        if (const auto Found = FindStepOff(Character, Ladder))
            return {Found->bRight ? TEXT("Step off to the right") : TEXT("Step off to the left")};
        if (!ReturnToApproach && !AirReleasePlace(Character, Ladder))
            return {TEXT("Let go"), false, TEXT("No room to let go")};
    }
    return {ReturnToApproach.IsSet() ? TEXT("Return to approach") : TEXT("Let go")};
}

FString FSCLadderRuntime::ControlsHint() const
{
    FString Hint = TEXT("W / S: Climb");
    if (Host.IsValid() && Host->LadderAnchors.IsValidIndex(Active))
    {
        const auto& Data = Host->LadderAnchors[Active].Data;
        if (CanSlide(Data)) Hint += TEXT("   Shift+S: Slide");
        if (CanJump(Data)) Hint += TEXT("   Space: Jump");
    }
    return Hint;
}

FString FSCLadderRuntime::State() const
{
    return FString::Printf(TEXT("LADDER_STATUS state=%s index=%d height_cm=%.2f speed_cm_s=%.2f yaw=%.2f loading=%d airborne_clip=%s"),
        !OwnsMovement() ? TEXT("walking") : *Action.ToString(), Active, Height, Velocity, RelativeView.Yaw, bLoading, *Airborne.Clip.ToString());
}

void FSCLadderRuntime::StopSlide(const FSCLadderAnchor& Ladder)
{
    Velocity = 0.f;
    const FTransform Frame = Ladder.Anchor->GetComponentTransform();
    Start = OnLadder(Ladder, Height).GetRelativeTransform(Frame);
    const float Target = FootHeight(Height, Cycle, Ladder.Data);
    End = OnLadder(Ladder, Target).GetRelativeTransform(Frame);
    StartAction(Ladder, SlideStop[RightFoot(Target + ClimbPhase, Cycle)], EPhase::SlideStop);
}

void FSCLadderRuntime::RefreshClimbPose(ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder)
{
    bBlendClimb = false;
    const auto* Loop = Clips.FindChecked(Ladder.Data.Actions.FindChecked(Climb).Clip).Get();
    ApplyLook(Character, FVector2D::ZeroVector);
    Character.Body->SetSeatAction(Loop, ClimbSample(*Loop), 1.f, 0.f);
}

void FSCLadderRuntime::Tick(ASCFirstPersonCharacter& Character, float Delta)
{
    if (!OwnsMovement())
    {
        UpdateAirbornePose(Character, Delta);
        RemountDelay = FMath::Max(RemountDelay - Delta, 0.f);
        if (!TryMount(Character, !bManualPending)) bManualPending = false;
        return;
    }
    if (!Host.IsValid() || Host->IsActorBeingDestroyed() ||
        (Host.Get() != Character.Vehicle && Host.Get() != Character.GetHangar()) ||
        Kit.Get() != Character.Body->GetKit() || !Host->LadderAnchors.IsValidIndex(Active))
    {
        Stop(Character);
        return;
    }
    LastHostFrame = Host->GetActorTransform();
    const FSCLadderAnchor& Ladder = Host->LadderAnchors[Active];
    const USceneComponent* Component = Ladder.Anchor.Get();
    if (!Component || !Component->IsRegistered() ||
        !Component->GetComponentTransform().GetRelativeTransform(Host->GetActorTransform()).Equals(AnchorInHost))
    {
        // The ladder has moved relative to its ship (for example it has started retracting).
        Recover(Character);
        return;
    }

    const FSCLadderDefinition& Data = Ladder.Data;
    const FTransform Anchor = Component->GetComponentTransform();
    const FTransform Carried = Character.GetActorTransform().GetRelativeTransform(PreviousAnchor) * Anchor;
    const FVector Position = Carried.GetLocation();
    const bool bAcrossDeck = Data.bIgnoreStaticCollision && (Action == MountTop || (Phase == EPhase::Dismount && bTopDismount));
    const auto* Capsule = Character.GetCapsuleComponent();
    const double Radius = Capsule->GetScaledCapsuleRadius();
    const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
    TOptional<FPlane> Deck;
    if (AtMiddleDeck(Action))
        Deck = DeckPlane(Ladder, ((Phase == EPhase::Mount ? Start : End) * Anchor).GetLocation(), HalfHeight);
    auto UsesClimbingCapsule = [&](const FVector& To)
    {
        if (!Deck) return true;
        const FVector Contact = OnLadder(Ladder, Height).GetLocation();
        return AtClimbingLine(Anchor, Position, Contact, Radius) && AtClimbingLine(Anchor, To, Contact, Radius);
    };
    const FVector Carry = Position - Character.GetActorLocation();
    if (!Carry.IsNearlyZero())
    {
        if (!bAcrossDeck && PathBlocked(Character, Ladder, Position, Position, UsesClimbingCapsule(Position), Deck))
        {
            Recover(Character);
            return;
        }
        Character.SetActorTransform(Carried, false, nullptr, ETeleportType::TeleportPhysics);
    }
    if (Delta > 0) AnchorVelocity = Carry / Delta;
    PreviousAnchor = Anchor;
    ActionClock += Delta;
    if (StepOff && Height == StepOff->Height)
    {
        // At the contact: the way is checked again, because the climb took time.
        StepOff = FindLanding(Character, Ladder, StepOff->bRight, Height);
        Velocity = 0.f;
        bNeedFreshInput = true;
        if (StepOff)
        {
            Start = OnLadder(Ladder, Height).GetRelativeTransform(Anchor);
            End = StepOff->Landing;
            Deck = DeckPlane(Ladder, (End * Anchor).GetLocation(), HalfHeight);
            RemountDelay = FMath::Max(Data.Bottom.RemountDelay, Data.Top.RemountDelay);
            bTopDismount = false;
            StartAction(Ladder, FName(StepOff->Action), EPhase::Dismount);
        }
    }
    if (FMath::IsNearlyZero(Character.Move.X)) bNeedFreshInput = false;
    const float Input = StepOff ? float(FMath::Sign(StepOff->Height - Height)) : bNeedFreshInput ? 0.f : Character.Move.X;
    const bool bSlideInput = !StepOff && Input < 0.f && Character.IsRunning();
    const bool bStartSlide = bSlideInput && !bSlideHeld && CanSlide(Data);
    bSlideHeld = bSlideInput;
    const float PerRung = Cycle / Data.TravelInRungs;
    if (Phase == EPhase::Look && !FMath::IsNearlyZero(Input))
    {
        RelativeView.Yaw = FMath::FInterpConstantTo(RelativeView.Yaw, 0.0, Delta, Data.LookReturnSpeed);
        if (FMath::Abs(RelativeView.Yaw) <= Data.LookReturnAngle)
        {
            StartAction(Ladder, Climb, EPhase::Climb);
            // The held input can start a slide once the body faces the ladder.
            bSlideHeld = false;
        }
    }
    else if (Phase == EPhase::Look && FMath::Abs(RelativeView.Yaw) <= Data.LookReturnAngle)
        StartAction(Ladder, Climb, EPhase::Climb);
    else if (Phase == EPhase::Climb && bStartSlide)
    {
        Velocity = FMath::Min(0.f, Velocity);
        StartAction(Ladder, SlideEnter[RightFoot(Height + ClimbPhase, Cycle)], EPhase::SlideEnter);
    }
    else if ((Phase == EPhase::Slide || Phase == EPhase::SlideEnter) && !bSlideInput)
        StopSlide(Ladder);

    const FSCLadderAction& Motion = Data.Actions.FindChecked(Action);
    const FSCPlayerClip* Clip = Clips.FindChecked(Motion.Clip).Get();
    const bool bBlend = Phase != EPhase::Look && (Phase != EPhase::Climb || bBlendClimb);
    const float Blend = bBlend && Motion.Blend > 0.f ? FMath::Min(ActionClock / Motion.Blend, 1.f) : 1.f;
    float Sample = FMath::Min(ActionClock * Motion.Speed, Clip->Duration);
    const FSCPlayerClip* BodyClip = Clip;
    TOptional<FVector> HeadDirection;
    FTransform Frame;
    const float PreviousHeight = Height;
    const bool bSliding = Phase == EPhase::Slide || Phase == EPhase::SlideEnter;
    const bool bWarp = Phase == EPhase::Mount || Phase == EPhase::Dismount || Phase == EPhase::SlideStop;
    const float Bottom = Data.StopBottom * 100.f;
    float SlideBottom = Bottom;

    if (bWarp)
    {
        const FTransform Target = Phase == EPhase::Mount ? OnLadder(Ladder, Height) : End * Anchor;
        const FTransform Source = Start * Anchor;
        Frame = AlignedAction(Character, *Clip, Motion, Source, Target, BodyInActor, ActionClock);
        if (Action == MountBottom)
        {
            // The authored entry can dip during alignment. The standing surface still supports the player.
            const FVector Up = Anchor.GetUnitAxis(EAxis::Z);
            const double Rise = FVector::DotProduct(Frame.GetLocation() - Source.GetLocation(), Up);
            Frame.AddToTranslation(Up * FMath::Max(0., -Rise));
        }
        if (Phase == EPhase::Dismount && AtMiddleDeck(Action))
        {
            // The clip turns the body to the deck, where the head may be turned already. That goes back over the rest of the clip.
            const float Rest = FMath::Max(Clip->Duration / Motion.Speed - ActionClock, 0.f);
            if (Delta > 0.f) RelativeView.Yaw *= Rest / (Rest + Delta);
        }
    }
    else if (bSliding)
    {
        // Slide speed is a rung rate. Gravity drives the slide after SlideEnterFinished.
        const auto& Off = Data.Actions.FindChecked(SlideDismount);
        const auto& Dismount = *Clips.FindChecked(Off.Clip);
        SlideBottom = FMath::Clamp(float(-RootMotion(Character, Dismount, Dismount.Duration).GetLocation().Z), 0.f, Data.Height * 100.f);
        const float Max = Data.SlideMaxSpeed * PerRung;
        const float Gravity = FMath::Max(Data.SlideMinGravity * 100.f,
            float(-Character.GetCharacterMovement()->GetGravityZ() * Anchor.GetUnitAxis(EAxis::Z).Z));
        const float MovingTime = Phase == EPhase::Slide ? Delta : FMath::Clamp(ActionClock - Motion.SlideEnterFinished, 0.f, Delta);
        const float Before = Velocity;
        Velocity = FMath::Clamp(Velocity - MovingTime * Gravity * (1.f - Data.SlideFriction) * (1.f + Velocity / Max), -Max, 0.f);
        Height = FMath::Max(FMath::Min(Height, SlideBottom), Height + (Velocity + Before) * .5f * MovingTime);
        Frame = OnLadder(Ladder, Height);
        if (Phase == EPhase::Slide && Clip->Duration > 0.f) Sample = FMath::Fmod(ActionClock * Motion.Speed, Clip->Duration);
    }
    else
    {
        if (Phase == EPhase::Climb)
        {
            const float Want = Input * (Input < 0.f ? Data.SpeedUpDown.Y : Data.SpeedUpDown.X) * PerRung;
            Velocity = FMath::FInterpConstantTo(Velocity, Want, Delta,
                (FMath::IsNearlyZero(Want) ? Data.InertiaDecay : Data.Acceleration) * PerRung);
            Height = FMath::Clamp(Height + Velocity * Delta, Bottom, Data.Height * 100.f);
            if (Velocity > 0 && !StepOff && (Data.TopExits.X || Data.TopExits.Y || Data.TopExits.Z))
            {
                double Stop = Data.Height;
                for (int32 Direction = 0; Direction < 3; ++Direction)
                    if (Data.TopExits[Direction]) Stop = FMath::Min(Stop, Data.StopTop[Direction]);
                Height = FMath::Min(Height, FMath::Max(PreviousHeight, float((Data.Height - Stop) * 100.)));
            }
            if (const auto Highest = HighestDeck(Ladder); Highest && Velocity > 0.f)
                Height = FMath::Min(Height, FMath::Max(PreviousHeight, *Highest));
            if (StepOff && (PreviousHeight < StepOff->Height) != (Height < StepOff->Height)) Height = StepOff->Height;
            if (FMath::IsNearlyZero(Input) && FMath::IsNearlyZero(Velocity) && Data.SettleSpeed > 0.f)
                Height = FMath::FInterpConstantTo(Height, FootHeight(Height, Cycle, Data), Delta, Data.SettleSpeed * PerRung);
            Sample = ClimbSample(*Clip);
        }
        else
        {
            // The look clip turns clockwise from its midpoint in game axes. Keep the climbing
            // contacts and send the clip's direction to the neck and head chain.
            const float Neutral = .5f * Clip->Duration;
            const float LookTime = Neutral - float(RelativeView.Yaw / 360.0) * Clip->Duration;
            HeadDirection = Character.Body->GetAnimator().ActionLook(*Clip, LookTime, Neutral);
            BodyClip = Clips.FindChecked(Data.Actions.FindChecked(Climb).Clip).Get();
            Sample = ClimbSample(*BodyClip);
        }
        Frame = OnLadder(Ladder, Height);
    }

    // The authored top transfers cross the deck edge. Keep the shaft clear
    // throughout the transition, including when a hatch closes after it started.
    const bool bBlocked = bAcrossDeck ? TopPathBlocked(Character, Ladder, Height, FacingSign, BodyInActor, RungTopOffset)
                                      : PathBlocked(Character, Ladder, Position, Frame.GetLocation(), UsesClimbingCapsule(Frame.GetLocation()), Deck);
    if (bBlocked)
    {
        Height = PreviousHeight;
        Velocity = 0.f;
        StepOff.Reset();
        if (bSliding) StopSlide(Ladder);
        else if (Phase == EPhase::Mount || bAcrossDeck) Recover(Character);
        else if (Phase == EPhase::Dismount || Phase == EPhase::SlideStop)
        {
            const FTransform Contact = OnLadder(Ladder, Height);
            if (PathBlocked(Character, Ladder, Position, Contact.GetLocation(), true, Deck))
            {
                Recover(Character);
                return;
            }
            Character.SetActorTransform(Contact, false, nullptr, ETeleportType::TeleportPhysics);
            bNeedFreshInput = true;
            StartAction(Ladder, Climb, EPhase::Climb);
            RefreshClimbPose(Character, Ladder);
        }
        else if (Phase == EPhase::Climb) RefreshClimbPose(Character, Ladder);
        return;
    }

    Character.SetActorTransform(Frame, false, nullptr, ETeleportType::TeleportPhysics);
    ApplyLook(Character, FVector2D::ZeroVector);
    Character.Body->SetSeatAction(BodyClip, Sample, Blend, 0.f, HeadDirection);
    if (Phase == EPhase::Climb)
    {
        if (StepOff) return;
        const auto Highest = HighestDeck(Ladder);
        if (Input > 0.f && Highest && Height >= *Highest) StepOff = FindStepOff(Character, Ladder);
        else if (Input > 0.f) TryDismount(Character, Ladder, true);
        else if (Input < 0.f && Height <= Bottom) TryDismount(Character, Ladder, false);
        else if (FMath::IsNearlyZero(Input) && FMath::IsNearlyZero(Velocity) &&
            FMath::IsNearlyEqual(FootHeight(Height, Cycle, Data), Height) && Data.LookReturnSpeed > 0.f &&
            FMath::Abs(RelativeView.Yaw) > Data.LookReturnAngle)
        {
            const FName Look = LookAround[RightFoot(Height + ClimbPhase, Cycle)];
            if (Data.Actions.Contains(Look)) StartAction(Ladder, Look, EPhase::Look);
        }
        return;
    }
    if (bSliding && Height <= SlideBottom && (Phase == EPhase::Slide || ActionClock >= Motion.SlideEnterFinished))
    {
        if (!TryDismount(Character, Ladder, false, true)) StopSlide(Ladder);
        return;
    }
    if (Sample < Clip->Duration) return;
    if (Phase == EPhase::SlideEnter) StartAction(Ladder, SlideLoop, EPhase::Slide);
    else if (Phase == EPhase::Mount || Phase == EPhase::SlideStop)
    {
        // What is below the deck did not count on the way over its edge, and a hatch there can have closed since.
        if (AtMiddleDeck(Action) && PathBlocked(Character, Ladder, Frame.GetLocation(), Frame.GetLocation(), true))
        {
            Recover(Character);
            return;
        }
        const bool bFinishedSlideStop = Phase == EPhase::SlideStop;
        if (bFinishedSlideStop)
            Height = float(Anchor.InverseTransformPosition((BodyInActor * Frame).GetLocation()).Z - RungTopOffset);
        StartAction(Ladder, Climb, EPhase::Climb);
        if (bFinishedSlideStop) RefreshClimbPose(Character, Ladder);
    }
    else if (Phase == EPhase::Dismount)
    {
        const FVector Feet = Frame.GetLocation() - FVector::UpVector * Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        TOptional<FVector> Stands;
        FVector Centre;
        bool bCrouched = false;
        if (bTopDismount || AtMiddleDeck(Action)) Stands = StandingPlace(Character, Frame.GetLocation());
        else if (Character.ResolveSpawn(Feet, Centre, bCrouched) && !bCrouched) Stands = Centre;
        if (!Stands || PathBlocked(Character, Ladder, Frame.GetLocation(), *Stands, false))
        {
            Recover(Character);
            return;
        }
        Character.SetActorLocation(*Stands, false, nullptr, ETeleportType::TeleportPhysics);
        Restore(Character);
    }
}
