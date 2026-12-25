// SCBridge.Rig.PosedBounds: a rig's bounds follow its pose, and a leader-pose follower's follow its leader's bones. The rigs
// have no physics asset, so the engine's bounds are the bind-pose mesh bounds: a seated player's helmet (a follower of the
// body) kept its standing bounds about a metre above the head and was culled (USCRigComponent::CalcBounds). Away from the
// world origin, so world and local bounds differ (the renderer keeps both).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "SCSkeletonBuilder.h"
#include "SCMeshes.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "StaticMeshAttributes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigPosedBounds, "SCBridge.Rig.PosedBounds",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigPosedBounds::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AActor* Owner = World->SpawnActor<AActor>();
    auto* Root = NewObject<USceneComponent>(Owner, TEXT("Root"));
    Owner->SetRootComponent(Root);
    Root->RegisterComponent();
    Owner->SetActorLocation(FVector(100000, 50000, 3000)); // far from the origin
    auto MakeRig = [&](const TCHAR* Name) -> USCRigComponent* {
        FSCDerivedMesh Data;
        FSCRigNode Base;
        Base.SourceName = TEXT("Root");
        Data.RigNodes.Add(Base);
        FSCRigNode Head;
        Head.SourceName = TEXT("Head");
        Head.Parent = 0;
        Data.RigNodes.Add(Head);
        USkeleton* Skeleton = nullptr;
        USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, Owner, Skeleton);
        FString Error;
        if (!TestTrue(FString(Name) + TEXT(" rig builds: ") + Error, Mesh && FSCSkeletalMeshImporter::Build(Data, Mesh, Error))) return nullptr;
        auto* Rig = NewObject<USCRigComponent>(Owner, Name);
        Rig->SetupAttachment(Root);
        Owner->AddInstanceComponent(Rig);
        Rig->SetSkeletalMesh(Mesh);
        Rig->RegisterComponent();
        Rig->ResetPose();
        // Geometry of 20 cm around the last bone (the head) in the bind pose.
        const FVector BindHead = Rig->GetComponentSpaceTransforms().Last().GetLocation();
        Mesh->SetImportedBounds(FBoxSphereBounds(FBox(BindHead - FVector(10), BindHead + FVector(10))));
        return Rig;
    };
    USCRigComponent* Leader = MakeRig(TEXT("Body"));
    USCRigComponent* Follower = MakeRig(TEXT("Helmet"));
    if (Leader && Follower && TestTrue(TEXT("rig has a child bone"), Leader->LocalPose.Num() >= 2))
    {
        Follower->SetLeaderPoseComponent(Leader, true);
        // The head posed 5 m below its bind place: far outside the bind-pose bounds.
        Leader->LocalPose.Last().SetTranslation(Leader->LocalPose.Last().GetTranslation() + FVector(0, 0, -500));
        Leader->RefreshBoneTransforms();
        const FVector HeadLocal = Leader->GetComponentSpaceTransforms().Last().GetLocation();
        const FVector HeadWorld = Leader->GetComponentTransform().TransformPosition(HeadLocal);
        TestTrue(TEXT("the leader's bounds hold its posed head"), Leader->Bounds.GetBox().IsInsideOrOn(HeadWorld));
        TestTrue(TEXT("the follower's bounds hold the posed head"), Follower->Bounds.GetBox().IsInsideOrOn(HeadWorld));
        TestTrue(TEXT("the follower's local bounds hold it too (component space)"),
                 Follower->CalcBounds(FTransform::Identity).GetBox().IsInsideOrOn(HeadLocal));
        // Back in the bind pose the bounds shrink back with it (no stale growth).
        Leader->ResetPose();
        TestFalse(TEXT("bind pose: the old head position is outside the leader's bounds again"), Leader->Bounds.GetBox().IsInsideOrOn(HeadWorld));
        TestFalse(TEXT("bind pose: and outside the follower's"), Follower->Bounds.GetBox().IsInsideOrOn(HeadWorld));
    }
    World->DestroyWorld(false);
    return true;
}
#endif

