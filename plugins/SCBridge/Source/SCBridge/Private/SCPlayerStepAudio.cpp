// The sampled body pose drives foot sounds after movement, against the floor the capsule can walk on.
#include "SCPlayerBody.h"
#include "SCFirstPersonCharacter.h"
#include "SCFootSurface.h"
#include "SCRigComponent.h"
#include "SCAudioSystem.h"
#include "SCVehicle.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCFootsteps, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarFootstepLog(TEXT("sc.Footsteps.Log"), 0,
    TEXT("1 logs footstep contacts. 2 also logs the sampled pose."));
TAutoConsoleVariable<float> CVarFootstepSpeedOverride(TEXT("sc.Footsteps.ActorSpeedOverride"), -1.f,
    TEXT("Set Actor_Speed for an audio comparison. A negative value uses locomotion speed."));
TAutoConsoleVariable<float> CVarFootstepListenerDistance(TEXT("sc.Footsteps.ListenerDistance"), -1.f,
    TEXT("Treat the body as remote at this listener distance in metres. A negative value uses the real listener."));

struct FFootstepProfile
{
    bool bActive = false;
    int32 MovingFrames = 0, Culled = 0, Traces = 0;
    uint64 Cycles = 0;
};
FFootstepProfile FootstepProfile;
FAutoConsoleCommandWithWorldAndArgs GFootstepProfile(TEXT("sc.Footsteps.Profile"), TEXT("Measure StepSounds on the game thread. start | stop"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*) {
        if (Args.Contains(TEXT("start"))) FootstepProfile = {true};
        else if (Args.Contains(TEXT("stop")) && FootstepProfile.bActive)
        {
            const auto& P = FootstepProfile;
            const double Us = 1.e6 * FPlatformTime::ToSeconds64(P.Cycles);
            UE_LOGF(LogSCFootsteps, Display, "FOOTSTEP_PROFILE frames=%d culled=%d traces=%d total_us=%.2f mean_us=%.3f",
                P.MovingFrames, P.Culled, P.Traces, Us, Us / FMath::Max(1, P.MovingFrames));
            FootstepProfile.bActive = false;
        }
    }));

double AudibleRadiusCm(const FSCAudioManifest& Manifest, const FSCFootstepDefinition& Definition)
{
    double Radius = 0;
    auto Include = [&](const FSCFootstepTriggers& Triggers)
    {
        for (const FString* Key : {&Triggers.Down, &Triggers.Up})
            if (const FSCAudioTrigger* Trigger = Manifest.Triggers.Find(*Key); Trigger && Trigger->IsPlayable())
                Radius = FMath::Max(Radius, 100. * Trigger->RadiusMax);
    };
    Include(Definition.Footwear);
    for (const auto& Pair : Definition.Surfaces) Include(Pair.Value);
    return Radius;
}

bool TraceFoot(const ASCFirstPersonCharacter& Character, const ASCVehicle* Kit, const FVector& Position,
               double HeightCm, FHitResult& Hit)
{
    const UCapsuleComponent* Capsule = Character.GetCapsuleComponent();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCFootstep), true, &Character);
    Params.bReturnPhysicalMaterial = true;
    Params.AddIgnoredActor(Kit);
    for (const UPrimitiveComponent* Ignored : Capsule->GetMoveIgnoreComponents()) Params.AddIgnoredComponent(Ignored);
    for (const AActor* Ignored : Capsule->GetMoveIgnoreActors()) Params.AddIgnoredActor(Ignored);
    const auto* Movement = Character.GetCharacterMovement();
    const FVector Offset = -Movement->GetGravityDirection() * HeightCm;
    const FCollisionResponseParams Response(Capsule->GetCollisionResponseToChannels());
    return Character.GetWorld()->LineTraceSingleByChannel(Hit, Position + Offset, Position - Offset,
        Capsule->GetCollisionObjectType(), Params, Response) && Movement->IsWalkable(Hit);
}
}

