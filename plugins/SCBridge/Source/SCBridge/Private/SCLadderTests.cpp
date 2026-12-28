// Ladder travel, pose selection and obstructions in a synthetic world.
#if WITH_DEV_AUTOMATION_TESTS
#include "SCLadderRuntime.h"
#include "SCFirstPersonCharacter.h"
#include "SCPlayerBody.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "Animation/Skeleton.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonSerializer.h"

struct FSCLadderTestFixture
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    ASCFirstPersonCharacter* Player = World->SpawnActor<ASCFirstPersonCharacter>();
    FSCLadderAnchor& Ladder = Ship->LadderAnchors.AddDefaulted_GetRef();
    FSCLadderRuntime& Runtime = *NewRuntime();
    double HalfHeight = Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();

    FSCLadderRuntime* NewRuntime()
    {
        Player->Ladder = MakePimpl<FSCLadderRuntime>();
        return &*Player->Ladder;
    }

    ~FSCLadderTestFixture() { World->DestroyWorld(false); }

    bool Setup(FString& Error)
    {
        Block(FVector(0, 0, -20), FVector(550, 550, 20));
        Player->Vehicle = Ship;
        World->SpawnActor<APlayerController>()->Possess(Player);
        auto* Anchor = NewObject<USceneComponent>(Ship);
        Anchor->SetupAttachment(Ship->GetRootComponent());
        Anchor->RegisterComponent();
        Ladder.Anchor = Anchor;
        Ladder.EntityId = TEXT("fixture");
        auto& D = Ladder.Data;
        D.Height = 8.f;
        D.HorizontalOffset = .42f;
        D.TravelInRungs = 4;
        D.SpeedUpDown = FVector2D(8, 8);
        D.Acceleration = D.InertiaDecay = 120.f;
        D.Bottom.WalkRunRadius = FVector2D(1, 1);
        D.MountBottom = D.StopBottom = .6f;
        D.HorizontalView = 80;
        D.UpView = 70;
        D.DownView = 55;
        D.LookReturnAngle = 9;
        D.LookReturnSpeed = 110;
        D.SettleSpeed = 7;
        D.bSlideable = true;
        D.bIgnoreStaticCollision = true;
        D.SlideFriction = .12f;
        D.SlideMinGravity = 2.4f;
        D.SlideMaxSpeed = 18;
        D.MiddleForward = 1.15f;
        D.JumpForward = FVector2D(1.3, 3.2);
        D.JumpUp = FVector2D(1.4, 2.7);
        D.JumpPitchCutoff = 38;
        D.JumpYawCutoff = 74;
        D.Bottom.RemountDelay = D.Top.RemountDelay = .9f;

        auto* Kit = World->SpawnActor<ASCVehicle>();
        auto* Rig = NewObject<USCRigComponent>(Kit);
        auto* Skeleton = NewObject<USkeleton>(Rig);
        auto* Mesh = NewObject<USkeletalMesh>(Rig);
        const FQuat Facing = FRotator(-90, 0, 0).Quaternion();
        FReferenceSkeleton Ref;
        {
            FReferenceSkeletonModifier Modify(Ref, Skeleton);
            Modify.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform(Facing));
            Modify.Add(FMeshBoneInfo(TEXT("Eye"), TEXT("Eye"), 0), FTransform(Facing.UnrotateVector(FVector(0, 0, 160))));
            Modify.Add(FMeshBoneInfo(TEXT("Hand"), TEXT("Hand"), 0), FTransform(Facing.UnrotateVector(FVector(38, 17, 138))));
        }
        Mesh->SetRefSkeleton(Ref);
        Mesh->SetSkeleton(Skeleton);
        Rig->SetupAttachment(Kit->GetRootComponent());
        Rig->SetSkeletalMeshAsset(Mesh);
        Rig->RegisterComponent();
        Kit->Rigs.Add(Rig);

        auto Data = MakeShared<FSCPlayerKit>();
        Data->CameraBone = TEXT("Eye");
        Data->RootMotionBone = TEXT("Root");
        Data->PoseRig.DirectionJoint = Data->CameraBone;
        Data->PoseRig.HeadJoints = 1;
        auto Clips = MakeShared<FSCPlayerClipMap>();
        for (const bool bFP : {false, true})
        {
            FSCMotionState& State = Data->States.AddDefaulted_GetRef();
            State.bFirstPerson = bFP;
            State.Stance = FSCPlayerAnimator::StandTag;
            FSCMotionFragment& Idle = State.Fragments.AddDefaulted_GetRef();
            Idle.Fragment = FSCPlayerAnimator::IdleFragment;
            Idle.Layers.AddDefaulted_GetRef().Clip = TEXT("climb");
        }
        auto Action = [&](FName Name, float Z, float Speed = 1.f)
        {
            auto Clip = MakeShared<FSCPlayerClip>();
            Clip->Name = Name;
            Clip->Frames = 15.f;
            Clip->Duration = .5f;
            auto& Track = Clip->Tracks.AddDefaulted_GetRef();
            Track.Bone = 0;
            Track.Pos = {FVector3f::ZeroVector, FVector3f(0, 0, Z)};
            Track.PosTimes = {0, 15};
            Clips->Add(Name, Clip);
            D.Actions.Add(Name, {Name, Speed, 0, 0});
            return Clip;
        };
        // A clip whose first half rises much less than its second half.
        auto Climb = Action(TEXT("climb"), 120, 0);
        Climb->Tracks[0].Pos.Insert(FVector3f(0, 0, 20), 1);
        Climb->Tracks[0].PosTimes.Insert(7.5f, 1);
        auto BottomMount = Action(TEXT("mount_bottom"), 60);
        BottomMount->Tracks[0].Pos.Insert(FVector3f(0, 0, -6.f), 1);
        BottomMount->Tracks[0].PosTimes.Insert(3.f, 1);
        auto TopMount = Action(TEXT("mount_top"), -180);
        TopMount->Tracks[0].Pos[1].X = 120.f;
        TopMount->Tracks[0].Rot = {FQuat4f(Facing), FQuat4f(FRotator(0, 180, 0).Quaternion() * Facing)};
        TopMount->Tracks[0].RotTimes = {0, 15};
        Action(TEXT("dismount_bottom"), -60);
        const FVector3f ExitTravel[] = {FVector3f(-145, 0, 0), FVector3f(0, -145, 0), FVector3f(0, 145, 0)};
        const TCHAR* ExitNames[][2] = {
            {TEXT("dismount_back_left"), TEXT("dismount_back_right")},
            {TEXT("dismount_left_left"), TEXT("dismount_left_right")},
            {TEXT("dismount_right_left"), TEXT("dismount_right_right")}
        };
        for (int32 Side = 0; Side < UE_ARRAY_COUNT(ExitTravel); ++Side)
            for (const TCHAR* Name : ExitNames[Side])
            {
                auto Exit = Action(FName(Name), 210);
                Exit->Tracks[0].Pos[1] += ExitTravel[Side];
                Exit->Tracks[0].Pos.Insert(ExitTravel[Side] * .8f + FVector3f(0, 0, 60), 1);
                Exit->Tracks[0].PosTimes.Insert(7.5f, 1);
            }
        Action(TEXT("mount_jump_left"), 0);
        Action(TEXT("mount_jump_right"), 0);
        Action(TEXT("mount_fall_left"), 0);
        Action(TEXT("mount_fall_right"), 0);
        for (const FName Name : {FName(TEXT("mount_front_left")), FName(TEXT("mount_front_right"))})
        {
            auto StepOff = Action(Name, -60);
            StepOff->Tracks[0].Pos[1].X = 66.f;
            StepOff->Tracks[0].Pos.Insert(FVector3f(66, 0, 0), 1);
            StepOff->Tracks[0].PosTimes.Insert(7.5f, 1);
        }
        Action(TEXT("mount_left_left"), 0);
        Action(TEXT("mount_left_right"), 0);
        Action(TEXT("mount_right_left"), 0);
        Action(TEXT("mount_right_right"), 0);
        Action(TEXT("slide_enter_left"), 0);
        Action(TEXT("slide_enter_right"), 0);
        Action(TEXT("slide_loop"), 0);
        Action(TEXT("slide_stop_left"), 0);
        Action(TEXT("slide_stop_right"), 0);
        Action(TEXT("slide_dismount"), -60);
        for (const FName Name : {FName(TEXT("look_left")), FName(TEXT("look_right"))})
        {
            auto Look = Action(Name, 0);
            for (int32 Key = 0; Key < 5; ++Key)
            {
                Look->Tracks[0].RotTimes.Add(Key * 3.75f);
                Look->Tracks[0].Rot.Add(FQuat4f(FRotator(0, 180 - Key * 90, 0).Quaternion() * Facing));
            }
        }
        Action(TEXT("jump_launch"), 0);
        Action(TEXT("jump_fall"), 0);
        D.Actions.FindChecked(TEXT("jump_fall")).bLoop = true;
        if (!Player->Body->Attach(Kit, Data, Clips, Error)) return false;
        Runtime.Kit = Kit;
        Runtime.Clips = *Clips;
        return true;
    }

    void Place(double X, double FeetZ, EMovementMode Mode, double Y = 0)
    {
        Player->SetActorLocation(FVector(X, Y, FeetZ + HalfHeight), false, nullptr, ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(Mode);
    }

    void Step(int32 Frames)
    {
        for (int32 I = 0; I < Frames; ++I) Runtime.Tick(*Player, 1.f / 60);
    }

    bool MountBottom(bool bClimb = true)
    {
        Place(-75, 0, MOVE_Walking);
        if (!Runtime.Interact(*Player)) return false;
        Step(35);
        if (bClimb)
        {
            Player->SetMoveInput(FVector(1, 0, 0));
            Step(60);
            Player->SetMoveInput(FVector::ZeroVector);
            Step(10);
        }
        return Runtime.State().Contains(TEXT("state=climb"));
    }

    void BuildTopDeck(bool bHatch)
    {
        Ladder.Data.Top.WalkRunRadius = FVector2D(1.3, 1.3);
        Ladder.Data.Top.FacingAngle = 50.f;
        // The hole is open on +X. An underside wall blocks the opposite line.
        Block(FVector(-147, 0, 782), FVector(103, 250, 18));
        Block(FVector(171, 0, 782), FVector(77, 250, 18));
        Block(FVector(25, 162, 782), FVector(69, 88, 18));
        Block(FVector(25, -162, 782), FVector(69, 88, 18));
        Block(FVector(-50, 0, 675), FVector(15, 60, 75));
        if (bHatch) Block(FVector(25, 0, 785), FVector(69, 74, 3));
    }

    double CycleCm() const { return Runtime.Cycle; }

    bool PoseFollowsRise() const
    {
        const auto& Clip = *Runtime.Clips.FindChecked(TEXT("climb"));
        const double Sample = Runtime.ClimbSample(Clip);
        const double Rise = Runtime.RootMotion(*Player, Clip, float(Sample)).GetLocation().Z;
        const double FullRise = Runtime.RootMotion(*Player, Clip, Clip.Duration).GetLocation().Z;
        return FMath::IsNearlyEqual(Rise * Runtime.Cycle / FullRise, double(FMath::Fmod(Runtime.Height, Runtime.Cycle)), 0.1);
    }

    UBoxComponent* Block(FVector At, FVector Extent)
    {
        auto* Box = NewObject<UBoxComponent>(World->SpawnActor<AActor>());
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetWorldLocation(At);
        Box->RegisterComponentWithWorld(World);
        return Box;
    }
};