// VIEW-3: a rig that only carries a skeleton takes no render state (the engine warned "Invalid Lod 0 for Rendering Asset"
// for each, 2072 times in one c2_hangar launch), and nothing else about it changes: it stays registered and visible, and
// its pose still moves its attached children and its bounds. A rig with skinned triangles renders as before.
// Under -nullrhi no component has a render state, so this checks the rule (ShouldCreateRenderState); that the warnings
// are gone is checked in a launch with a real RHI (the PR's record).
#if WITH_DEV_AUTOMATION_TESTS
/** A flat triangle of 100 cm legs at the origin, skinned to one bone of a rig of two nodes. */
static void AddSkinnedTriangle(FSCDerivedMesh& Data, int32 Node)
{
    Data.MaterialNames.Add(TEXT("Synthetic"));
    Data.GltfToRig.Add(0, 0);
    Data.GltfToRig.Add(1, 1);
    FStaticMeshAttributes A(Data.Description);
    A.Register();
    A.GetVertexInstanceUVs().SetNumChannels(2);
    const auto Group = Data.Description.CreatePolygonGroup();
    TArray<FVertexInstanceID> Corners;
    for (int32 I = 0; I < 3; ++I)
    {
        const auto V = Data.Description.CreateVertex();
        A.GetVertexPositions()[V] = FVector3f(I == 1 ? 100 : 0, I == 2 ? 100 : 0, 0);
        FSCVertexWeights W;
        W.Joints[0] = Node;
        W.Weights[0] = 1;
        Data.SkinWeights.Add(V, W);
        const auto VI = Data.Description.CreateVertexInstance(V);
        Corners.Add(VI);
        A.GetVertexInstanceNormals()[VI] = FVector3f(0, 0, 1);
        A.GetVertexInstanceTangents()[VI] = FVector3f(1, 0, 0);
        A.GetVertexInstanceBinormalSigns()[VI] = 1;
        A.GetVertexInstanceColors()[VI] = FVector4f(1, 1, 1, 1);
    }
    Data.Description.CreateTriangle(Group, Corners);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigRenderState, "SCBridge.Rig.RenderState",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigRenderState::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    AActor* Owner = World->SpawnActor<AActor>();
    auto* Root = NewObject<USceneComponent>(Owner, TEXT("Root"));
    Owner->SetRootComponent(Root);
    Root->RegisterComponent();
    auto MakeRig = [&](const TCHAR* Name, bool bSkinned) -> USCRigComponent* {
        FSCDerivedMesh Data;
        FSCRigNode Base;
        Base.SourceName = TEXT("Root");
        Data.RigNodes.Add(Base);
        FSCRigNode Tip;
        Tip.SourceName = TEXT("Tip");
        Tip.Parent = 0;
        Tip.Local = FTransform(FVector(0, 0, 100));
        Data.RigNodes.Add(Tip);
        if (bSkinned) AddSkinnedTriangle(Data, 1);
        USkeleton* Skeleton = nullptr;
        USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, Owner, Skeleton);
        FString Error;
        if (!TestTrue(FString(Name) + TEXT(" rig builds: ") + Error, Mesh && FSCSkeletalMeshImporter::Build(Data, Mesh, Error))) return nullptr;
        auto* Rig = NewObject<USCRigComponent>(Owner, Name);
        Rig->SetupAttachment(Root);
        Owner->AddInstanceComponent(Rig);
        Rig->SetSkeletalMesh(Mesh);
        Rig->RegisterComponent();
        Rig->ResetPose();
        return Rig;
    };
    USCRigComponent* Bare = MakeRig(TEXT("Door"), false);
    USCRigComponent* Skinned = MakeRig(TEXT("Hatch"), true);
    if (Bare && Skinned)
    {
        TestFalse(TEXT("a skeleton-only rig has no render geometry"), Bare->HasRenderGeometry());
        TestFalse(TEXT("a skeleton-only rig takes no render state"), Bare->ShouldCreateRenderState());
        TestTrue(TEXT("it stays registered"), Bare->IsRegistered());
        TestTrue(TEXT("it stays visible (its bounds and its children read this)"), Bare->IsVisible());
        TestTrue(TEXT("a rig with skinned triangles has render geometry"), Skinned->HasRenderGeometry());
        TestTrue(TEXT("a rig with skinned triangles takes a render state"), Skinned->ShouldCreateRenderState());

        // A panel on the skeleton-only rig's last bone, and a follower of that rig, move with its pose as before.
        const FName Bone = Bare->GetBoneName(Bare->GetNumBones() - 1);
        auto* Child = NewObject<USceneComponent>(Owner, TEXT("Panel"));
        Child->SetupAttachment(Bare, Bone);
        Child->RegisterComponent();
        Skinned->SetLeaderPoseComponent(Bare, true);
        const FVector ChildBefore = Child->GetComponentLocation();
        const FBox FollowerBefore = Skinned->Bounds.GetBox();
        Bare->LocalPose.Last().SetTranslation(Bare->LocalPose.Last().GetTranslation() + FVector(300, 0, 0));
        Bare->RefreshBoneTransforms();
        TestTrue(TEXT("the child on its bone moved with the pose"), Child->GetComponentLocation().Equals(ChildBefore + FVector(300, 0, 0), 0.01));
        TestTrue(TEXT("its follower's bounds followed"), Skinned->Bounds.GetBox().Max.X > FollowerBefore.Max.X + 250);
        TestTrue(TEXT("the pose refresh left it visible and out of the scene"), !Bare->ShouldCreateRenderState() && Bare->IsVisible());
    }
    World->DestroyWorld(false);
    return true;
}
#endif

