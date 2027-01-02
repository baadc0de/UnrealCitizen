// Ladder travel, pose selection and obstructions in a synthetic world.
#if WITH_DEV_AUTOMATION_TESTS
#include "SCLadderRuntime.h"
#include "SCAudioSystem.h"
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
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ReferenceSkeleton.h"
#include "Serialization/JsonSerializer.h"

struct FSCLadderTestFixture
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    ASCFirstPersonCharacter* Player = World->SpawnActor<ASCFirstPersonCharacter>();
    FSCLadderAnchor& Ladder = NewLadder();
    FSCLadderRuntime& Runtime = *NewRuntime();
    double HalfHeight = Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    TSharedPtr<FSCPlayerKit> KitData = MakeShared<FSCPlayerKit>();

    FSCLadderAnchor& NewLadder()
    {
        Ship->LadderAnchors.Reserve(2);
        return Ship->LadderAnchors.AddDefaulted_GetRef();
    }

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
            Modify.Add(FMeshBoneInfo(TEXT("LeftFoot"), TEXT("LeftFoot"), 0), FTransform::Identity);
            Modify.Add(FMeshBoneInfo(TEXT("RightFoot"), TEXT("RightFoot"), 0), FTransform::Identity);
        }
        Mesh->SetRefSkeleton(Ref);
        Mesh->SetSkeleton(Skeleton);
        Rig->SetupAttachment(Kit->GetRootComponent());
        Rig->SetSkeletalMeshAsset(Mesh);
        Rig->RegisterComponent();
        Kit->Rigs.Add(Rig);

        auto& Data = KitData;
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
        // The middle clips travel as the game's do: beside the ladder to the rungs and back, or forward and then down.
        auto Middle = [&](const TCHAR* Name, std::initializer_list<FVector3f> Travel, float Turn)
        {
            for (const TCHAR* Foot : {TEXT("_left"), TEXT("_right")})
            {
                const FName State(*(FString(Name) + Foot));
                auto Clip = Action(State, 0);
                D.Actions.FindChecked(State).PositionAdjust = .2f;
                auto& Track = Clip->Tracks[0];
                Track.Pos.SetNum(1);
                Track.PosTimes.SetNum(1);
                for (const FVector3f& At : Travel)
                {
                    Track.Pos.Add(At);
                    Track.PosTimes.Add(15.f * (Track.Pos.Num() - 1) / Travel.size());
                }
                Track.Rot = {FQuat4f(Facing), FQuat4f(FRotator(0, Turn, 0).Quaternion() * Facing)};
                Track.RotTimes = {0, 15};
            }
        };
        Middle(TEXT("mount_left"), {FVector3f(94, -14, 0)}, -90);
        Middle(TEXT("mount_right"), {FVector3f(94, 14, 0)}, 90);
        Middle(TEXT("mount_front"), {FVector3f(71, 0, 0), FVector3f(71, 0, -75)}, 0);
        Middle(TEXT("dismount_mid_left"), {FVector3f(0, 0, 0), FVector3f(-26, -80, 0)}, -90);
        Middle(TEXT("dismount_mid_right"), {FVector3f(0, 0, 0), FVector3f(-26, 80, 0)}, 90);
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

    /** A 25 cm ladder with a floor around its shaft at Floor, and entries from each side recorded at Rung. */
    void BuildMiddleDeck(int32 Rung, double Floor, bool bLeft = true, bool bRight = true, bool bFront = true)
    {
        auto& D = Ladder.Data;
        Ladder.Rungs = {25.f, 0.f};
        D.MountBottom = D.StopBottom = .5f;
        D.StopTop = FVector(1.75);
        D.bIgnoreStaticCollision = false;
        D.MidEntries.Append({{TEXT("Front"), Rung, 1.25f, 0.f, 35.f, 45.f}, {TEXT("Left"), Rung, 1.15f, 0.f, 55.f, 45.f},
            {TEXT("Right"), Rung, 1.15f, 0.f, 55.f, 45.f}});
        // The capsule fits the climbing line at X = 42 with 2 to 4 cm to spare.
        if (bLeft) Block(FVector(0, 156, Floor - 15), FVector(260, 120, 15));
        if (bRight) Block(FVector(0, -156, Floor - 15), FVector(260, 120, 15));
        if (bFront) Block(FVector(170, 0, Floor - 15), FVector(90, 276, 15));
    }

    /** Stands beside the ladder on a middle deck, turned to it, at an angle and a distance from it. */
    void StandAt(double Angle, double Distance, double Floor, double Turn = 0)
    {
        const FVector From = FRotator(0, Angle, 0).Vector() * Distance;
        Place(From.X, Floor + 2.5, MOVE_Walking, From.Y);
        Player->SetVehicleRelativeView(Angle + 180 + Turn, 0);
    }

    /** The side of the middle entry that is offered here. */
    FName Offered()
    {
        const auto Found = Runtime.FindApproach(*Player, false);
        return Found.Entry == FSCLadderRuntime::EEntry::Middle
            ? Found.Vehicle->LadderAnchors[Found.Index].Data.MidEntries[Found.MidEntry].Direction : NAME_None;
    }

    double Feet() const { return Player->GetActorLocation().Z - HalfHeight; }

    void SetClimbingHeight(float Height)
    {
        Runtime.Height = Height;
        Runtime.PreviousAnchor = Ladder.Anchor->GetComponentTransform();
        Player->SetActorTransform(Runtime.OnLadder(Ladder, Height), false, nullptr, ETeleportType::TeleportPhysics);
    }

    /** From the floor onto the +X side of the ladder and up to a height with W. */
    bool ClimbTo(double Height)
    {
        Place(85, 0, MOVE_Walking);
        Player->SetVehicleRelativeView(180, 0);
        if (!Runtime.Interact(*Player)) return false;
        Step(35);
        Player->SetMoveInput(FVector(1, 0, 0));
        for (int32 I = 0; I < 600 && Feet() < Height && Runtime.OwnsMovement(); ++I) Step(1);
        Player->SetMoveInput(FVector::ZeroVector);
        Step(20);
        return Runtime.State().Contains(TEXT("state=climb"));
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

    void BuildTopDeck(bool bHatch, FRotator Tilt = FRotator::ZeroRotator)
    {
        Ship->SetActorRotation(Tilt);
        const FTransform Frame = Ladder.Anchor->GetComponentTransform();
        Ladder.Data.Top.WalkRunRadius = FVector2D(1.3, 1.3);
        Ladder.Data.Top.FacingAngle = 50.f;
        // The hole is open on +X. An underside wall blocks the opposite line.
        auto DeckPart = [&](FVector At, FVector Extent)
        {
            Block(Frame.TransformPosition(At), Extent)->SetWorldRotation(Tilt);
        };
        DeckPart(FVector(-147, 0, 782), FVector(103, 250, 18));
        DeckPart(FVector(171, 0, 782), FVector(77, 250, 18));
        DeckPart(FVector(25, 162, 782), FVector(69, 88, 18));
        DeckPart(FVector(25, -162, 782), FVector(69, 88, 18));
        DeckPart(FVector(-50, 0, 675), FVector(15, 60, 75));
        if (bHatch) DeckPart(FVector(25, 0, 785), FVector(69, 74, 3));
    }

    void SetClipEndRise(FName Name, float Rise, bool bDropAlongPath = false)
    {
        auto Clip = MakeShared<FSCPlayerClip>(*Runtime.Clips.FindChecked(Name));
        auto& Track = Clip->Tracks[0];
        Track.Pos.Last().Z = Rise;
        if (bDropAlongPath)
        {
            Track.Pos = {Track.Pos[0], Track.Pos.Last()};
            Track.PosTimes = {0, Clip->Frames};
        }
        Runtime.Clips.Add(Name, Clip);
    }

    double CycleCm() const { return Runtime.Cycle; }

    void SetFootPhases(bool bBottom)
    {
        KitData->Footsteps.Bones = {TEXT("LeftFoot"), TEXT("RightFoot")};
        const FQuat Facing = FRotator(-90, 0, 0).Quaternion();
        auto Feet = [&](FName Name, std::initializer_list<float> Lead)
        {
            auto Clip = MakeShared<FSCPlayerClip>(*Runtime.Clips.FindChecked(Name));
            auto& Track = Clip->Tracks.AddDefaulted_GetRef();
            Track.Bone = Player->Body->GetAnimator().Bone(TEXT("LeftFoot"));
            const float Interval = Lead.size() > 1 ? Clip->Frames / (Lead.size() - 1) : 0.f;
            for (float Z : Lead)
            {
                Track.PosTimes.Add(Track.Pos.Num() * Interval);
                Track.Pos.Add(FVector3f(Facing.UnrotateVector(FVector(0, 0, Z))));
            }
            Runtime.Clips.Add(Name, Clip);
        };
        Feet(TEXT("climb"), {25.f, -25.f, -25.f, 25.f});
        if (bBottom) Feet(TEXT("mount_bottom"), {25.f});
        Feet(TEXT("dismount_left_left"), {25.f});
        Feet(TEXT("dismount_left_right"), {-25.f});
    }

    double VerticalInput() const { return Player->Move.Z; }

    void SetClimbHandPose()
    {
        auto Climb = MakeShared<FSCPlayerClip>(*Runtime.Clips.FindChecked(TEXT("climb")));
        auto& Track = Climb->Tracks.AddDefaulted_GetRef();
        Track.Bone = Player->Body->GetAnimator().Bone(TEXT("Hand"));
        Track.Pos = {FVector3f(50, 20, 80)};
        Track.PosTimes = {0};
        Runtime.Clips.Add(Climb->Name, Climb);
    }

    void StartSlideStopIntoHatch()
    {
        SetClimbHandPose();
        Runtime.StopSlide(Ladder);
        Runtime.End.AddToTranslation(FVector(0, 0, -80));
        Block(Player->GetActorLocation() - FVector(0, 0, HalfHeight + 20), FVector(70, 70, 2));
        Player->Body->SetSeatAction(Runtime.Clips.FindChecked(Runtime.Action).Get(), .1f, 1.f, 0.f);
        Player->Body->Step(0);
    }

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

// Where each clip starts from: beside the ladder for the sides, before it for the front.
struct FMiddleSide
{
    const TCHAR* Name;
    double Outward; // degrees in the ladder's frame
    FVector2D Start;
    const TCHAR* Mount; // with the foot that is up at the contact
    double Contact;     // cm, from a deck at rung 13
    double Approach;    // degrees
};
const FMiddleSide Sides[] = {
    {TEXT("Left"), 90, FVector2D(56, 94), TEXT("state=mount_left_right "), 300, 55},
    {TEXT("Right"), -90, FVector2D(56, -94), TEXT("state=mount_right_right "), 300, 55},
    {TEXT("Front"), 0, FVector2D(113, 0), TEXT("state=mount_front_left "), 250, 35}
};
// The deck stands 10 cm below the rung that the record names, as the Liberator's lower one does.
constexpr int32 DeckRung = 13;
constexpr double DeckFloor = 315;

void StandAtStart(FSCLadderTestFixture& F, const FMiddleSide& Side)
{
    F.StandAt(FMath::RadiansToDegrees(FMath::Atan2(Side.Start.Y, Side.Start.X)), Side.Start.Size(), DeckFloor);
}

bool RunMiddleMount(FAutomationTestBase& Test, const FMiddleSide& Side)
{
    for (const bool bAutomatic : {false, true})
    {
        FSCLadderTestFixture F;
        FString Error;
        if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
        F.BuildMiddleDeck(DeckRung, DeckFloor);
        F.Ladder.Data.bAutoMount = true;
        F.Ladder.Data.bIgnoreStaticCollision = bAutomatic;
        StandAtStart(F, Side);
        Test.TestEqual(TEXT("the entry of the player's side is offered"), F.Offered(), FName(Side.Name));
        F.Player->SetMoveInput(FVector(bAutomatic, 0, 0));
        if (bAutomatic) F.Step(1);
        else Test.TestTrue(TEXT("E starts it"), F.Runtime.Interact(*F.Player));
        if (!Test.TestTrue(TEXT("the side's own clip plays, for the foot that ends higher"), F.Runtime.State().Contains(Side.Mount))) return false;
        // From the side the contact is 15 cm below the floor, and PositionAdjust takes the body there while it still crosses
        // the edge. From the front the body goes down only after it has crossed.
        const double Dip = Side.Outward == 0 ? 0 : DeckFloor - Side.Contact;
        double Lowest = 0;
        for (int32 I = 0; I < 33; ++I)
        {
            F.Step(1);
            const FVector At = F.Player->GetActorLocation();
            if (FMath::Abs(At.Y) > 36 || At.X > 80) Lowest = FMath::Min(Lowest, F.Feet() - DeckFloor);
        }
        Test.TestTrue(TEXT("the body leaves the deck's height as the clip and the contact ask for, not earlier"), Lowest >= -Dip - .1);
        Test.TestTrue(TEXT("the clip hands over to climbing"), F.Runtime.State().Contains(TEXT("state=climb")));
        const FVector At = F.Player->GetActorLocation();
        Test.TestTrue(TEXT("the body is on the climbing line"), At.Equals(FVector(42, 0, Side.Contact + F.HalfHeight), .1));
        Test.TestTrue(TEXT("the body faces the rungs"), F.Player->GetActorForwardVector().Equals(FVector(-1, 0, 0), .01));
        if (bAutomatic) // W is still down
        {
            F.Step(20);
            Test.TestTrue(TEXT("the W that led onto the ladder does not climb"), F.Player->GetActorLocation().Equals(At, .1));
            F.Player->SetMoveInput(FVector::ZeroVector);
            F.Step(1);
            F.Player->SetMoveInput(FVector(1, 0, 0));
            F.Step(20);
            Test.TestTrue(TEXT("the next one does"), F.Player->GetActorLocation().Z > At.Z + 10);
        }
    }
    return !Test.HasAnyErrors();
}

enum class EWay { Wall, OverTheContact, Hatch };

bool RunMiddleMountBlocked(FAutomationTestBase& Test, const FMiddleSide& Side)
{
    for (const EWay Way : {EWay::Wall, EWay::OverTheContact, EWay::Hatch})
    {
        FSCLadderTestFixture F;
        FString Error;
        if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
        F.BuildMiddleDeck(DeckRung, DeckFloor);
        F.Ladder.Data.bAutoMount = true;
        // The record's exception for static collision narrows the capsule. It does not open a hatch.
        F.Ladder.Data.bIgnoreStaticCollision = Way == EWay::Hatch;
        StandAtStart(F, Side);
        if (Way == EWay::Wall) F.Block(FVector(Side.Start.X, Side.Start.Y, 0) * .5 + FVector(20, 0, 415), FVector(4, 4, 95));
        else if (Way == EWay::Hatch) F.Block(FVector(42, 0, 305), FVector(34, 34, 6));
        // A pipe above the contact: the level part of the clip meets it, a straight line down to the front's contact does not.
        else F.Block(FVector(24, 0, 475), FVector(6, 30, 12));
        const FVector Standing = F.Player->GetActorLocation();
        const FString Case = FString::Printf(TEXT(" (%d)"), int32(Way));
        Test.TestEqual(TEXT("nothing is offered when the clip's way is blocked") + Case, F.Offered(), FName());
        Test.TestFalse(TEXT("E does nothing") + Case, F.Runtime.Interact(*F.Player));
        F.Player->SetMoveInput(FVector(1, 0, 0));
        F.Step(2);
        Test.TestTrue(TEXT("walking to the ladder does nothing") + Case,
            !F.Runtime.OwnsMovement() && F.Player->GetActorLocation().Equals(Standing));
    }
    return !Test.HasAnyErrors();
}

enum class EMiddleExit { Left, Right, OnlyDeck, Narrow, WallBeside, NoDeck, FromBelow, Ends, EndsBlocked, NoEnd, TopExit };

bool RunMiddleDismount(FAutomationTestBase& Test, EMiddleExit Case)
{
    using E = EMiddleExit;
    FSCLadderTestFixture F;
    FString Error;
    if (!Test.TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(DeckRung, DeckFloor, Case != E::NoDeck && Case != E::OnlyDeck && Case != E::Narrow, Case != E::NoDeck);
    auto StandsBeside = [&](double Side, double Floor)
    {
        Test.TestFalse(TEXT("the player walks again"), F.Runtime.OwnsMovement());
        Test.TestTrue(TEXT("the clip put him on the deck of that side"),
            F.Player->GetActorLocation().Equals(FVector(68, Side * 80, Floor + 2.5 + F.HalfHeight), .5));
    };
    if (Case == E::Ends || Case == E::EndsBlocked || Case == E::NoEnd || Case == E::TopExit)
    {
        // The upper deck is at rung 25. A flag for the highest deck says nothing for a ladder with a top exit.
        constexpr double Upper = 615;
        const bool bTop = Case == E::TopExit;
        F.Ladder.Data.bEndsAtHighestDeck = Case != E::NoEnd;
        if (bTop)
        {
            F.BuildTopDeck(false);
            F.Ladder.Data.TopExits.Y = 1;
            F.Ladder.Data.bIgnoreStaticCollision = true; // as every top exit's clip needs
        }
        else
        {
            F.Ladder.Data.Height = 8.25f;
            F.BuildMiddleDeck(25, Upper);
        }
        if (Case == E::EndsBlocked)
            for (const double Y : {80., -80.}) F.Block(FVector(68, Y, Upper + 90), FVector(20, 20, 60));
        F.Place(85, 0, MOVE_Walking);
        F.Player->SetVehicleRelativeView(180, 0);
        if (!Test.TestTrue(TEXT("on from the floor"), F.Runtime.Interact(*F.Player))) return false;
        F.Step(35);
        F.Player->SetMoveInput(FVector(1, 0, 0));
        bool bLowerExit = false, bTopExit = false;
        for (int32 I = 0; I < 360; ++I)
        {
            F.Step(1);
            bLowerExit |= F.Feet() < 500 && F.Runtime.State().Contains(TEXT("dismount_mid"));
            bTopExit |= F.Runtime.State().Contains(TEXT("dismount_left_"));
        }
        Test.TestFalse(TEXT("W climbs past the lower deck"), bLowerExit);
        Test.TestEqual(TEXT("the top exit is taken when there is one"), bTopExit, bTop);
        if (Case == E::Ends) StandsBeside(1, Upper);
        else if (Case == E::EndsBlocked)
            Test.TestTrue(TEXT("the climb stops at the highest deck without room beside it"),
                F.Runtime.State().Contains(TEXT("state=climb")) && FMath::IsNearlyEqual(F.Feet(), 600, .1));
        else if (Case == E::NoEnd)
            Test.TestTrue(TEXT("without the record's flag the climb goes on"), F.Runtime.OwnsMovement() && F.Feet() > 800);
        else
            Test.TestTrue(TEXT("the player stands on the top deck"), !F.Runtime.OwnsMovement() && F.Feet() >= 800 && F.Feet() <= 803);
        return !Test.HasAnyErrors();
    }

    if (!Test.TestTrue(TEXT("up from the floor"), F.ClimbTo(Case == E::FromBelow ? 140 : 290))) return false;
    if (Case == E::WallBeside) F.Block(FVector(68, 80, 405), FVector(20, 20, 60));
    if (Case == E::Narrow) // room to stand where the clip ends, and a wall 8 cm or less behind that on three sides
    {
        F.Block(FVector(120, -100, 405), FVector(10, 100, 90));
        F.Block(FVector(50, -130, 405), FVector(80, 10, 90));
        F.Block(FVector(-10, -120, 405), FVector(10, 80, 90));
    }
    const bool bLooksRight = Case == E::Right;
    F.Runtime.ApplyLook(*F.Player, FVector2D(bLooksRight ? 300 : -300, 0));
    F.Step(5);
    const bool bRight = bLooksRight || Case == E::OnlyDeck || Case == E::Narrow || Case == E::WallBeside;
    const FString Offer = F.Runtime.ActivePrompt(*F.Player).Label;
    if (Case == E::NoDeck)
    {
        Test.TestEqual(TEXT("without a deck E still returns to the approach"), Offer, TEXT("Return to approach"));
        F.Runtime.Interact(*F.Player);
        Test.TestTrue(TEXT("and does"), !F.Runtime.OwnsMovement() && FMath::IsNearlyEqual(F.Player->GetActorLocation().X, 85, .1));
        return !Test.HasAnyErrors();
    }
    Test.TestEqual(TEXT("the prompt names the side with the free deck, the one he looks to first"), Offer,
        bRight ? TEXT("Step off to the right") : TEXT("Step off to the left"));
    F.Runtime.Interact(*F.Player);
    bool bContact = false;
    for (int32 I = 0; I < 180 && F.Runtime.OwnsMovement(); ++I)
    {
        F.Step(1);
        F.Runtime.Interact(*F.Player); // a second E changes nothing
        if (!F.Runtime.State().Contains(bRight ? TEXT("state=dismount_mid_right_right ") : TEXT("state=dismount_mid_left_right ")) || bContact) continue;
        bContact = true;
        Test.TestTrue(TEXT("the clip starts from its contact with the rungs"), F.Runtime.State().Contains(TEXT("height_cm=300.00")));
    }
    Test.TestTrue(TEXT("the side's own clip plays"), bContact);
    StandsBeside(bRight ? -1 : 1, DeckFloor);
    Test.TestNearlyEqual(TEXT("he looks on to the deck, not past it by the turn of his head"),
        FMath::FindDeltaAngleDegrees(F.Player->GetViewRotation().Yaw, bRight ? -90. : 90.), 0., 1.);
    return !Test.HasAnyErrors();
}

enum class ECase { Slide, SlideBlocked, Jump, JumpBlocked, Look, LookAtBottom, AirMount, AirMountReverse, MountBlocked, RungProfile, FineDetail, MovingAndFolding };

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
        Test.TestEqual(TEXT("Climb is offered only for a clear airborne entry"), F.Runtime.CanMount(*F.Player), !bBlocked);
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
    if (Case == ECase::FineDetail) F.Ladder.Rungs = {6.f, -2.f};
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
    else if (Case == ECase::FineDetail)
    {
        Test.TestNearlyEqual(TEXT("fine mesh repetition does not replace the authored climb cadence"), F.CycleCm(), 120.);
        Test.TestNearlyEqual(TEXT("discarding that pitch also discards its origin"), Before.Z - F.HalfHeight,
            FMath::GridSnap(Before.Z - F.HalfHeight, 60.), .1);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderAlternateTopTest, "SCBridge.Ladder.Moves.TopMountAlternate", Flags)
bool FSCLadderAlternateTopTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.Ladder.Data.Top.WalkRunRadius = FVector2D(1.4, 1.4);
    F.Block(FVector(-147, 0, 782), FVector(103, 260, 18));
    F.Block(FVector(-50, 0, 675), FVector(15, 220, 75));
    F.Block(FVector(25, 0, 785), FVector(69, 32, 3));
    auto* Anchor = NewObject<USceneComponent>(F.Ship);
    Anchor->SetupAttachment(F.Ship->GetRootComponent());
    Anchor->RegisterComponent();
    Anchor->SetRelativeLocation(FVector(0, 125, 0));
    auto& Other = F.NewLadder();
    Other.Anchor = Anchor;
    Other.Data = F.Ladder.Data;
    F.Place(-88, 802.5, MOVE_Walking, 42);
    auto* FarPath = F.Block(FVector(-16, 88, 880), FVector(8, 24, 52));
    const auto Prompt = F.Player->BuildPrompt();
    const auto* Blocked = Prompt.SelectedOption();
    TestTrue(TEXT("with neither route free the prompt describes the nearest hatch"),
        Blocked && !Blocked->bAvailable && Blocked->Note == TEXT("The ladder shaft is blocked"));
    FarPath->DestroyComponent();
    TestTrue(TEXT("an open shaft is offered past the closed one"), F.Runtime.CanMount(*F.Player));
    TestTrue(TEXT("E attaches to the farther shaft"), F.Runtime.Interact(*F.Player) && F.Runtime.State().Contains(TEXT("index=1")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopMountTiltedTest, "SCBridge.Ladder.Moves.TopMountTilted", Flags)
bool FSCLadderTopMountTiltedTest::RunTest(const FString&)
{
    for (double Pitch : {-18., 18.})
    {
        FSCLadderTestFixture F;
        FString Error;
        if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
        F.BuildTopDeck(false, FRotator(Pitch, 0, 0));
        const FVector Feet = F.Ladder.Anchor->GetComponentTransform().TransformPosition(FVector(-100, 0, 800));
        F.Place(Feet.X, Feet.Z + 5., MOVE_Walking);
        TestTrue(FString::Printf(TEXT("can start the top mount at pitch %.0f"), Pitch), F.Runtime.Interact(*F.Player));
        F.Step(35);
        TestTrue(TEXT("reaches the shaft"), F.Runtime.State().Contains(TEXT("state=climb")));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopMountCollarTest, "SCBridge.Ladder.Moves.TopMountCollar", Flags)
bool FSCLadderTopMountCollarTest::RunTest(const FString&)
{
    for (double Roll : {0., 10.})
    {
        FSCLadderTestFixture F;
        FString Error;
        if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
        const FRotator Tilt(0, 0, Roll);
        F.BuildTopDeck(false, Tilt);
        const auto Frame = F.Ladder.Anchor->GetComponentTransform();
        // The collar's opening is 58 cm wide.
        for (double Side : {-1., 1.})
            F.Block(Frame.TransformPosition(FVector(53, Side * 44, 829)), FVector(22, 15, 29))->SetWorldRotation(Tilt);
        const FVector Deck = Frame.TransformPosition(FVector(-88, 0, 800));
        F.Place(Deck.X, Deck.Z + 2.5, MOVE_Walking, Deck.Y);
        TestTrue(FString::Printf(TEXT("can mount through the collar at roll %.0f"), Roll), F.Runtime.Interact(*F.Player));
        F.Step(35);
        TestTrue(TEXT("reaches the shaft"), F.Runtime.State().Contains(TEXT("state=climb")));
    }
    return !HasAnyErrors();
}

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderTopExitReachTest, "SCBridge.Ladder.Moves.TopExit.Reach", Flags)
bool FSCLadderTopExitReachTest::RunTest(const FString&)
{
    for (double Roll : {0., 10., 25.})
    {
        FSCLadderTestFixture F;
        FString Error;
        if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
        F.Ladder.Rungs = {30.f, 15.f};
        F.Ladder.Data.TopExits.Z = 1;
        F.Ladder.Data.StopTop.Z = 1.75;
        F.SetClipEndRise(TEXT("dismount_right_left"), 214);
        F.SetClipEndRise(TEXT("dismount_right_right"), 214);
        if (!TestTrue(TEXT("can climb from the bottom"), F.ClimbTo(200))) return false;
        F.BuildTopDeck(false, FRotator(0, 0, Roll));
        F.SetClimbingHeight(625);
        F.Player->SetMoveInput(FVector(1, 0, 0));
        F.Step(1);
        TestTrue(FString::Printf(TEXT("exit starts at roll %.0f"), Roll), F.Runtime.State().Contains(TEXT("state=dismount_right")));
        F.Step(35);
        TestFalse(TEXT("walking resumes"), F.Runtime.OwnsMovement());
        const FVector Centre = F.Player->GetActorLocation();
        const FVector Local = F.Ladder.Anchor->GetComponentTransform().InverseTransformPosition(Centre);
        const double Radius = F.Player->GetCapsuleComponent()->GetScaledCapsuleRadius();
        const double Cos = FMath::Cos(FMath::DegreesToRadians(Roll));
        const double FloorClearance = Local.Z - 800. - Radius - (F.HalfHeight - Radius) * Cos;
        TestTrue(TEXT("the standing capsule clears and is supported by the sloped floor"),
            Local.Y < -94. && FloorClearance > 0. && FloorClearance < 3.);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderGroundReleaseAfterHostDestructionTest, "SCBridge.Ladder.Moves.GroundReleaseAfterHostDestruction", Flags)
bool FSCLadderGroundReleaseAfterHostDestructionTest::RunTest(const FString&) { return RunGroundReleaseAfterHostDestruction(*this); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderSlideTest, "SCBridge.Ladder.Moves.Slide", Flags)
bool FSCLadderSlideTest::RunTest(const FString&) { return RunMove(*this, ECase::Slide); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderSlideBlockedTest, "SCBridge.Ladder.Moves.SlideBlocked", Flags)
bool FSCLadderSlideBlockedTest::RunTest(const FString&) { return RunMove(*this, ECase::SlideBlocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderReleaseSpaceTest, "SCBridge.Ladder.Moves.ReleaseSpace", Flags)
bool FSCLadderReleaseSpaceTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.Player->HandleAction(ESCFirstPersonAction::Up, true);
    F.Place(-135, 340, MOVE_Falling);
    if (!TestTrue(TEXT("catch the ladder with Space still held"), F.Runtime.Interact(*F.Player))) return false;
    F.Step(35);
    F.Player->HandleAction(ESCFirstPersonAction::Up, false);
    F.Player->HandleAction(ESCFirstPersonAction::Forward, true);
    TestEqual(TEXT("Space is no longer part of the movement input"), F.VerticalInput(), 0.0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderSlideStopPoseTest, "SCBridge.Ladder.Moves.SlideStopPose", Flags)
bool FSCLadderSlideStopPoseTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    if (!TestTrue(TEXT("mount from the bottom"), F.MountBottom())) return false;
    F.StartSlideStopIntoHatch();
    const auto& Animator = F.Player->Body->GetAnimator();
    const int32 Hand = Animator.Bone(TEXT("Hand"));
    const FTransform Sliding = Animator.ComponentSpace(Hand);
    F.Runtime.Tick(*F.Player, .5f);
    F.Player->Body->Step(0);
    TestTrue(TEXT("settling against the hatch restores climbing"), F.Runtime.State().Contains(TEXT("state=climb")));
    TestFalse(TEXT("the climb pose is published on that frame"), Animator.ComponentSpace(Hand).Equals(Sliding));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderLandingAudioTest, "SCBridge.Audio.LadderLanding", Flags)
bool FSCLadderLandingAudioTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    auto* Audio = USCAudioSubsystem::Get(F.Player);
    if (!TestNotNull(TEXT("synthetic audio scene owner"), Audio)) return false;
    const auto Scene = MakeShared<FSCAudioScene>();
    Scene->Vehicle = F.Player->Body->GetKit();
    Audio->AddScene(Scene);
    auto& Footsteps = F.KitData->Footsteps;
    Footsteps.JumpTakeoff.FirstPerson.Trigger = TEXT("fixture_takeoff");
    Footsteps.JumpTakeoff.ThirdPerson = Footsteps.JumpTakeoff.FirstPerson;
    auto& Landing = Footsteps.JumpLandings.AddDefaulted_GetRef();
    Landing.MinSpeed = 4;
    Landing.Sounds.FirstPerson.Trigger = TEXT("fixture_landing");
    Landing.Sounds.ThirdPerson = Landing.Sounds.FirstPerson;
    auto* Log = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Footsteps.Log"));
    const int32 Previous = Log->GetInt();
    Log->Set(1, ECVF_SetByCode);
    ON_SCOPE_EXIT { Log->Set(Previous, ECVF_SetByCode); };
    auto* Movement = F.Player->GetCharacterMovement();
    AddExpectedMessage(TEXT("JUMP_LAND"), ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 2);
    AddExpectedMessage(TEXT("JUMP_TAKEOFF"), ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1);
    Movement->SetMovementMode(MOVE_Falling);
    Movement->Velocity.Z = -100;
    F.Player->Landed(FHitResult());
    Movement->Velocity.Z = -600;
    F.Player->Landed(FHitResult());
    if (!TestTrue(TEXT("mount from the bottom"), F.MountBottom())) return false;
    F.Player->HandleAction(ESCFirstPersonAction::Up, true);
    if (!TestTrue(TEXT("the jump left the ladder"), Movement->IsFalling())) return false;
    Movement->Velocity.Z = -600;
    F.Player->Landed(FHitResult());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderPromptTest, "SCBridge.Ladder.Moves.Prompt", Flags)
bool FSCLadderPromptTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.Place(-75, 0, MOVE_Walking);
    TestTrue(TEXT("Climb appears at the open bottom"), F.Runtime.CanMount(*F.Player));
    auto* Wall = F.Block(FVector(-57, 0, 135), FVector(2, 60, 55));
    TestFalse(TEXT("Climb disappears behind a wall at the bottom"), F.Runtime.CanMount(*F.Player));
    Wall->DestroyComponent();

    F.Place(-135, 350, MOVE_Falling);
    if (!TestTrue(TEXT("catch the open ladder"), F.Runtime.Interact(*F.Player))) return false;
    F.Step(35);
    const FVector At = F.Player->GetActorLocation();
    const auto Open = F.Player->BuildPrompt();
    TestTrue(TEXT("authored slide and jump are listed"), Open.Hint.Contains(TEXT("Shift+S")) && Open.Hint.Contains(TEXT("Space")));
    TestTrue(TEXT("Let go is available"), Open.SelectedOption() && Open.SelectedOption()->bAvailable);
    F.Block(At, FVector(55, 55, 70));
    const auto Blocked = F.Player->BuildPrompt();
    TestTrue(TEXT("blocked release has a reason"), Blocked.SelectedOption() && !Blocked.SelectedOption()->bAvailable &&
        !Blocked.SelectedOption()->Note.IsEmpty());
    TestEqual(TEXT("checking the prompt did not move the character"), F.Player->GetActorLocation(), At);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderLookFirstFrameTest, "SCBridge.Ladder.Moves.LookFirstFrame", Flags)
bool FSCLadderLookFirstFrameTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    for (const FName Look : {FName(TEXT("look_left")), FName(TEXT("look_right"))})
        F.Ladder.Data.Actions.FindChecked(Look).Blend = .1f;
    F.SetClimbHandPose();
    if (!TestTrue(TEXT("mount from the bottom"), F.MountBottom(false))) return false;
    F.Player->Body->Step(0);
    const auto& Animator = F.Player->Body->GetAnimator();
    const int32 Hand = Animator.Bone(TEXT("Hand"));
    const FTransform Contact = Animator.ComponentSpace(Hand);
    F.Runtime.ApplyLook(*F.Player, FVector2D(700, 0));
    F.Step(2);
    F.Player->Body->Step(0);
    TestTrue(TEXT("look has started"), F.Runtime.State().Contains(TEXT("state=look")));
    TestTrue(TEXT("the first look frames retain the climbing contact"), Animator.ComponentSpace(Hand).Equals(Contact));
    F.Ladder.Data.Actions.FindChecked(TEXT("climb")).Blend = .2f;
    F.Runtime.SetView(*F.Player, F.Player->GetActorRotation());
    F.Step(1);
    F.Player->Body->Step(0);
    TestTrue(TEXT("climb resumes after looking ahead"), F.Runtime.State().Contains(TEXT("state=climb")));
    TestTrue(TEXT("returning to climb keeps the current hand contact"), Animator.ComponentSpace(Hand).Equals(Contact));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderFootHandoffTest, "SCBridge.Ladder.Moves.FootHandoff", Flags)
bool FSCLadderFootHandoffTest::RunTest(const FString&)
{
    FSCLadderTestFixture Bottom;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, Bottom.Setup(Error))) return false;
    Bottom.SetFootPhases(true);
    if (!TestTrue(TEXT("mount from the bottom"), Bottom.MountBottom(false))) return false;
    Bottom.Player->Body->Step(0);
    const auto& Animator = Bottom.Player->Body->GetAnimator();
    TestTrue(TEXT("climbing starts with the mount's foot still high"), Animator.ComponentSpace(Animator.Bone(TEXT("LeftFoot"))).GetLocation().Z > 20);
    TestNearlyEqual(TEXT("matching feet leaves the mount on its authored rung"), Bottom.Feet(), 60., .1);

    FSCLadderTestFixture Top;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, Top.Setup(Error))) return false;
    Top.SetFootPhases(false);
    Top.BuildTopDeck(false);
    Top.Ladder.Data.TopExits.Y = 1;
    Top.Ladder.Data.StopTop.Y = 2;
    Top.Place(85, 0, MOVE_Walking);
    Top.Player->SetVehicleRelativeView(180, 0);
    if (!TestTrue(TEXT("attaches from the bottom"), Top.Runtime.Interact(*Top.Player))) return false;
    Top.Step(35);
    Top.Player->SetMoveInput(FVector(1, 0, 0));
    Top.Step(149);
    TestTrue(TEXT("the exit picks the clip with the matching foot pose"), Top.Runtime.State().Contains(TEXT("state=dismount_left_left ")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderNarrowTopTest, "SCBridge.Ladder.Moves.TopExit.Narrow", Flags)
bool FSCLadderNarrowTopTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildTopDeck(false);
    F.Ladder.Data.TopExits.Z = 1;
    F.Ladder.Data.StopTop.Z = 2;
    const FVector Landing(42, -145, 900);
    const double Clearance = F.Player->GetCapsuleComponent()->GetScaledCapsuleRadius() + 6;
    for (double Side : {-1., 1.})
    {
        F.Block(Landing + FVector(Side * (Clearance + 2), 0, 0), FVector(2, Clearance + 4, 100));
        F.Block(Landing + FVector(0, Side * (Clearance + 2), 0), FVector(Clearance + 4, 2, 100));
    }
    F.Place(85, 0, MOVE_Walking);
    F.Player->SetVehicleRelativeView(180, 0);
    if (!TestTrue(TEXT("attaches from the bottom"), F.Runtime.Interact(*F.Player))) return false;
    F.Step(35);
    F.Player->SetMoveInput(FVector(1, 0, 0));
    F.Step(220);
    TestFalse(TEXT("there is room to stand at the authored exit"), F.Runtime.OwnsMovement());
    TestTrue(TEXT("the player stands in the narrow landing"), FVector::Dist2D(F.Player->GetActorLocation(), Landing) <= 6.);
    return !HasAnyErrors();
}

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnLeftTest, "SCBridge.Ladder.Middle.On.Left", Flags)
bool FSCLadderMiddleOnLeftTest::RunTest(const FString&) { return RunMiddleMount(*this, Sides[0]); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnRightTest, "SCBridge.Ladder.Middle.On.Right", Flags)
bool FSCLadderMiddleOnRightTest::RunTest(const FString&) { return RunMiddleMount(*this, Sides[1]); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnFrontTest, "SCBridge.Ladder.Middle.On.Front", Flags)
bool FSCLadderMiddleOnFrontTest::RunTest(const FString&) { return RunMiddleMount(*this, Sides[2]); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnLeftBlockedTest, "SCBridge.Ladder.Middle.On.LeftBlocked", Flags)
bool FSCLadderMiddleOnLeftBlockedTest::RunTest(const FString&) { return RunMiddleMountBlocked(*this, Sides[0]); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnRightBlockedTest, "SCBridge.Ladder.Middle.On.RightBlocked", Flags)
bool FSCLadderMiddleOnRightBlockedTest::RunTest(const FString&) { return RunMiddleMountBlocked(*this, Sides[1]); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnFrontBlockedTest, "SCBridge.Ladder.Middle.On.FrontBlocked", Flags)
bool FSCLadderMiddleOnFrontBlockedTest::RunTest(const FString&) { return RunMiddleMountBlocked(*this, Sides[2]); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleReachTest, "SCBridge.Ladder.Middle.On.Reach", Flags)
bool FSCLadderMiddleReachTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(DeckRung, DeckFloor);
    for (const FMiddleSide& Side : Sides)
    {
        const FName Name(Side.Name);
        const FString Of = FString(TEXT(": ")) + Side.Name;
        for (const double Edge : {-Side.Approach, Side.Approach})
        {
            F.StandAt(Side.Outward + Edge * .98, 100, DeckFloor);
            TestEqual(TEXT("offered just inside of the approach angle") + Of, F.Offered(), Name);
            F.StandAt(Side.Outward + Edge * 1.02, 100, DeckFloor);
            TestTrue(TEXT("not just outside of it") + Of, F.Offered() != Name);
        }
        for (const double Turn : {-1., 1.})
        {
            F.StandAt(Side.Outward, 100, DeckFloor, Turn * 44);
            TestEqual(TEXT("offered with the ladder just inside of the facing angle") + Of, F.Offered(), Name);
            F.StandAt(Side.Outward, 100, DeckFloor, Turn * 46);
            TestEqual(TEXT("not with it just outside") + Of, F.Offered(), FName());
        }
        const FSCLadderMidEntry* Entry = F.Ladder.Data.MidEntries.FindByPredicate([&](const auto& E) { return E.Direction == Name; });
        F.StandAt(Side.Outward, Entry->Radius * 100 - 1, DeckFloor);
        TestEqual(TEXT("offered just inside of the radius") + Of, F.Offered(), Name);
        F.StandAt(Side.Outward, Entry->Radius * 100 + 1, DeckFloor);
        TestEqual(TEXT("not just outside of it") + Of, F.Offered(), FName());
        F.StandAt(Side.Outward, 100, DeckRung * 25 + 24 - 2.5);
        TestEqual(TEXT("offered less than a rung from the recorded one") + Of, F.Offered(), Name);
        F.StandAt(Side.Outward, 100, DeckRung * 25 + 26 - 2.5);
        TestEqual(TEXT("not further from it") + Of, F.Offered(), FName());

        const FSCLadderMidEntry Kept = *Entry;
        F.Ladder.Data.MidEntries.RemoveAll([&](const auto& E) { return E.Direction == Name; });
        F.StandAt(Side.Outward, 100, DeckFloor);
        TestEqual(TEXT("nothing is offered from a side that has no entry") + Of, F.Offered(), FName());
        F.Ladder.Data.MidEntries.Add(Kept);
    }
    // From an even rung the front clip ends between two contacts, 25 cm from each. The lower one would pull the feet into the deck.
    FSCLadderTestFixture Even;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, Even.Setup(Error))) return false;
    Even.BuildMiddleDeck(12, 300);
    Even.StandAt(0, 113, 300);
    TestTrue(TEXT("on from the front of an even rung"), Even.Runtime.Interact(*Even.Player));
    TestTrue(TEXT("to the upper contact"), Even.Runtime.State().Contains(TEXT("state=mount_front_left ")) &&
        Even.Runtime.State().Contains(TEXT("height_cm=250.00")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderAlternateMiddleTest, "SCBridge.Ladder.Middle.On.AlternateSide", Flags)
bool FSCLadderAlternateMiddleTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(16, 400, false, false, false);
    for (auto& Entry : F.Ladder.Data.MidEntries) Entry.ApproachAngle = 60;
    F.SetClipEndRise(TEXT("mount_front_left"), -75, true);
    F.SetClipEndRise(TEXT("mount_front_right"), -75, true);
    F.StandAt(45, 99, 400);
    if (!TestEqual(TEXT("the tied left entry comes first"), F.Offered(), FName(TEXT("Left")))) return false;
    F.Block(FVector(40, -15, 566), FVector(6, 6, 3));
    TestEqual(TEXT("the front entry stays available under the obstruction"), F.Offered(), FName(TEXT("Front")));
    TestTrue(TEXT("E uses the front entry"), F.Runtime.Interact(*F.Player) && F.Runtime.State().Contains(TEXT("state=mount_front")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnAimedTest, "SCBridge.Ladder.Middle.On.AimedInteraction", Flags)
bool FSCLadderMiddleOnAimedTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(DeckRung, DeckFloor);
    F.StandAt(0, 113, DeckFloor, 30);
    const FName Front(TEXT("Front"));
    const FVector Eye = F.Player->GetInteractionOrigin(), View = F.Player->GetViewRotation().Vector();
    auto* Rig = NewObject<USCRigComponent>(F.Ship);
    Rig->SetupAttachment(F.Ship->GetRootComponent());
    Rig->SetWorldLocation(Eye - View * 50);
    Rig->RegisterComponent();
    auto* Box = NewObject<UBoxComponent>(F.Ship);
    Box->SetBoxExtent(FVector(4));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->SetupAttachment(Rig);
    Box->RegisterComponent();
    const FVector Aimed = Eye + View * 100;
    Box->SetWorldLocation(Aimed);
    TestEqual(TEXT("a part without an interaction leaves E to the ladder"), F.Offered(), Front);

    F.Ship->UsableTargets.Add(Box).Points.AddDefaulted();
    TestEqual(TEXT("a usable under the crosshair comes first"), F.Offered(), FName());
    TestFalse(TEXT("E is not the ladder's then"), F.Runtime.Interact(*F.Player));
    F.Ship->UsableTargets.Reset();

    F.Ship->Doors.AddDefaulted_GetRef().Rig = Rig;
    TestEqual(TEXT("a door under the crosshair comes first"), F.Offered(), FName());
    Box->SetWorldLocation(Aimed + FVector(0, 0, 60));
    TestEqual(TEXT("a door that is only near does not"), F.Offered(), Front);
    F.Ship->Doors.Reset();

    FSCLiftPoint& Call = F.Ship->LiftPoints.AddDefaulted_GetRef();
    Call.Local = F.Ship->GetActorTransform().InverseTransformPosition(Aimed);
    Call.RadiusCm = 300;
    TestEqual(TEXT("nor does a call point that is used without looking at it"), F.Offered(), Front);
    Call.ViewAngleLimit = 20;
    TestEqual(TEXT("nor one that is looked at and has nothing to offer"), F.Offered(), Front);
    Call.Panel.Choices.AddDefaulted_GetRef().Name = TEXT("Call");
    TestEqual(TEXT("one that is looked at does"), F.Offered(), FName());
    Call.ViewAngleLimit = 0;
    TestEqual(TEXT("unless it is used without looking at it"), F.Offered(), Front);
    Call.ViewAngleLimit = 20;

    auto* OtherAnchor = NewObject<USceneComponent>(F.Ship);
    OtherAnchor->SetupAttachment(F.Ship->GetRootComponent());
    OtherAnchor->RegisterComponent();
    OtherAnchor->SetRelativeLocation(FVector(-20, 0, DeckFloor));
    auto& Other = F.NewLadder();
    Other.Anchor = OtherAnchor;
    Other.Data = F.Ladder.Data;
    Other.Data.MidEntries.Reset();
    Other.Data.Bottom.WalkRunRadius = FVector2D(1.5, 1.5);
    TestTrue(TEXT("the other ladder's reachable end is still offered"), F.Runtime.CanMount(*F.Player));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffsetTest, "SCBridge.Ladder.Middle.On.RungOffset", Flags)
bool FSCLadderMiddleOffsetTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(16, 400);
    F.Ladder.Rungs.TopOffset = 20;
    F.StandAt(0, 113, 400);
    TestTrue(TEXT("mount from the recorded deck"), F.Runtime.Interact(*F.Player));
    TestTrue(TEXT("the mount's contact includes the mesh offset"), F.Runtime.State().Contains(TEXT("height_cm=300.00")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleNearestTest, "SCBridge.Ladder.Middle.On.Nearest", Flags)
bool FSCLadderMiddleNearestTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(17, 444);
    F.Ladder.Data.MidEntries.Add({TEXT("Front"), 18, 1.25f, 0.f, 35.f, 45.f});
    F.StandAt(0, 113, 444);
    TestTrue(TEXT("mount where both records are within reach"), F.Runtime.Interact(*F.Player));
    TestTrue(TEXT("take the closer rung in the second record"), F.Runtime.State().Contains(TEXT("height_cm=400.00")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleTiltedTest, "SCBridge.Ladder.Middle.On.TiltedDeck", Flags)
bool FSCLadderMiddleTiltedTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(16, 400, false, false, false);
    const FRotator Tilt(-18, 0, 0);
    F.Ship->SetActorRotation(Tilt);
    const FTransform Anchor = F.Ladder.Anchor->GetComponentTransform();
    F.Block(Anchor.TransformPosition(FVector(190, 0, 385)), FVector(90, 150, 15))->SetWorldRotation(Tilt);
    const FVector Feet = Anchor.TransformPosition(FVector(124, 0, 400));
    F.Place(Feet.X, Feet.Z + 6, MOVE_Walking);
    F.Player->SetVehicleRelativeView(180, 0);
    if (!TestTrue(TEXT("the deck's uphill edge does not block the mount"), F.Runtime.Interact(*F.Player))) return false;
    F.Step(35);
    TestTrue(TEXT("the mount reaches the rung"), F.Runtime.State().Contains(TEXT("state=climb")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleWalkingWidthTest, "SCBridge.Ladder.Middle.On.WalkingWidth", Flags)
bool FSCLadderMiddleWalkingWidthTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(16, 400);
    F.Ladder.Data.bIgnoreStaticCollision = true;
    F.StandAt(0, 113, 400);
    if (!TestTrue(TEXT("the unobstructed way is offered"), F.Runtime.CanMount(*F.Player))) return false;
    F.Block(FVector(88, 30, 475), FVector(2, 2, 65));
    TestFalse(TEXT("the walking part of the transfer needs the full capsule width"), F.Runtime.CanMount(*F.Player));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnHatchClosesTest, "SCBridge.Ladder.Middle.On.HatchCloses", Flags)
bool FSCLadderMiddleOnHatchClosesTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(DeckRung, DeckFloor);
    F.Ladder.Data.bIgnoreStaticCollision = true;
    StandAtStart(F, Sides[2]);
    const FVector Standing = F.Player->GetActorLocation();
    TestTrue(TEXT("on from the front"), F.Runtime.Interact(*F.Player));
    F.Step(5);
    F.Block(FVector(42, 0, 305), FVector(34, 34, 6)); // below the deck, where the clip's last part goes down
    F.Step(35);
    TestFalse(TEXT("a hatch that closed below ends the way"), F.Runtime.OwnsMovement());
    TestTrue(TEXT("the player is back where he stood"), F.Player->GetActorLocation().Equals(Standing, 3));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOnHullTest, "SCBridge.Ladder.Middle.On.HullInGrid", Flags)
bool FSCLadderMiddleOnHullTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(DeckRung, DeckFloor);
    StandAtStart(F, Sides[2]);
    F.Ship->HullColliders.Add(F.Block(FVector(77, 0, 415), FVector(4, 4, 95)));
    TestEqual(TEXT("a hull in the way blocks it outside of the physics grid"), F.Offered(), FName());
    // One face that every body on this way goes through, which counts as being in the grid.
    F.Ship->PhysicsGridTriangles = {FVector(-900, -900, 380), FVector(900, -900, 380), FVector(0, 900, 380)};
    F.Ship->PhysicsGridBounds = FBox(FVector(-900, -900, 0), FVector(900));
    TestEqual(TEXT("in the grid the hull does not count, as when he walks"), F.Offered(), FName(TEXT("Front")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffLeftTest, "SCBridge.Ladder.Middle.Off.Left", Flags)
bool FSCLadderMiddleOffLeftTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::Left); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffNearestTest, "SCBridge.Ladder.Middle.Off.Nearest", Flags)
bool FSCLadderMiddleOffNearestTest::RunTest(const FString&)
{
    FSCLadderTestFixture F;
    FString Error;
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, F.Setup(Error))) return false;
    F.BuildMiddleDeck(22, 550, false, true, false);
    F.BuildMiddleDeck(12, 300, false, true, false);
    F.Ladder.Data.StopTop = FVector(2.5);
    if (!TestTrue(TEXT("climb the ladder to within reach of both decks"), F.ClimbTo(310))) return false;
    F.SetClimbingHeight(315);
    TestTrue(TEXT("E starts a transfer"), F.Runtime.Interact(*F.Player));
    F.Step(100);
    TestFalse(TEXT("the transfer returns to walking"), F.Runtime.OwnsMovement());
    TestNearlyEqual(TEXT("the lower, nearer deck is selected"), F.Feet(), 302.4, .5);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffRightTest, "SCBridge.Ladder.Middle.Off.Right", Flags)
bool FSCLadderMiddleOffRightTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::Right); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffOnlyDeckTest, "SCBridge.Ladder.Middle.Off.OnlyDeck", Flags)
bool FSCLadderMiddleOffOnlyDeckTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::OnlyDeck); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffNarrowTest, "SCBridge.Ladder.Middle.Off.Narrow", Flags)
bool FSCLadderMiddleOffNarrowTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::Narrow); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffWallBesideTest, "SCBridge.Ladder.Middle.Off.WallBeside", Flags)
bool FSCLadderMiddleOffWallBesideTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::WallBeside); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffNoDeckTest, "SCBridge.Ladder.Middle.Off.NoDeck", Flags)
bool FSCLadderMiddleOffNoDeckTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::NoDeck); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleOffFromBelowTest, "SCBridge.Ladder.Middle.Off.FromBelow", Flags)
bool FSCLadderMiddleOffFromBelowTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::FromBelow); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleEndsTest, "SCBridge.Ladder.Middle.HighestDeck.Ends", Flags)
bool FSCLadderMiddleEndsTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::Ends); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleEndsBlockedTest, "SCBridge.Ladder.Middle.HighestDeck.Blocked", Flags)
bool FSCLadderMiddleEndsBlockedTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::EndsBlocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleNoEndTest, "SCBridge.Ladder.Middle.HighestDeck.NotRecorded", Flags)
bool FSCLadderMiddleNoEndTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::NoEnd); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMiddleTopExitTest, "SCBridge.Ladder.Middle.HighestDeck.TopExit", Flags)
bool FSCLadderMiddleTopExitTest::RunTest(const FString&) { return RunMiddleDismount(*this, EMiddleExit::TopExit); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMidEntryDefaultsTest, "SCBridge.Ladder.Records.MidEntryDefaults", Flags)
bool FSCLadderMidEntryDefaultsTest::RunTest(const FString&)
{
    const FString Json = TEXT(R"({
        "ladder": {
            "definition": {
                "height":8,
                "autoDismountOnHighestMidPointWhenNoTopAvailable":true,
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
    if (!TestTrue(TEXT("middle-access fixture parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Placement)))
        return false;
    const auto Data = FSCLadderDefinition::Read(*Placement);
    if (!TestTrue(TEXT("the reader keeps both enabled entries"), Data.IsSet() && Data->MidEntries.Num() == 2))
        return false;

    TestTrue(TEXT("the reader keeps that a climb ends at the highest deck"), Data->bEndsAtHighestDeck);
    const FSCLadderMidEntry& Entry = Data->MidEntries[0];
    TestEqual(TEXT("zero radius selects one metre"), Entry.Radius, 1.f);
    TestEqual(TEXT("zero approach angle selects 60 degrees"), Entry.ApproachAngle, 60.f);
    TestEqual(TEXT("zero facing angle selects 45 degrees"), Entry.FacingAngle, 45.f);
    TestEqual(TEXT("zero offset stays zero"), Entry.RadiusOffset, 0.f);
    const FSCLadderMidEntry& Right = Data->MidEntries[1];
    TestEqual(TEXT("authored radius stays set"), Right.Radius, 1.5f);
    TestEqual(TEXT("authored approach angle stays set"), Right.ApproachAngle, 25.f);
    TestEqual(TEXT("authored facing angle stays set"), Right.FacingAngle, 30.f);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMountBlockedTest, "SCBridge.Ladder.Moves.MountBlocked", Flags)
bool FSCLadderMountBlockedTest::RunTest(const FString&) { return RunMove(*this, ECase::MountBlocked); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderRungProfileTest, "SCBridge.Ladder.Moves.RungProfile", Flags)
bool FSCLadderRungProfileTest::RunTest(const FString&) { return RunMove(*this, ECase::RungProfile); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderFineDetailTest, "SCBridge.Ladder.Moves.FineDetail", Flags)
bool FSCLadderFineDetailTest::RunTest(const FString&) { return RunMove(*this, ECase::FineDetail); }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLadderMovingAndFoldingTest, "SCBridge.Ladder.Moves.MovingAndFolding", Flags)
bool FSCLadderMovingAndFoldingTest::RunTest(const FString&) { return RunMove(*this, ECase::MovingAndFolding); }

#endif
