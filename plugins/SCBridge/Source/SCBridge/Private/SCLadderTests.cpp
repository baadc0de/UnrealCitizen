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
        FReferenceSkeleton Ref;
        {
            FReferenceSkeletonModifier Modify(Ref, Skeleton);
            Modify.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
            Modify.Add(FMeshBoneInfo(TEXT("Eye"), TEXT("Eye"), 0), FTransform(FVector(0, 0, 160)));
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
        Action(TEXT("mount_bottom"), 60);
        Action(TEXT("dismount_bottom"), -60);
        Action(TEXT("mount_jump_left"), 0);
        Action(TEXT("mount_jump_right"), 0);
        Action(TEXT("mount_fall_left"), 0);
        Action(TEXT("mount_fall_right"), 0);
        Action(TEXT("slide_enter_left"), 0);
        Action(TEXT("slide_enter_right"), 0);
        Action(TEXT("slide_loop"), 0);
        Action(TEXT("slide_stop_left"), 0);
        Action(TEXT("slide_stop_right"), 0);
        Action(TEXT("slide_dismount"), -60);
        Action(TEXT("look_left"), 0);
        Action(TEXT("look_right"), 0);
        if (!Player->Body->Attach(Kit, Data, Clips, Error)) return false;
        Runtime.Kit = Kit;
        Runtime.Clips = *Clips;
        return true;
    }

    void Place(double X, double FeetZ, EMovementMode Mode)
    {
        Player->SetActorLocation(FVector(X, 0, FeetZ + HalfHeight), false, nullptr, ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(Mode);
    }

    void Step(int32 Frames)
    {
        for (int32 I = 0; I < Frames; ++I) Runtime.Tick(*Player, 1.f / 60);
    }

    bool MountBottom()
    {
        Place(-75, 0, MOVE_Walking);
        if (!Runtime.Interact(*Player)) return false;
        Step(35);
        Player->SetMoveInput(FVector(1, 0, 0));
        Step(60);
        Player->SetMoveInput(FVector::ZeroVector);
        Step(10);
        return Runtime.State().Contains(TEXT("state=climb"));
    }

    bool PoseFollowsRise() const
    {
        const auto& Clip = *Runtime.Clips.FindChecked(TEXT("climb"));
        const double Sample = Runtime.ClimbSample(Clip);
        const double Rise = Runtime.RootMotion(*Player, Clip, float(Sample)).GetLocation().Z;
        return FMath::IsNearlyEqual(Rise, double(FMath::Fmod(Runtime.Height, Runtime.Cycle)), 0.1);
    }

    void Block(FVector At, FVector Extent)
    {
        auto* Box = NewObject<UBoxComponent>(World->SpawnActor<AActor>());
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetWorldLocation(At);
        Box->RegisterComponentWithWorld(World);
    }
};

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSCLadderMovesTest, "SCBridge.Ladder.Moves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FSCLadderMovesTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
    for (const TCHAR* Name : {TEXT("Slide"), TEXT("SlideBlocked"), TEXT("Jump"), TEXT("JumpBlocked"),
         TEXT("Look"), TEXT("MiddleMount"), TEXT("MiddleMountBlocked"), TEXT("MovingAndFolding")})
    {
        Names.Add(Name);
        Commands.Add(Name);
    }
}

bool FSCLadderMovesTest::RunTest(const FString& Case)
{
    FSCLadderTestFixture F;
    FString Error;
    const bool bReady = F.Setup(Error);
    if (!TestTrue(TEXT("synthetic body attaches: ") + Error, bReady)) return false;
    if (Case.StartsWith(TEXT("MiddleMount")))
    {
        const bool bBlocked = Case == TEXT("MiddleMountBlocked");
        F.Place(-135, 340, MOVE_Falling);
        if (bBlocked) F.Block(FVector(-88, 0, 440), FVector(4, 90, 110));
        TestEqual(TEXT("middle approach accepts only a clear path"), F.Runtime.Interact(*F.Player), !bBlocked);
        if (!bBlocked)
        {
            TestTrue(TEXT("airborne get-on fragment"), F.Runtime.State().Contains(TEXT("state=mount_fall")));
            F.Step(35);
            TestTrue(TEXT("middle mount hands over to climb"), F.Runtime.State().Contains(TEXT("state=climb")));
        }
        return !HasAnyErrors();
    }

    if (!TestTrue(TEXT("climbing from the bottom"), F.MountBottom())) return false;
    TestTrue(TEXT("climb pose follows the clip's root rise"), F.PoseFollowsRise());
    const FVector Before = F.Player->GetActorLocation();
    if (Case.StartsWith(TEXT("Slide")))
    {
        const bool bBlocked = Case == TEXT("SlideBlocked");
        if (bBlocked) F.Block(FVector(-42, 0, Before.Z - F.HalfHeight - 33), FVector(80, 80, 4));
        F.Player->HoldMoveInput(FVector(-1, 0, 0), 2.f, true);
        F.Step(20);
        TestTrue(TEXT("slide plays its authored entry or loop"), F.Runtime.State().Contains(TEXT("state=slide")));
        F.Step(180);
        if (bBlocked)
            TestTrue(TEXT("capsule stays above the hatch"), F.Runtime.OwnsMovement() && F.Player->GetActorLocation().Z > Before.Z - 38);
        else
            TestFalse(TEXT("bottom slide exits onto the floor"), F.Runtime.OwnsMovement());
    }
    else if (Case.StartsWith(TEXT("Jump")))
    {
        const bool bBlocked = Case == TEXT("JumpBlocked");
        if (bBlocked) F.Block(Before - FVector(70, 0, 0), FVector(3, 100, 150));
        F.Player->HandleAction(ESCFirstPersonAction::Up, true);
        auto* Move = F.Player->GetCharacterMovement();
        TestEqual(TEXT("jump only releases onto a clear path"), Move->IsFalling(), !bBlocked);
        if (!bBlocked) TestTrue(TEXT("movement owns an outward, upward launch"), Move->Velocity.X < 0 && Move->Velocity.Z > 0);
    }
    else if (Case == TEXT("Look"))
    {
        F.Runtime.ApplyLook(*F.Player, FVector2D(700, 0));
        F.Step(35);
        TestTrue(TEXT("stationary look samples the authored pose"), F.Runtime.State().Contains(TEXT("state=look")));
        TestNearlyEqual(TEXT("look clamps to the record"), F.Player->GetControlRotation().Yaw, 80.0);
        TestTrue(TEXT("look keeps the capsule on the same rung"), F.Player->GetActorLocation().Equals(Before));
        F.Player->SetMoveInput(FVector(1, 0, 0));
        F.Step(80);
        TestTrue(TEXT("climb resumes after looking back"), F.Player->GetActorLocation().Z > Before.Z);
    }
    else
    {
        F.Ship->AddActorWorldOffset(FVector(150, 0, 40));
        F.Step(1);
        TestTrue(TEXT("ship carries an attached climber"), F.Player->GetActorLocation().Equals(Before + FVector(150, 0, 40)));
        F.Ladder.Anchor->SetRelativeRotation(FRotator(45, 0, 0));
        F.Step(1);
        TestFalse(TEXT("folding ladder releases movement"), F.Runtime.OwnsMovement());
        TestTrue(TEXT("folding ladder restores capsule collision"), F.Player->GetCapsuleComponent()->IsCollisionEnabled());
    }
    return !HasAnyErrors();
}
#endif