namespace
{
constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

bool RunTopMount(FAutomationTestBase& Test, bool bHatch)
{
    for (const bool bAutomatic : {false, true})
    {
        FSCLadderTestFixture F;
        FString Error;
        if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
        F.BuildTopDeck(bHatch);
        F.Ladder.Data.bAutoMount = true;
        F.Place(-88, 802.5, MOVE_Walking);
        const FVector Standing = F.Player->GetActorLocation();
        if (!bAutomatic)
        {
            Test.TestEqual(TEXT("Climb is offered only for an open shaft"), F.Runtime.CanMount(*F.Player), !bHatch);
            Test.TestEqual(TEXT("manual top entry requires a clear shaft"), F.Runtime.Interact(*F.Player), !bHatch);
        }
        else
        {
            F.Player->SetMoveInput(FVector(1, 0, 0));
            F.Step(1);
            Test.TestEqual(TEXT("automatic top entry requires a clear shaft"), F.Runtime.OwnsMovement(), !bHatch);
            F.Player->SetMoveInput(FVector::ZeroVector);
        }
        if (bHatch)
        {
            Test.TestTrue(TEXT("closed hatch keeps the player on the deck"), F.Player->GetActorLocation().Equals(Standing));
            continue;
        }
        Test.TestTrue(TEXT("top entry starts its clip"), F.Runtime.State().Contains(TEXT("state=mount_top")));
        F.Step(35);
        Test.TestTrue(TEXT("top entry reaches climb below the deck"), F.Runtime.State().Contains(TEXT("state=climb")));
        Test.TestTrue(TEXT("the turn puts the body on the open face"), F.Player->GetActorLocation().X > 0 && F.Player->GetActorForwardVector().X < 0);
        const double Before = F.Player->GetActorLocation().Z;
        F.Player->SetMoveInput(FVector(-1, 0, 0));
        F.Step(12);
        Test.TestTrue(TEXT("the player can climb down after attaching"), F.Player->GetActorLocation().Z < Before);
    }
    return !Test.HasAnyErrors();
}

bool RunTopDismount(FAutomationTestBase& Test, int32 Direction, bool bHatch, bool bCloseDuringExit = false)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildTopDeck(bHatch);
    F.Ladder.Data.TopExits[Direction] = 1;
    F.Ladder.Data.StopTop[Direction] = 2.f;
    F.Place(85, 0, MOVE_Walking);
    F.Player->SetVehicleRelativeView(180, 0);
    if (!Test.TestTrue(TEXT("attaches from the bottom"), F.Runtime.Interact(*F.Player))) return false;
    F.Step(35);
    F.Player->SetMoveInput(FVector(1, 0, 0));
    F.Step(149);
    const TCHAR* ExitStates[] = {TEXT("state=dismount_back"), TEXT("state=dismount_left"), TEXT("state=dismount_right")};
    Test.TestEqual(TEXT("authored exit starts only with the shaft open"), F.Runtime.State().Contains(ExitStates[Direction]), !bHatch);
    if (bCloseDuringExit) F.Block(FVector(25, 0, 785), FVector(69, 74, 3));
    F.Step(60);
    if (bHatch)
    {
        Test.TestTrue(TEXT("blocked exit leaves the player attached"), F.Runtime.OwnsMovement());
        F.Runtime.Interact(*F.Player);
        Test.TestNearlyEqual(TEXT("return after a blocked ascent uses the standing approach"), F.Player->GetActorLocation().X, 85.0, .1);
    }
    else if (bCloseDuringExit)
    {
        Test.TestFalse(TEXT("closing the hatch interrupts the top exit"), F.Runtime.OwnsMovement());
        Test.TestNearlyEqual(TEXT("the interruption returns to the standing approach"), F.Player->GetActorLocation().X, 85.0, .1);
    }
    else
    {
        Test.TestFalse(TEXT("top exit returns movement to walking"), F.Runtime.OwnsMovement());
        const FVector At = F.Player->GetActorLocation();
        Test.TestTrue(TEXT("the player stands on the upper deck"), At.Z - F.HalfHeight >= 800.0 && At.Z - F.HalfHeight <= 803.0);
        const double Side[] = {At.X, At.Y, -At.Y};
        Test.TestTrue(TEXT("the player stands on the authored side"), Side[Direction] > 94.0);
    }
    return !Test.HasAnyErrors();
}

