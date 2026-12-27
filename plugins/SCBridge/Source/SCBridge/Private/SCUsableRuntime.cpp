// WP-P6-4: the interaction point chooses the place, the place its fragments, and among the ways to sit down the one whose
// clip starts nearest to the player is taken, as in the game. The clip's own motion carries the body.
#include "SCUsableRuntime.h"
#include "SCFirstPersonCharacter.h"
#include "SCPlayerBody.h"
#include "SCSeatRuntime.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCUsable, Log, All);

namespace
{
const FName Seated(TEXT("Seated"));
}

const FSCUsableUse* FSCUsableSlot::FindUse(int32 Point, FName Interaction) const
{
    return bLocated && Points.Contains(Point) ? Uses.FindByPredicate([&](const FSCUsableUse& U) { return U.Interaction == Interaction; }) : nullptr;
}

void FSCUsableSlot::ClipNames(TArray<FString>& Out) const
{
    for (const FSCUsableUse& U : Uses)
        for (const TArray<FSCSeatAction>* Options : {&U.Enter, &U.Idle, &U.Exit})
            for (const FSCSeatAction& Option : *Options)
                if (!Option.PlaysNothing()) Out.AddUnique(Option.Animation.ToString());
}

int32 FSCUsableRuntime::Nearest(TConstArrayView<TOptional<FTransform>> Places, FVector At)
{
    int32 Best = INDEX_NONE;
    double BestDistance = UE_BIG_NUMBER;
    for (int32 I = 0; I < Places.Num(); ++I)
        if (const double Distance = Places[I] ? FVector::DistSquared(Places[I]->GetLocation(), At) : UE_BIG_NUMBER; Distance < BestDistance)
        {
            Best = I;
            BestDistance = Distance;
        }
    return Best;
}

FRotator FSCUsableRuntime::RestView(FVector Look, const FSCUsableSlot& Slot)
{
    FRotator View = Look.Rotation();
    // A head that looks past the vertical (lying on the back) looks up.
    if (FMath::Abs(View.Yaw) > 90.) View = FRotator(View.Pitch < 0 ? -90. : 90., 0, 0);
    return FRotator(FMath::Clamp(View.Pitch, Slot.MinPitch.Get(-89.), Slot.MaxPitch.Get(89.)), FMath::Clamp(View.Yaw, Slot.MinYaw.Get(-180.), Slot.MaxYaw.Get(180.)), 0);
}

FString FSCUsableRuntime::Refusal(const ASCFirstPersonCharacter& Character, const FSCUsableTarget& Usable, int32 Point, FName Interaction)
{
    if (!Usable.Points.IsValidIndex(Point) || !Usable.FindSlot(Usable.Points[Point].Index, Interaction)) return TEXT("not in the viewer yet");
    return Unready(Character);
}

FString FSCUsableRuntime::Unready(const ASCFirstPersonCharacter& Character)
{
    if (!Character.Body->HasBody()) return TEXT("needs the player's body");
    if (Character.bNoclip) return TEXT("leave noclip first");
    if (Character.bIsCrouched) return TEXT("stand up first");
    if (!Character.GetCharacterMovement()->IsMovingOnGround()) return TEXT("not from the air");
    return FString();
}

const FSCPlayerClip* FSCUsableRuntime::Clip(const FSCSeatAction& Of) const
{
    const TSharedPtr<const FSCPlayerClip>* Found = Clips.Find(Of.Animation);
    return Found && Of.Speed > 0.f ? Found->Get() : nullptr;
}

const FSCSeatAction* FSCUsableRuntime::Rested() const
{
    return Use.Idle.FindByPredicate([&](const FSCSeatAction& Option) { return Clip(Option) != nullptr; });
}

void FSCUsableRuntime::Settle()
{
    const FSCSeatAction* Idle = Rested();
    StartClip(EPhase::Use, Idle ? *Idle : FSCSeatAction()); // without one the last pose is held
}

