// SCBridge.Rig.PosedBounds: a rig's bounds follow its pose, and a leader-pose follower's follow its leader's bones. The rigs
// have no physics asset, so the engine's bounds are the bind-pose mesh bounds: a seated player's helmet (a follower of the
// body) kept its standing bounds about a metre above the head and was culled (USCRigComponent::CalcBounds). Away from the
// world origin, so world and local bounds differ (the renderer keeps both).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCRigComponent.h"
#include "SCSkeletonBuilder.h"
#include "SCMeshes.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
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
        if (bSkinned)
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
                W.Joints[0] = 1;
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
        TestTrue(TEXT("it stays visible (bounds, LowestVisibleZ and its children read this)"), Bare->IsVisible());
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