enum class EAirRelease { Rise, Fall, Proxy, Cage, Blocked };

bool RunAirRelease(FAutomationTestBase& Test, EAirRelease Case)
{
    const bool bRise = Case == EAirRelease::Rise;
    const bool bCage = Case == EAirRelease::Cage;
    const bool bProxy = bCage || Case == EAirRelease::Proxy;
    FSCLadderTestFixture F;
    FString Error;
    if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    const double ProxyWidth = bCage ? 22. : 15.;
    if (bProxy) F.Ladder.Geometry = F.Block(FVector(0, 0, 630), FVector(ProxyWidth, 60, 200));
    F.Place(bCage ? -98 : -120, 515, MOVE_Falling);
    F.Player->GetCharacterMovement()->Velocity.Z = bRise ? 65.f : -65.f;
    const TCHAR* Entry = bRise ? TEXT("state=mount_jump") : TEXT("state=mount_fall");
    if (!Test.TestTrue(TEXT("airborne entry starts"), F.Runtime.Interact(*F.Player) && F.Runtime.State().Contains(Entry))) return false;
    F.Step(35);
    if (!Test.TestTrue(TEXT("airborne entry settles on the ladder"), F.Runtime.State().Contains(TEXT("state=climb")))) return false;
    const FVector Contact = F.Player->GetActorLocation();
    if (bCage) F.Block(FVector(-78, 0, 717), FVector(8, 60, 5));
    if (Case == EAirRelease::Blocked) F.Block(FVector(-64, 0, 620), FVector(4, 90, 110));
    F.Player->HandleAction(ESCFirstPersonAction::Interact, true);
    if (Case == EAirRelease::Blocked)
    {
        Test.TestTrue(TEXT("E keeps the player on the ladder when there is no clear release"), F.Runtime.OwnsMovement());
        Test.TestTrue(TEXT("E does not move the player into the wall or to spawn"), F.Player->GetActorLocation().Equals(Contact));
        return !Test.HasAnyErrors();
    }
    Test.TestFalse(TEXT("E releases the ladder"), F.Runtime.OwnsMovement());
    Test.TestTrue(TEXT("character movement owns the fall"), F.Player->GetCharacterMovement()->IsFalling());
    const FVector Released = F.Player->GetActorLocation();
    const double ClearX = -ProxyWidth - F.Player->GetCapsuleComponent()->GetScaledCapsuleRadius();
    if (bCage)
    {
        Test.TestNearlyEqual(TEXT("release clears the proxy along the incoming path"), Released.X, ClearX, 1.0);
        Test.TestTrue(TEXT("release uses the nearby opening below the cage"), Released.Z < Contact.Z && Released.Z > Contact.Z - 25.0);
    }
    else if (bProxy)
        Test.TestTrue(TEXT("release clears only the ladder proxy"), Released.Equals(FVector(ClearX, Contact.Y, Contact.Z), 1.0));
    else
        Test.TestTrue(TEXT("E releases at the contact without teleporting"), Released.Equals(Contact));
    Test.TestTrue(TEXT("collision is restored"), F.Player->GetCapsuleComponent()->IsCollisionEnabled());
    return !Test.HasAnyErrors();
}