FTransform FSCUsableRuntime::Motion(const ASCFirstPersonCharacter& Character, const FSCSeatAction& Of, float Seconds) const
{
    return BodyInActor.Inverse() * Character.Body->GetAnimator().ActionRootDelta(*Clip(Of), Seconds) * BodyInActor;
}

FTransform FSCUsableRuntime::InUse() const
{
    const FTransform Place = Slot.Anchor * Anchor->GetComponentTransform();
    return FTransform(Place.GetRotation(), Place.GetLocation() - Place.GetRotation().RotateVector(BodyInActor.GetLocation()));
}

FTransform FSCUsableRuntime::Leaving(const ASCFirstPersonCharacter& Character, const FSCSeatAction& Of, float Seconds, bool bBack) const
{
    if (!bBack) return Motion(Character, Of, Seconds) * InUse();
    const float Length = Clip(Of)->Duration;
    return Motion(Character, Of, Length - Seconds) * StartOf(Motion(Character, Of, Length), InUse());
}

const FSCUsableTarget* FSCUsableRuntime::Target() const
{
    USceneComponent* Component = Anchor.Get();
    return Component && Host.IsValid() && !Host->IsActorBeingDestroyed() ? Host->UsableTargets.Find(Component) : nullptr;
}

bool FSCUsableRuntime::Interact(ASCFirstPersonCharacter& Character, FName Interaction)
{
    if (Phase == EPhase::Use) StartExit(Character);
    if (Phase != EPhase::Walk) return true;
    int32 Point = INDEX_NONE;
    const ASCVehicle* On = nullptr;
    const FSCUsableTarget* Usable = Character.AimedUsable(&Point, &On);
    if (!Usable || Interaction.IsNone()) return false;
    const FString Why = Refusal(Character, *Usable, Point, Interaction);
    UE_LOG(LogSCUsable, Display, TEXT("FP_USABLE entity=%s label=\"%s\" point=%s interaction=%s performed=%d%s%s"), *Usable->EntityId, *Usable->Label,
        Usable->Points.IsValidIndex(Point) ? *Usable->Points[Point].Helper : TEXT("-"), *Interaction.ToString(), Why.IsEmpty(), Why.IsEmpty() ? TEXT("") : TEXT(" reason="), *Why);
    if (!Why.IsEmpty()) return false;
    Slot = *Usable->FindSlot(Usable->Points[Point].Index, Interaction);
    Use = *Slot.FindUse(Usable->Points[Point].Index, Interaction);
    Host = const_cast<ASCVehicle*>(On);
    for (const auto& [Component, Candidate] : On->UsableTargets)
        if (&Candidate == Usable) Anchor = Component;
    if (Kit.Get() != Character.Body->GetKit()) Clips.Reset(); // read for another body
    Kit = Character.Body->GetKit();
    TArray<FString> Names;
    FSCUsableSlot Only = Slot;
    Only.Uses = {Use};
    Only.ClipNames(Names);
    Names.RemoveAll([&](const FString& Name) { return Clips.Contains(FName(*Name)); });
    Phase = EPhase::Holster;
    if (Names.IsEmpty()) return true;
    Phase = EPhase::LoadClips;
    if (Request.Start(*Character.Body, USCViewerSubsystem::Get(&Character), MoveTemp(Names), TEXT("SCUsableClipsPackage="), true)) return true;
    UE_LOG(LogSCUsable, Warning, TEXT("USABLE_CLIPS archive unavailable"));
    Phase = EPhase::Walk;
    return false;
}

void FSCUsableRuntime::StartClip(EPhase NewPhase, const FSCSeatAction& Next)
{
    Phase = NewPhase;
    Action = Next;
    Clock = 0.f;
    UE_LOG(LogSCUsable, Display, TEXT("%s"), *State());
}