void USCPlayerBodyComponent::StepSounds(const FSCAnimatorInput& Input)
{
    const bool bProfile = FootstepProfile.bActive;
    const uint64 Start = bProfile ? FPlatformTime::Cycles64() : 0;
    bool bMoving = false;
    ON_SCOPE_EXIT
    {
        if (bProfile && bMoving)
        {
            FootstepProfile.Cycles += FPlatformTime::Cycles64() - Start;
            ++FootstepProfile.MovingFrames;
        }
    };
    const FSCFootstepDefinition& D = Data->Footsteps;
    if (FootBones[0] == INDEX_NONE || FootBones[1] == INDEX_NONE) return;
    const ASCFirstPersonCharacter* C = Character();
    const auto* Movement = C->GetCharacterMovement();
    const float Speed = Input.Speed;
    const int32 Logging = CVarFootstepLog.GetValueOnGameThread();
    auto LogPose = [&](int32 I, double LocalZ, double WorldZ)
    {
        UE_LOGF(LogSCFootsteps, Display, "FOOT_POSE t=%.4f foot=%ls z_cm=%.2f world_z_cm=%.2f speed_mps=%.3f",
                GetWorld()->GetTimeSeconds(), *D.Bones[I].ToString(), LocalZ, WorldZ, Speed);
    };
    auto ResetContacts = [this]
    {
        for (FSCFootContact& Foot : FootContacts) Foot = {};
    };
    // The ladder climb loop has authored hand grabs. Walking foley only tracks grounded locomotion.
    if (!FSCFootContact::CanTrack(SeatClip != nullptr, Movement->IsMovingOnGround()) || C->bNoclip ||
        FMath::IsNearlyZero(Movement->GetGravityZ()) || Speed < FMath::Max(D.RelativeSpeed, double(FSCPlayerAnimator::MoveThreshold)))
    {
        ResetContacts();
        if (Logging > 1)
            for (int32 I = 0; I < UE_ARRAY_COUNT(FootContacts); ++I)
            {
                const FVector Local = Leader->GetBoneTransform(FootBones[I], FTransform::Identity).GetLocation();
                LogPose(I, Local.Z, Leader->GetComponentTransform().TransformPosition(Local).Z);
            }
        return;
    }
    bMoving = true;

    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this);
    const float DistanceOverride = CVarFootstepListenerDistance.GetValueOnGameThread();
    const bool bLocalPlayer = C->IsPlayerControlled() && C->IsLocallyControlled();
    const bool bListenerBody = DistanceOverride < 0 && bLocalPlayer;
    auto OutOfRange = [&]
    {
        if (bListenerBody || FootstepRadiusCm < 0) return false;
        const double DistanceSquared = DistanceOverride >= 0 ? FMath::Square(double(DistanceOverride) * 100.) :
            FVector::DistSquared(Audio->ListenerPos, C->GetActorLocation());
        const bool bCulled = DistanceSquared > FMath::Square(FootstepRadiusCm);
        if (bProfile && bCulled) ++FootstepProfile.Culled;
        return bCulled;
    };
    if (!Audio || Audio->bMuted || OutOfRange())
    {
        ResetContacts();
        return;
    }
    const TSharedPtr<FSCAudioScene> Scene = Audio->SceneOf(Kit);
    if (!Scene)
    {
        ResetContacts();
        return;
    }
    if (FootstepRadiusCm < 0) FootstepRadiusCm = AudibleRadiusCm(Scene->Manifest, D);
    if (OutOfRange())
    {
        ResetContacts();
        return;
    }

    FVector Direction = Animator.FootTravelDirection();
    if (Direction.IsNearlyZero())
        Direction = Leader->GetComponentTransform()
            .InverseTransformVectorNoScale(C->GetActorQuat().RotateVector(Input.Velocity)).GetSafeNormal2D();
    for (int32 I = 0; I < UE_ARRAY_COUNT(FootContacts); ++I)
    {
        FSCFootContact& Contact = FootContacts[I];
        const FTransform Local = Leader->GetBoneTransform(FootBones[I], FTransform::Identity);
        const FVector World = Leader->GetComponentTransform().TransformPosition(Local.GetLocation());
        const ESCFootContact Event = Contact.Advance(D, Local, Direction, true);
        if (Logging > 1) LogPose(I, Local.GetLocation().Z, World.Z);
        if (Event == ESCFootContact::None) continue;

        const bool bPlant = Event == ESCFootContact::Plant;
        FHitResult Hit;
        if (bPlant)
        {
            if (bProfile) ++FootstepProfile.Traces;
            Contact.Surface.Reset();
            if (!TraceFoot(*C, Kit, World, D.HeightCm, Hit)) continue;
            Contact.Surface = USCFootSurface::FromHit(Hit, NAME_None);
        }
        if (!Contact.Surface.IsSet()) continue; // the foot has not sampled the floor yet

        FSCAudioPlace Place;
        Place.Label = TEXT("footstep");
        Place.Emitter = FString::Printf(TEXT("footstep/%u/%d"), C->GetUniqueID(), I);
        Place.World = bPlant ? Hit.ImpactPoint : World;
        if (bPlant)
            if (UPrimitiveComponent* Floor = Hit.GetComponent())
            {
                Place.Attach = Floor;
                Place.Offset = Floor->GetComponentTransform().InverseTransformPosition(Place.World);
            }
        Place.Parameters = D.Parameters;
        D.SetPoseParameters(Place.Parameters, bLocalPlayer, Input.bFirstPerson, Input.bCrouched, Input.YawRate);
        if (!D.SpeedParameter.IsEmpty())
            Place.Parameters.Add(D.SpeedParameter, FMath::Clamp(Speed, D.SpeedMin, D.SpeedMax));
        // The walking banks also use the actor's normalized locomotion speed. Their zero-speed gain is silence.
        if (Scene->Manifest.RtpcDefaults.Contains(TEXT("Actor_Speed")) && D.SpeedMax > D.SpeedMin)
        {
            const float Override = CVarFootstepSpeedOverride.GetValueOnGameThread();
            const float ActorSpeed = Override >= 0 ? Override : FMath::Clamp((Speed - D.SpeedMin) / (D.SpeedMax - D.SpeedMin), 0.f, 1.f);
            Place.Parameters.Add(TEXT("Actor_Speed"), ActorSpeed);
        }

        const FString& Footwear = bPlant ? D.Footwear.Down : D.Footwear.Up;
        const FName FloorType = Contact.Surface.GetValue();
        const FName SoundType = D.ResolveSurface(FloorType);
        const FSCFootstepTriggers* Surface = D.Surfaces.Find(SoundType);
        const FString SurfaceTrigger = Surface ? (bPlant ? Surface->Down : Surface->Up) : FString();
        const int32 FootwearPost = Footwear.IsEmpty() ? INDEX_NONE : Audio->Post(*Scene, Footwear, Place);
        const int32 SurfacePost = SurfaceTrigger.IsEmpty() || SurfaceTrigger == Footwear ? INDEX_NONE : Audio->Post(*Scene, SurfaceTrigger, Place);
        if (Logging && (!SurfaceTrigger.IsEmpty() || !Footwear.IsEmpty()))
            UE_LOGF(LogSCFootsteps, Display, "FOOTSTEP t=%.4f foot=%ls kind=%ls surface=%ls trigger=%ls footwear=%ls posted=%d z_cm=%.2f world_z_cm=%.2f actor_speed=%.4f emitter_error_cm=%.2f source_surface=%ls fallback=%d stance=%.0f perspective=%.0f view_yaw_deg_s=%.2f",
                    GetWorld()->GetTimeSeconds(), *D.Bones[I].ToString(), bPlant ? TEXT("land") : TEXT("lift"), *SoundType.ToString(),
                    *SurfaceTrigger, *Footwear, int32(FootwearPost != INDEX_NONE || SurfacePost != INDEX_NONE), Local.GetLocation().Z, World.Z,
                    Place.Parameters.FindRef(TEXT("Actor_Speed")), FVector::Distance(World, Place.World),
                    *FloorType.ToString(), int32(FloorType != SoundType), Place.Parameters.FindRef(TEXT("Actor_Stance")),
                    Place.Parameters.FindRef(TEXT("SC_Local_Perspective")), Place.Parameters.FindRef(D.ViewRotationParameter));
    }
}