// SCBridge.Rig.RestHeight: a ship rests on its lowest surface, whatever its rig's bounds say. The C2's root rig has no
// geometry, and its landing gear bones turn about hinges far from the ship's origin: the rig's bounds (the empty box at the
// origin moved by every bone) reach far below the gear, and the ship was set down about 18 m above the floor. A rig with
// some skin of its own has the same loose bounds, and must not hide a lower part of the ship either.
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRigRestHeight, "SCBridge.Rig.RestHeight",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRigRestHeight::RunTest(const FString&)
{
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")); // 100 cm, its origin in the middle
    if (!TestNotNull(TEXT("the engine's cube loads"), Cube)) return false;
    for (const bool bSkinned : {false, true})
    {
        const FString Case = bSkinned ? TEXT("rig with skin: ") : TEXT("skeleton only: ");
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
        FSCDerivedMesh Data;
        FSCRigNode Base;
        Base.SourceName = TEXT("Root");
        Data.RigNodes.Add(Base);
        FSCRigNode Hinge;
        Hinge.SourceName = TEXT("Gear");
        Hinge.Parent = 0;
        Hinge.Local = FTransform(FVector(3000, 0, 0));
        Data.RigNodes.Add(Hinge);
        FString Error;
        if (bSkinned)
        {
            // The ship's own skin: at the origin's height, on the root bone; no vertex hangs on the gear bone.
            AddSkinnedTriangle(Data, 0);
            TestTrue(Case + TEXT("its collision derives: ") + Error, FSCSkeletalMeshImporter::DeriveCollision(Data, Error));
        }
        USkeleton* Skeleton = nullptr;
        USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, Ship, Skeleton);
        if (TestTrue(Case + TEXT("the skeleton builds: ") + Error, Mesh && FSCSkeletalMeshImporter::Build(Data, Mesh, Error)))
        {
            auto* Rig = NewObject<USCRigComponent>(Ship, TEXT("Skeleton"));
            Rig->SetupAttachment(Ship->GetRootComponent());
            Ship->AddInstanceComponent(Rig);
            Rig->SetSkeletalMesh(Mesh);
            TestEqual(Case + TEXT("has a surface"), Rig->InitializeCollision(Data), bSkinned);
            Rig->RegisterComponent();
            Rig->ResetPose();
            auto* Foot = NewObject<UStaticMeshComponent>(Ship, TEXT("Foot"));
            Foot->SetStaticMesh(Cube);
            Foot->SetupAttachment(Rig, Rig->GetBoneName(Rig->GetNumBones() - 1)); // the hinge: the builder puts a root bone first
            Foot->SetRelativeLocation(FVector(0, 0, -100));
            Ship->AddInstanceComponent(Foot);
            Foot->RegisterComponent();
            FString Part;
            TestEqual(Case + TEXT("in the bind pose the ship rests on its foot"), Ship->LowestVisibleZ(&Part), -150.0, 0.1);

            // The gear bone turned a quarter about its hinge: the foot (100 cm below it) swings level with it.
            Rig->LocalPose.Last().SetRotation(FQuat(FVector::YAxisVector, UE_DOUBLE_HALF_PI));
            Rig->RefreshBoneTransforms();
            TestTrue(Case + TEXT("the rig's own bounds reach far below or above the ship"), Rig->Bounds.GetBox().GetSize().Z > 2900);
            TestEqual(Case + TEXT("the ship still rests on its foot"), Ship->LowestVisibleZ(&Part), -50.0, 0.1);
            TestTrue(Case + TEXT("and the foot is the part named: ") + Part, Part.StartsWith(TEXT("Foot")));
            Rig->LocalPose.Last().SetRotation(FQuat(FVector::YAxisVector, -UE_DOUBLE_HALF_PI)); // the other way: the box goes to the other side
            Rig->RefreshBoneTransforms();
            TestEqual(Case + TEXT("and when it turns the other way"), Ship->LowestVisibleZ(&Part), -50.0, 0.1);

            // The foot out of the way, above the ship: the skin is what is left to rest on.
            Foot->SetRelativeLocation(FVector(1000, 0, 0)); // along the turned bone's axis, up
            if (bSkinned) TestEqual(Case + TEXT("with the foot up it rests on its skin"), Ship->LowestVisibleZ(&Part), 0.0, 0.1);
        }
        World->DestroyWorld(false);
    }
    return true;
}
#endif