void FSCUsableRuntime::Begin(ASCFirstPersonCharacter& Character)
{
    BodyInActor = Character.Body->BodyFrame().GetRelativeTransform(Character.GetActorTransform());
    BodyInActor.SetScale3D(FVector::OneVector);
    TArray<TOptional<FTransform>> Starts;
    for (const FSCSeatAction& Option : Use.Enter)
        Starts.Add(Clip(Option) ? StartOf(Motion(Character, Option, Clip(Option)->Duration), InUse()) : TOptional<FTransform>());
    const int32 Chosen = Nearest(Starts, Character.GetActorLocation());
    if (Chosen == INDEX_NONE || !Use.Exit.ContainsByPredicate([&](const FSCSeatAction& Option) { return Clip(Option) != nullptr; }))
    {
        UE_LOG(LogSCUsable, Warning, TEXT("USABLE_CLIPS %s of \"%s\": no clip to begin or to end with"), *Use.Interaction.ToString(), *Slot.Helper);
        Stop(Character);
        return;
    }
    Start = Character.GetActorTransform().GetRelativeTransform(Anchor->GetComponentTransform());
    // The clip's ground is not the floor's height at every usable: the difference is worn off on the way.
    Rise = Character.GetActorLocation().Z - Starts[Chosen]->GetLocation().Z;
    if (FMath::Abs(Rise) > Character.GetCharacterMovement()->MaxStepHeight) Rise = 0.f;

    Character.ClearViewHold();
    Character.ClearInput();
    Character.Body->SetAiming(false);
    Character.Body->SetTrigger(false);
    Character.SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
    Character.GetCharacterMovement()->StopMovementImmediately();
    Character.GetCharacterMovement()->DisableMovement();
    SavedCollision = Character.GetCapsuleComponent()->GetCollisionEnabled();
    Character.GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    bSavedControllerYaw = Character.bUseControllerRotationYaw;
    Character.bUseControllerRotationYaw = false;
    Character.AddTickPrerequisiteActor(Host.Get()); // it may be the hangar's, on a part that moves
    RelativeView = (Character.GetActorQuat().Inverse() * Character.GetViewRotation().Quaternion()).Rotator();
    const FSCSeatAction* Idle = Rested();
    const FSCSeatAction& Held = Idle ? *Idle : Use.Enter[Chosen];
    const FVector Look = Character.Body->GetAnimator().ActionLook(*Clip(Held), Idle ? 0.f : Clip(Held)->Duration);
    Rest = RestView(BodyInActor.TransformVectorNoScale(Look), Slot);
    StartClip(EPhase::Enter, Use.Enter[Chosen]);
}

void FSCUsableRuntime::StartExit(ASCFirstPersonCharacter& Character)
{
    // A chair that stands at a desk has one way out, forward, and no room there: then back the way one sits down on it, else
    // back to where the player stood. Nobody is kept in a place (nor does the game: sub_1459ab250 lets go).
    if (TakeWayOut(Character, Use.Exit, false) || TakeWayOut(Character, Use.Enter, true)) return;
    UE_LOG(LogSCUsable, Display, TEXT("USABLE_EXIT_BLOCKED helper=%s"), *Slot.Helper);
    Stop(Character);
}

bool FSCUsableRuntime::TakeWayOut(ASCFirstPersonCharacter& Character, const TArray<FSCSeatAction>& Options, bool bBack)
{
    const FVector Came = (Start * Anchor->GetComponentTransform()).GetLocation();
    TArray<TOptional<FTransform>> Ends;
    for (const FSCSeatAction& Option : Options)
        Ends.Add(Clip(Option) ? Leaving(Character, Option, Clip(Option)->Duration, bBack) : TOptional<FTransform>());
    const UCapsuleComponent* Capsule = Character.GetCapsuleComponent();
    for (int32 Chosen = Nearest(Ends, Came); Chosen != INDEX_NONE; Chosen = Nearest(Ends, Came))
    {
        const FVector End = Ends[Chosen]->GetLocation();
        FCollisionQueryParams Params(SCENE_QUERY_STAT(SCUsableExit), false, &Character);
        Character.AddGridIgnores(Params, End, Capsule->GetScaledCapsuleHalfHeight());
        if (const TOptional<FVector> Place = FSCSeatRuntime::StandingPlace(*Character.GetWorld(), Capsule->GetCollisionShape(), Params, End,
                Character.GetCharacterMovement()->MaxStepHeight, Character.GetCharacterMovement()->GetWalkableFloorZ()))
        {
            Rise = Place->Z - End.Z;
            Rest = FRotator::ZeroRotator;
            bBackwards = bBack;
            StartClip(EPhase::Exit, Options[Chosen]);
            return true;
        }
        Ends[Chosen].Reset();
    }
    return false;
}