void USCPlayerBodyComponent::PlayJumpTakeoff() const
{
    if (Data) PlayJumpSound(Data->Footsteps.JumpTakeoff, Character()->GetActorLocation(), {});
}

void USCPlayerBodyComponent::PlayJumpLanding(const FHitResult& Hit, float Speed) const
{
    if (!Data) return;
    const auto* Landing = Data->Footsteps.JumpLandings.FindByPredicate([Speed](const auto& Row) { return Speed >= Row.MinSpeed; });
    if (Landing) PlayJumpSound(Landing->Sounds, Hit.ImpactPoint, Speed);
}

void USCPlayerBodyComponent::PlayJumpSound(const FSCJumpViewSounds& Sounds, const FVector& Position, TOptional<float> LandingSpeed) const
{
    // The impact can arrive while a jump-off still shows its airborne action.
    if (!Kit || !Leader || (SeatClip && !LandingSpeed)) return;
    const ASCFirstPersonCharacter* C = Character();
    const bool bLocalPlayer = C->IsPlayerControlled() && C->IsLocallyControlled();
    const auto& Sound = bLocalPlayer && !bThirdPerson ? Sounds.FirstPerson : Sounds.ThirdPerson;
    if (Sound.Trigger.IsEmpty()) return;
    USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this);
    const TSharedPtr<FSCAudioScene> Scene = Audio ? Audio->SceneOf(Kit) : nullptr;
    if (!Scene || Audio->bMuted) return;
    FSCAudioPlace Place;
    const FSCFootstepDefinition& D = Data->Footsteps;
    Place.World = Position;
    Place.Label = LandingSpeed ? TEXT("jump landing") : TEXT("jump takeoff");
    D.SetPoseParameters(Place.Parameters, bLocalPlayer, !bThirdPerson, C->bIsCrouched, LookRate.X);
    if (LandingSpeed && Scene->Manifest.RtpcDefaults.Contains(TEXT("Actor_Landing_Speed")))
        Place.Parameters.Add(TEXT("Actor_Landing_Speed"), LandingSpeed.GetValue());
    if (Leader->DoesSocketExist(Sound.Bone))
    {
        Place.Attach = Leader;
        Place.Socket = Sound.Bone;
    }
    const int32 Posted = Audio->Post(*Scene, Sound.Trigger, Place);
    if (CVarFootstepLog.GetValueOnGameThread())
        UE_LOGF(LogSCFootsteps, Display, "%ls t=%.4f speed_mps=%.3f trigger=%ls posted=%d stance=%.0f perspective=%.0f view_yaw_deg_s=%.2f",
                LandingSpeed ? TEXT("JUMP_LAND") : TEXT("JUMP_TAKEOFF"), GetWorld()->GetTimeSeconds(),
                LandingSpeed.Get(0.f), *Sound.Trigger, int32(Posted != INDEX_NONE),
                Place.Parameters.FindRef(TEXT("Actor_Stance")), Place.Parameters.FindRef(TEXT("SC_Local_Perspective")),
                Place.Parameters.FindRef(D.ViewRotationParameter));
}