bool RunGroundReleaseAfterHostDestruction(FAutomationTestBase& Test)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    if (!Test.TestTrue(TEXT("ground entry settles on the ladder"), F.MountBottom())) return false;
    F.Ship->AddActorWorldOffset(FVector(220, 0, 0));
    F.Step(1);
    F.Ship->Destroy();
    F.Step(1);
    Test.TestFalse(TEXT("host destruction releases the ladder"), F.Runtime.OwnsMovement());
    const FVector At = F.Player->GetActorLocation();
    Test.TestNearlyEqual(TEXT("ground entry returns to the last carried approach"), At.X, 145.0, .1);
    Test.TestNearlyEqual(TEXT("the approach remains centred"), At.Y, 0.0, .1);
    Test.TestTrue(TEXT("the player stands on the lower deck"), At.Z - F.HalfHeight >= 0.0 && At.Z - F.HalfHeight <= 3.0);
    Test.TestTrue(TEXT("ground entry restores walking"), F.Player->GetCharacterMovement()->IsMovingOnGround());
    return !Test.HasAnyErrors();
}

bool ReadDefaultMidEntry(FAutomationTestBase& Test, FSCLadderMidEntry& Entry)
{
    const FString Json = TEXT(R"({
        "ladder": {
            "definition": {
                "height":8,
                "autoMountableRadiusParametersAtTop":{"radiusWhenWalking":1,"radiusWhenRunning":1,"radiusOffset":0},
                "autoMountableRadiusParametersAtBottom":{"radiusWhenWalking":1,"radiusWhenRunning":1,"radiusOffset":0},
                "approachAngleAtTop":60,"facingAngleAtTop":45,"remountDelayAtTop":1,
                "approachAngleAtBottom":60,"facingAngleAtBottom":45,"remountDelayAtBottom":1,
                "midAccessPoints":[{
                    "rungNumber":12,
                    "directionIncludesFront":true,
                    "frontEntryParams":{"autoMountRadius":0,"autoMountRadiusOffset":0,"approachAngle":0,"facingAngle":0},
                    "directionIncludesRight":true,
                    "rightEntryParams":{"autoMountRadius":1.5,"autoMountRadiusOffset":0.2,"approachAngle":25,"facingAngle":30}
                }]
            },
            "motion": {
                "config":{
                    "horizontalViewLimit":80,"verticalUpViewLimit":70,
                    "animationParams":{"playerHorizontalOffset":0.42,"animationOffsets":[{
                        "animationTravelDistance":4,"mountClimbDistanceFromBottom":0.6,"stopClimbDistanceFromBottom":0.6,
                        "stopClimbDistanceFromTopBack":2,"stopClimbDistanceFromTopLeft":2,"stopClimbDistanceFromTopRight":2
                    }]},
                    "movementParams":{"movementSpeedUpwards":8,"movementSpeedDownwards":8,
                        "movementAcceleration":120,"movementInertiaDecayRate":120}
                },
                "actions":[
                    {"state":"mount_bottom","layers":[{"animation":"mount_bottom","speed":1,"blend_in":0}]},
                    {"state":"mount_top","layers":[{"animation":"mount_top","speed":1,"blend_in":0}]},
                    {"state":"climb","layers":[{"animation":"climb","speed":0,"blend_in":0}]},
                    {"state":"dismount_bottom","layers":[{"animation":"dismount_bottom","speed":1,"blend_in":0}]}
                ]
            }
        }
    })");
    TSharedPtr<FJsonObject> Placement;
    if (!Test.TestTrue(TEXT("middle-access fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Placement)))
        return false;
    const auto Data = FSCLadderDefinition::Read(*Placement);
    if (!Test.TestTrue(TEXT("the reader keeps both enabled entries"), Data.IsSet() && Data->MidEntries.Num() == 2))
        return false;

    Entry = Data->MidEntries[0];
    Test.TestEqual(TEXT("zero radius selects one metre"), Entry.Radius, 1.f);
    Test.TestEqual(TEXT("zero approach angle selects 60 degrees"), Entry.ApproachAngle, 60.f);
    Test.TestEqual(TEXT("zero facing angle selects 45 degrees"), Entry.FacingAngle, 45.f);
    Test.TestEqual(TEXT("zero offset stays zero"), Entry.RadiusOffset, 0.f);
    const FSCLadderMidEntry& Right = Data->MidEntries[1];
    Test.TestEqual(TEXT("authored radius stays set"), Right.Radius, 1.5f);
    Test.TestEqual(TEXT("authored approach angle stays set"), Right.ApproachAngle, 25.f);
    Test.TestEqual(TEXT("authored facing angle stays set"), Right.FacingAngle, 30.f);
    return !Test.HasAnyErrors();
}

bool RunGroundMount(FAutomationTestBase& Test, FName Side, double Y, bool bDefaults = false)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    FSCLadderMidEntry Entry{Side, 12, 1.25f, Y == 0 ? .25f : .43f, 60.f, 45.f};
    if (bDefaults && !ReadDefaultMidEntry(Test, Entry)) return false;
    F.Ladder.Data.MidEntries.Add(Entry);
    F.Ladder.Data.bAutoMount = true;

    F.Block(FVector(150, 0, 340), FVector(70, 120, 20));
    F.Block(FVector(-150, 0, 340), FVector(70, 120, 20));
    F.Block(FVector(-42, 0, 440), FVector(8, 120, 125));
    if (Side == TEXT("Front"))
    {
        F.Place(-88, 360, MOVE_Walking);
        Test.TestFalse(TEXT("the approach behind the ladder is refused"), F.Runtime.CanMount(*F.Player));
    }

    F.Place(88, 360, MOVE_Walking, Y);
    F.Player->SetVehicleRelativeView(FVector(-88, -Y, 0).Rotation().Yaw, 0);
    F.Player->SetMoveInput(FVector(1, 0, 0));
    F.Step(1);
    F.Player->SetMoveInput(FVector::ZeroVector);
    const FString Action = TEXT("state=mount_") + Side.ToString().ToLower() + TEXT("_");
    if (!Test.TestTrue(TEXT("walking starts the authored middle-entry clip"), F.Runtime.State().Contains(Action))) return false;
    F.Step(35);
    Test.TestTrue(TEXT("the mount hands over to climb"), F.Runtime.State().Contains(TEXT("state=climb")));
    Test.TestNearlyEqual(TEXT("the body is on the free face"), F.Player->GetActorLocation().X, 42.0, .1);
    Test.TestTrue(TEXT("the body faces the rungs"), F.Player->GetActorForwardVector().X < 0);
    if (Side == TEXT("Front"))
        Test.TestNearlyEqual(TEXT("the step off the deck settles on the lower rung"),
            F.Player->GetActorLocation().Z - F.HalfHeight, 300.0, .1);
    return !Test.HasAnyErrors();
}

enum class ECase { Slide, SlideBlocked, Jump, JumpBlocked, Look, LookAtBottom, AirMount, AirMountReverse, MountBlocked, RungProfile, MovingAndFolding };

bool RunMove(FAutomationTestBase& Test, ECase Case)
{
    FSCLadderTestFixture F;
    FString Error;
    const bool bReady = F.Setup(Error);
    if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, bReady)) return false;
    if (Case == ECase::AirMount || Case == ECase::AirMountReverse || Case == ECase::MountBlocked)
    {
        const bool bBlocked = Case == ECase::MountBlocked;
        const bool bReverse = Case == ECase::AirMountReverse;
        F.Place(bReverse ? 135 : -135, 340, MOVE_Falling);
        if (bReverse) F.Player->SetVehicleRelativeView(180, 0);
        if (bBlocked) F.Block(FVector(-88, 0, 440), FVector(4, 90, 110));
        Test.TestEqual(TEXT("middle approach accepts only a clear path"), F.Runtime.Interact(*F.Player), !bBlocked);
        if (!bBlocked)
        {
            Test.TestTrue(TEXT("middle get-on fragment"), F.Runtime.State().Contains(TEXT("state=mount_fall")));
            F.Step(35);
            Test.TestTrue(TEXT("middle mount hands over to climb"), F.Runtime.State().Contains(TEXT("state=climb")));
            Test.TestEqual(TEXT("middle mount faces the rung from the approach side"), F.Player->GetActorForwardVector().X < 0, bReverse);
        }
        return !Test.HasAnyErrors();
    }

    if (Case == ECase::RungProfile) F.Ladder.Rungs = {29.25f, -4.25f};
    const bool bLookAtBottom = Case == ECase::LookAtBottom;
    if (bLookAtBottom) F.Ladder.Rungs = {29.99f, -3.f};
    if (!Test.TestTrue(TEXT("climbing from the bottom"), F.MountBottom(!bLookAtBottom))) return false;
    Test.TestTrue(TEXT("climb pose follows the clip's root rise"), F.PoseFollowsRise());
    const FVector Before = F.Player->GetActorLocation();
    if (Case == ECase::RungProfile)
    {
        const double Pitch = F.Ladder.Rungs.Pitch;
        const double Origin = F.Ladder.Rungs.TopOffset;
        Test.TestNearlyEqual(TEXT("the climb advances in the measured rung spacing"), F.CycleCm(), Pitch * F.Ladder.Data.TravelInRungs);
        Test.TestNearlyEqual(TEXT("the body keeps the authored horizontal offset"), Before.X, -42., .01);
        Test.TestNearlyEqual(TEXT("the body settles at the rung profile's height"), Before.Z - F.HalfHeight,
            FMath::GridSnap(Before.Z - F.HalfHeight - Origin, Pitch * 2) + Origin, .1);
    }
    else if (Case == ECase::Slide || Case == ECase::SlideBlocked)
    {
        const bool bBlocked = Case == ECase::SlideBlocked;
        if (bBlocked) F.Block(FVector(-42, 0, Before.Z - F.HalfHeight - 33), FVector(80, 80, 4));
        F.Player->HoldMoveInput(FVector(-1, 0, 0), 2.f, true);
        F.Step(20);
        Test.TestTrue(TEXT("slide plays its authored entry or loop"), F.Runtime.State().Contains(TEXT("state=slide")));
        F.Step(180);
        if (bBlocked)
            Test.TestTrue(TEXT("capsule stays above the hatch"), F.Runtime.OwnsMovement() && F.Player->GetActorLocation().Z > Before.Z - 38);
        else
            Test.TestFalse(TEXT("bottom slide exits onto the floor"), F.Runtime.OwnsMovement());
    }
    else if (Case == ECase::Jump || Case == ECase::JumpBlocked)
    {
        const bool bBlocked = Case == ECase::JumpBlocked;
        if (bBlocked) F.Block(Before - FVector(70, 0, 0), FVector(3, 100, 150));
        F.Player->HandleAction(ESCFirstPersonAction::Up, true);
        auto* Move = F.Player->GetCharacterMovement();
        Test.TestEqual(TEXT("jump only releases onto a clear path"), Move->IsFalling(), !bBlocked);
        if (!bBlocked)
        {
            Test.TestTrue(TEXT("movement owns an outward, upward launch"), Move->Velocity.X < 0 && Move->Velocity.Z > 0);
            Test.TestTrue(TEXT("authored launch pose"), F.Runtime.State().Contains(TEXT("airborne_clip=jump_launch")));
            F.Step(35);
            Test.TestTrue(TEXT("fall loop plays with movement released"), !F.Runtime.OwnsMovement() &&
                F.Runtime.State().Contains(TEXT("airborne_clip=jump_fall")));
        }
    }
    else if (Case == ECase::Look || bLookAtBottom)
    {
        F.Player->Body->Step(0);
        const auto& Animator = F.Player->Body->GetAnimator();
        const int32 Hand = Animator.Bone(TEXT("Hand"));
        const int32 Eye = Animator.Bone(TEXT("Eye"));
        const FTransform Contact = Animator.ComponentSpace(Hand);
        const FVector Ahead = Animator.ComponentSpace(Eye).GetRotation().RotateVector(FVector::UpVector);
        F.Runtime.ApplyLook(*F.Player, FVector2D(700, 0));
        F.Step(35);
        Test.TestTrue(TEXT("stationary look samples the authored pose"), F.Runtime.State().Contains(TEXT("state=look")));
        Test.TestNearlyEqual(TEXT("look clamps to the record"), F.Player->GetControlRotation().Yaw, 80.0);
        Test.TestTrue(TEXT("look keeps the capsule on the same rung"), F.Player->GetActorLocation().Equals(Before));
        F.Player->Body->Step(0);
        Test.TestTrue(TEXT("look retains the climb hand pose"), Animator.ComponentSpace(Hand).Equals(Contact));
        const FVector Look = Animator.ComponentSpace(Eye).GetRotation().RotateVector(FVector::UpVector);
        Test.TestTrue(TEXT("the head turns to the side the player is looking"),
            FVector::CrossProduct(Ahead, Look).Z > FMath::Sin(FMath::DegreesToRadians(60.0)));
        F.Player->SetMoveInput(FVector(1, 0, 0));
        F.Step(80);
        Test.TestTrue(TEXT("climb resumes after looking back"), F.Player->GetActorLocation().Z > Before.Z);
    }
    else
    {
        F.Ship->AddActorWorldOffset(FVector(150, 0, 40));
        F.Step(1);
        Test.TestTrue(TEXT("ship carries an attached climber"), F.Player->GetActorLocation().Equals(Before + FVector(150, 0, 40)));
        F.Ladder.Anchor->SetRelativeRotation(FRotator(45, 0, 0));
        F.Step(1);
        Test.TestFalse(TEXT("folding ladder releases movement"), F.Runtime.OwnsMovement());
        Test.TestTrue(TEXT("folding ladder restores capsule collision"), F.Player->GetCapsuleComponent()->IsCollisionEnabled());
        Test.TestNearlyEqual(TEXT("folding returns a ground mount to the carried approach"), F.Player->GetActorLocation().X, 75., .1);
        Test.TestTrue(TEXT("ground mount recovery stands"), F.Player->GetCharacterMovement()->IsMovingOnGround());
    }
    return !Test.HasAnyErrors();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopMountTest, "SCBridge.Ladder.Moves.TopMount", Flags)