void FSCUsableRuntime::Move(ASCFirstPersonCharacter& Character)
{
    if (Phase == EPhase::Use && Slot.bExitOnMovement) StartExit(Character);
}

bool FSCUsableRuntime::ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels)
{
    if (!OwnsMovement()) return false;
    if (!Character.Controller) return true;
    // The limits are the place's; on the way in and out the view turns to them and back by itself.
    const bool bLimited = Phase == EPhase::Use;
    RelativeView.Yaw = FMath::Clamp(FRotator::NormalizeAxis(RelativeView.Yaw + Pixels.X * .2), bLimited ? Slot.MinYaw.Get(-180.) : -180., bLimited ? Slot.MaxYaw.Get(180.) : 180.);
    RelativeView.Pitch = FMath::Clamp(FRotator::NormalizeAxis(RelativeView.Pitch - Pixels.Y * .2), bLimited ? Slot.MinPitch.Get(-89.) : -89., bLimited ? Slot.MaxPitch.Get(89.) : 89.);
    RelativeView.Roll = 0;
    Character.Controller->SetControlRotation((Character.GetActorQuat() * RelativeView.Quaternion()).Rotator());
    return true;
}

void FSCUsableRuntime::Release(ASCFirstPersonCharacter& Character)
{
    const bool bOwned = OwnsMovement();
    Phase = EPhase::Walk;
    Anchor.Reset();
    if (!bOwned) return;
    if (Host.IsValid() && Host.Get() != Character.Vehicle) Character.RemoveTickPrerequisiteActor(Host.Get());
    Character.Body->SetSeatAction(nullptr, 0.f, 1.f, 0.f);
    Character.bUseControllerRotationYaw = bSavedControllerYaw;
    Character.GetCapsuleComponent()->SetCollisionEnabled(SavedCollision);
    Character.SetActorRotation(FRotator(0, Character.GetActorRotation().Yaw, 0));
    Character.GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Character.ClearInput();
    UE_LOG(LogSCUsable, Display, TEXT("%s"), *State());
}

void FSCUsableRuntime::Stop(ASCFirstPersonCharacter& Character)
{
    Request.Cancel();
    if (!OwnsMovement() || Character.IsActorBeingDestroyed() || !Character.GetWorld())
    {
        Release(Character);
        return;
    }
    // Back to where it began, when that is still there.
    const TOptional<FTransform> Back = Target() ? Start * Anchor->GetComponentTransform() : TOptional<FTransform>();
    const bool bStands = Character.StandAgain(Back);
    Release(Character);
    if (!bStands) Character.ToggleNoclip();
}

void FSCUsableRuntime::Finish(ASCFirstPersonCharacter& Character)
{
    if (!FSCSeatRuntime::StandingClear(Character, Character.GetActorLocation()))
    {
        // Something came into the way meanwhile.
        UE_LOG(LogSCUsable, Display, TEXT("USABLE_EXIT_BLOCKED helper=%s"), *Slot.Helper);
        Character.SetActorTransform(InUse(), false, nullptr, ETeleportType::TeleportPhysics);
        Settle();
        return;
    }
    Release(Character);
}

void FSCUsableRuntime::Tick(ASCFirstPersonCharacter& Character, float Delta)
{
    if (Phase == EPhase::Walk) return;
    if (!Target() || !Kit.IsValid() || Character.Body->GetKit() != Kit.Get())
    {
        Stop(Character);
        return;
    }
    if (!OwnsMovement())
    {
        // Meanwhile walked on, looks at something else, opened a menu, switched to noclip, crouched or jumped.
        if (Character.AimedUsable() != Target() || Character.bMenuOpen || Character.bTeleportMenuOpen || !Unready(Character).IsEmpty())
        {
            Stop(Character);
            return;
        }
        if (Phase == EPhase::LoadClips)
        {
            auto Result = Request.Take();
            if (!Result.IsSet()) return;
            if (!Result->Error.IsEmpty())
            {
                UE_LOG(LogSCUsable, Warning, TEXT("USABLE_CLIPS %s"), *Result->Error);
                Stop(Character);
                return;
            }
            for (auto& [Name, Read] : Result->Clips) Clips.Add(Name, MoveTemp(Read));
            Phase = EPhase::Holster;
        }
        const ESCWeaponState Weapon = Character.Body->GetWeaponState();
        if (Weapon == ESCWeaponState::Armed) Character.Body->RequestSlot(INDEX_NONE);
        if (Weapon == ESCWeaponState::Unarmed) Begin(Character);
        return;
    }

    Clock += Delta;
    const FSCPlayerClip* Playing = Clip(Action);
    const float Seconds = Clock * Action.Speed, Length = Playing ? Playing->Duration : 0.f;
    // A pose is held in a loop for as long as the use lasts; the data does not mark its clip as one.
    const float Passed = !Playing ? 0.f : Phase == EPhase::Use ? FMath::Fmod(Seconds, Length) : FMath::Min(Seconds, Length);
    const float Sample = Phase == EPhase::Exit && bBackwards ? Length - Passed : Passed;
    FTransform Frame = InUse();
    if (Phase == EPhase::Enter)
    {
        const FTransform Aligned = StartOf(Motion(Character, Action, Length), Frame);
        const float Adjusted = Action.PositionAdjust > 0.f ? FMath::Min(Clock / Action.PositionAdjust, 1.f) : 1.f;
        FTransform Warped;
        Warped.Blend(Start * Anchor->GetComponentTransform(), Aligned, Adjusted);
        Frame = Motion(Character, Action, Sample) * Warped;
        Frame.AddToTranslation(FVector(0, 0, Rise * Adjusted * (1.f - Sample / Length)));
    }
    else if (Phase == EPhase::Exit)
    {
        Frame = Leaving(Character, Action, Passed, bBackwards);
        Frame.AddToTranslation(FVector(0, 0, Rise * Passed / Length));
    }
    Character.SetActorTransform(Frame, false, nullptr, ETeleportType::TeleportPhysics);
    if (Phase != EPhase::Use) RelativeView = FMath::RInterpTo(RelativeView, Rest, Delta, 3.f);
    ApplyLook(Character, FVector2D::ZeroVector);
    // A seated body follows the view with its spine, as in the cockpit; a lying one stays down.
    const float Pitch = Use.Stance == Seated ? float(RelativeView.Pitch) : 0.f;
    const float Blend = Action.BlendIn > 0.f ? FMath::Min(Clock / Action.BlendIn, 1.f) : 1.f;
    if (Playing) Character.Body->SetSeatAction(Playing, Sample, Blend, Pitch);
    if (Phase == EPhase::Use || Seconds < Length) return;
    if (Phase == EPhase::Exit)
    {
        Finish(Character);
        return;
    }
    Settle();
}

FString FSCUsableRuntime::Prompt() const
{
    return Phase != EPhase::Use ? FString() : Slot.ExitLabel.IsEmpty() ? Slot.ExitInteraction.ToString() : Slot.ExitLabel;
}

FString FSCUsableRuntime::State() const
{
    static const TCHAR* Names[] = {TEXT("walking"), TEXT("loading"), TEXT("holster"), TEXT("enter"), TEXT("use"), TEXT("exit")};
    return Phase == EPhase::Walk ? TEXT("USABLE_STATE state=walking")
        : FString::Printf(TEXT("USABLE_STATE state=%s interaction=%s helper=%s clip=%s seconds=%.2f rise_cm=%.1f view=%.0f/%.0f"), Names[int32(Phase)],
              *Use.Interaction.ToString(), *Slot.Helper, *Action.Animation.ToString(), Clock, Rise, RelativeView.Yaw, RelativeView.Pitch);
}