bool FSCLadderTopMountTest::RunTest(const FString&) { return RunTopMount(*this, false); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopMountBlockedTest, "SCBridge.Ladder.Moves.TopMountBlocked", Flags)
bool FSCLadderTopMountBlockedTest::RunTest(const FString&) { return RunTopMount(*this, true); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopExitBackTest, "SCBridge.Ladder.Moves.TopExit.Back", Flags)
bool FSCLadderTopExitBackTest::RunTest(const FString&) { return RunTopDismount(*this, 0, false); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopExitLeftTest, "SCBridge.Ladder.Moves.TopExit.Left", Flags)
bool FSCLadderTopExitLeftTest::RunTest(const FString&) { return RunTopDismount(*this, 1, false); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopExitRightTest, "SCBridge.Ladder.Moves.TopExit.Right", Flags)
bool FSCLadderTopExitRightTest::RunTest(const FString&) { return RunTopDismount(*this, 2, false); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopExitBlockedTest, "SCBridge.Ladder.Moves.TopExit.Blocked", Flags)
bool FSCLadderTopExitBlockedTest::RunTest(const FString&) { return RunTopDismount(*this, 2, true); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopExitHatchClosesTest, "SCBridge.Ladder.Moves.TopExit.HatchCloses", Flags)
bool FSCLadderTopExitHatchClosesTest::RunTest(const FString&) { return RunTopDismount(*this, 2, false, true); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderGroundReleaseAfterHostDestructionTest, "SCBridge.Ladder.Moves.GroundReleaseAfterHostDestruction", Flags)
bool FSCLadderGroundReleaseAfterHostDestructionTest::RunTest(const FString&) { return RunGroundReleaseAfterHostDestruction(*this); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderSlideTest, "SCBridge.Ladder.Moves.Slide", Flags)
bool FSCLadderSlideTest::RunTest(const FString&) { return RunMove(*this, ECase::Slide); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderSlideBlockedTest, "SCBridge.Ladder.Moves.SlideBlocked", Flags)
bool FSCLadderSlideBlockedTest::RunTest(const FString&) { return RunMove(*this, ECase::SlideBlocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderJumpTest, "SCBridge.Ladder.Moves.Jump", Flags)
bool FSCLadderJumpTest::RunTest(const FString&) { return RunMove(*this, ECase::Jump); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderJumpBlockedTest, "SCBridge.Ladder.Moves.JumpBlocked", Flags)
bool FSCLadderJumpBlockedTest::RunTest(const FString&) { return RunMove(*this, ECase::JumpBlocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderLookTest, "SCBridge.Ladder.Moves.Look", Flags)
bool FSCLadderLookTest::RunTest(const FString&) { return RunMove(*this, ECase::Look); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderLookAtBottomTest, "SCBridge.Ladder.Moves.LookAtBottom", Flags)
bool FSCLadderLookAtBottomTest::RunTest(const FString&) { return RunMove(*this, ECase::LookAtBottom); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderAirMountTest, "SCBridge.Ladder.Moves.AirMount", Flags)
bool FSCLadderAirMountTest::RunTest(const FString&) { return RunMove(*this, ECase::AirMount); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderAirMountReverseTest, "SCBridge.Ladder.Moves.AirMountReverse", Flags)
bool FSCLadderAirMountReverseTest::RunTest(const FString&) { return RunMove(*this, ECase::AirMountReverse); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderJumpCatchReleaseTest, "SCBridge.Ladder.Moves.JumpCatchRelease", Flags)
bool FSCLadderJumpCatchReleaseTest::RunTest(const FString&) { return RunAirRelease(*this, EAirRelease::Rise); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderFallCatchReleaseTest, "SCBridge.Ladder.Moves.FallCatchRelease", Flags)
bool FSCLadderFallCatchReleaseTest::RunTest(const FString&) { return RunAirRelease(*this, EAirRelease::Fall); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderCatchReleaseAgainstProxyTest, "SCBridge.Ladder.Moves.CatchReleaseAgainstProxy", Flags)
bool FSCLadderCatchReleaseAgainstProxyTest::RunTest(const FString&) { return RunAirRelease(*this, EAirRelease::Proxy); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderCatchReleaseInCageTest, "SCBridge.Ladder.Moves.CatchReleaseInCage", Flags)
bool FSCLadderCatchReleaseInCageTest::RunTest(const FString&) { return RunAirRelease(*this, EAirRelease::Cage); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderCatchReleaseBlockedTest, "SCBridge.Ladder.Moves.CatchReleaseBlocked", Flags)
bool FSCLadderCatchReleaseBlockedTest::RunTest(const FString&) { return RunAirRelease(*this, EAirRelease::Blocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderGroundMountTest, "SCBridge.Ladder.Moves.GroundMount", Flags)
bool FSCLadderGroundMountTest::RunTest(const FString&) { return RunGroundMount(*this, TEXT("Front"), 0); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderGroundMountLeftTest, "SCBridge.Ladder.Moves.GroundMountLeft", Flags)
bool FSCLadderGroundMountLeftTest::RunTest(const FString&) { return RunGroundMount(*this, TEXT("Left"), -43); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderGroundMountRightTest, "SCBridge.Ladder.Moves.GroundMountRight", Flags)
bool FSCLadderGroundMountRightTest::RunTest(const FString&) { return RunGroundMount(*this, TEXT("Right"), 43); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderGroundMountDefaultsTest, "SCBridge.Ladder.Moves.GroundMountDefaults", Flags)
bool FSCLadderGroundMountDefaultsTest::RunTest(const FString&) { return RunGroundMount(*this, TEXT("Front"), 0, true); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMountBlockedTest, "SCBridge.Ladder.Moves.MountBlocked", Flags)
bool FSCLadderMountBlockedTest::RunTest(const FString&) { return RunMove(*this, ECase::MountBlocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderRungProfileTest, "SCBridge.Ladder.Moves.RungProfile", Flags)
bool FSCLadderRungProfileTest::RunTest(const FString&) { return RunMove(*this, ECase::RungProfile); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMovingAndFoldingTest, "SCBridge.Ladder.Moves.MovingAndFolding", Flags)
bool FSCLadderMovingAndFoldingTest::RunTest(const FString&) { return RunMove(*this, ECase::MovingAndFolding); }

#endif
