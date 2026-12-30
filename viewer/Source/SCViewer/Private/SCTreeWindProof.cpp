#if WITH_EDITOR

#include "SCImporter.h"
#include "SCMeshImporter.h"
#include "SCPackageReader.h"
#include "SCTreeSkeleton.h"
#include "SCTreeWindFit.h"
#include "SCVehicle.h"
#include "SCViewerPawn.h"
#include "SCViewerSubsystem.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderBuilder.h"
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "DynamicRHI.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Rendering/NaniteResourceData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkinnedAssetCompiler.h"
#include "UnrealClient.h"
#include "UObject/SavePackage.h"

namespace
{
struct FProof
{
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<UInstancedStaticMeshComponent> Still;
    TWeakObjectPtr<UInstancedSkinnedMeshComponent> Moving;
    TWeakObjectPtr<UInstancedSkinnedMeshComponent> Near;
    TWeakObjectPtr<UInstancedSkinnedMeshComponent> Leaf;
    TWeakObjectPtr<UAnimSequenceTransformProviderDataInstance> WindClips;
    int32 Track = INDEX_NONE;
    int32 SlidingTrack = INDEX_NONE;
    int32 BeforeRollTrack = INDEX_NONE;
    float PeakTime = 0.f;
    FVector Direction = FVector::ForwardVector;
    FString Folder;
};
FProof Proof;

bool Wind(UWorld& World, float Speed)
{
    auto* MPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/SCBridge/Materials/MPC_SCWind.MPC_SCWind"));
    if (!MPC) return false;
    auto* Values = World.GetParameterCollectionInstance(MPC);
    FLinearColor Vector;
    if (!Values->GetVectorParameterValue(TEXT("Wind"), Vector)) return false;
    Proof.Direction = FVector(Vector.R, Vector.G, Vector.B).GetSafeNormal();
    Vector.A = Speed;
    if (!Values->SetVectorParameterValue(TEXT("Wind"), Vector)) return false;
    if (auto* Clips = Proof.WindClips.Get())
    {
        FAnimSequenceTrackAutoPlayData Playback;
        Playback.SequenceIndex = Speed == 6.f ? 1 : Speed == 10.f ? 2 : 0;
        Playback.LoopMode = EAnimSequenceTrackLoopMode::Loop;
        if (!Clips->SetAutoPlayData(Proof.Track, 0, Playback)) return false;
        if (Proof.BeforeRollTrack != INDEX_NONE)
        {
            if (Playback.SequenceIndex) Playback.SequenceIndex += 3;
            if (!Clips->SetAutoPlayData(Proof.BeforeRollTrack, 0, Playback)) return false;
        }
    }
    UE_LOGF(LogTemp, Display, "TREEWIND speed=%.1f x=%.5f y=%.5f z=%.5f", Speed, Proof.Direction.X, Proof.Direction.Y, Proof.Direction.Z);
    return true;
}

bool Load(UWorld& World, const FString& PackageRoot, const FString& Folder, FString& Error, bool bLeafProof, bool bPinFeet)
{
    if (IFileManager::Get().FileExists(*(Folder / TEXT("Tree.uasset"))))
    {
        Error = TEXT("use a scratch folder without a previously saved Tree.uasset");
        return false;
    }
    FSCFolderPackageSource Source(PackageRoot);
    FSCSceneManifest Manifest;
    if (!FSCPackageReader::Read(Source, Manifest, Error)) return false;
    if (Manifest.Interiors.Num() != 1 || Manifest.Interiors[0].Placements.Num() != 1)
    {
        Error = TEXT("the witness package must place exactly one tree");
        return false;
    }
    const auto& Placement = Manifest.Interiors[0].Placements[0];
    const FSCMaterialSet* Sets[] = {Manifest.Materials.FindByPredicate([&](const FSCMaterialSet& M) { return M.Path == Placement.MaterialSidecar; })};
    FSCDerivedMesh Derived;
    SCTreeSkeleton::FTree Tree;
    if (!FSCMeshImporter::Derive(Source, Placement.MeshAsset, Derived, Error, Sets, nullptr, nullptr, &Tree, 64, 160)) return false;
    if (!Derived.bVoxelizePlant || Tree.Bones.FilterByPredicate([](const auto& Bone) { return Bone.bSpray; }).IsEmpty())
    {
        Error = FString::Printf(TEXT("the witness came back with %d bones and voxel eligibility %d"), Tree.Bones.Num(), Derived.bVoxelizePlant);
        return false;
    }
    UE_LOGF(LogTemp, Display, "TREEPROOF derived bones=%d triangles=%d parts=%d", Tree.Bones.Num(),
        Derived.Description.Triangles().Num(), Tree.Parts.Num());

    FSCImportOptions Options;
    Options.World = &World;
    Options.bPublish = false;
    Options.bBuildCollision = false;
    Options.bImportClips = false;
    FSCImportResult Result;
    if (!FSCImporter::Import(Source, Options, Result) || !Result.Vehicle.IsValid())
    {
        Error = Result.Error;
        return false;
    }
    TInlineComponentArray<UStaticMeshComponent*> Components(Result.Vehicle.Get());
    const auto* Original = Components.FindByPredicate([](const UStaticMeshComponent* C) {
        return C->IsVisible() && C->GetStaticMesh() && C->GetStaticMesh()->HasValidNaniteData();
    });
    if (!Original || !Wind(World, 0.f))
    {
        Error = TEXT("could not find the static tree or its wind collection");
        return false;
    }

    SCTreeWindFit::FFit Fit;
    if (!SCTreeWindFit::Measure(Derived, Tree, **Original, Proof.Direction, Fit, bLeafProof, bPinFeet))
    {
        Error = TEXT("could not fit the skeletal motion to the measured material wind");
        return false;
    }

    IFileManager::Get().MakeDirectory(*Folder, true);
    FPackageName::RegisterMountPoint(TEXT("/TreeProof/"), Folder / TEXT(""));
    UPackage* Asset = CreatePackage(TEXT("/TreeProof/Tree"));
    auto* Skinned = SCTreeWindFit::BuildMesh(*Asset, TEXT("Tree"), Derived, Tree, **Original, Error);
    if (!Skinned) return false;
    auto* Triangles = DuplicateObject<USkeletalMesh>(Skinned, Asset, TEXT("TreeTriangles"));
    FMeshNaniteSettings TriangleSettings = Skinned->GetNaniteSettings();
    TriangleSettings.ShapePreservation = ENaniteShapePreservation::PreserveArea;
    Triangles->SetNaniteSettings(TriangleSettings);
    Triangles->Build();
    FSkinnedAssetCompilingManager::Get().FinishCompilation(TArray<USkinnedAsset*>{Triangles});
    const auto* NearRender = Triangles->GetResourceForRendering();
    if (!NearRender || !NearRender->HasValidNaniteData() || NearRender->NaniteResourcesPtr->VoxelMaterialsMask)
    {
        Error = TEXT("the near proof requires a triangle-only Nanite mesh");
        return false;
    }
    USkeletalMesh* LeafMesh = nullptr;
    UMaterialInterface* LeafMaster = nullptr;
    if (bLeafProof)
    {
        FSCDerivedMesh LeafGeometry;
        SCTreeSkeleton::FTree LeafTree;
        if (!FSCMeshImporter::Derive(Source, Placement.MeshAsset, LeafGeometry, Error, Sets, nullptr, nullptr, &LeafTree, 64, 160,
            FSCMeshImporter::ELeafTurn::Crown))
            return false;
        LeafMaster = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Vegetation_LeafTurn.M_SC_Vegetation_LeafTurn"));
        if (!LeafMaster)
        {
            Error = TEXT("generate the leaf proof material before loading the witness");
            return false;
        }
        const SCTreeWindFit::FLeafTurn LeafTurn{*LeafMaster, Sets[0], Proof.Direction};
        if (!LeafTurn.Check(LeafGeometry, Error)) return false;
        LeafMesh = SCTreeWindFit::BuildMesh(*Asset, TEXT("TreeLeafRotation"), LeafGeometry, LeafTree, **Original, Error, &LeafTurn);
        if (!LeafMesh) return false;
    }
    FSavePackageArgs Save;
    Save.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(Asset, Skinned, *(Folder / TEXT("Tree.uasset")), Save))
    {
        Error = TEXT("saving the skeletal proof asset failed");
        return false;
    }

    auto* Actor = World.SpawnActor<AActor>();
    auto* Still = NewObject<UInstancedStaticMeshComponent>(Actor);
    auto* Moving = NewObject<UInstancedSkinnedMeshComponent>(Actor);
    auto* Near = NewObject<UInstancedSkinnedMeshComponent>(Actor);
    auto* Leaf = bLeafProof ? NewObject<UInstancedSkinnedMeshComponent>(Actor) : nullptr;
    Actor->SetRootComponent(Still);
    Moving->SetupAttachment(Still);
    Near->SetupAttachment(Still);
    Actor->AddInstanceComponent(Still);
    Actor->AddInstanceComponent(Moving);
    Actor->AddInstanceComponent(Near);
    Still->SetStaticMesh((*Original)->GetStaticMesh());
    Moving->SetSkinnedAssetAndUpdate(Skinned);
    Near->SetSkinnedAssetAndUpdate(Triangles);
    if (Leaf)
    {
        Leaf->SetupAttachment(Still);
        Actor->AddInstanceComponent(Leaf);
        Leaf->SetSkinnedAssetAndUpdate(LeafMesh);
    }
    auto* Builder = UAnimSequenceTransformProviderBuilder::MakeBuilder(Skinned);
    for (int32 ClipIndex = 0; ClipIndex < UE_ARRAY_COUNT(Fit.Tracks) + 1 + (bLeafProof ? UE_ARRAY_COUNT(Fit.BeforeRoll) : 0); ++ClipIndex)
    {
        FAnimSequenceTransformProviderSequence Clip;
        Clip.Sequence = SCTreeWindFit::Sequence(*Skinned, *Moving, Fit, ClipIndex - 1);
        Builder->AddSequence(Clip);
    }
    FAssetCompilingManager::Get().FinishAllCompilation();
    TArray<FText> ClipErrors;
    auto* WindClips = Builder->Build(Moving, ClipErrors);
    if (!WindClips)
    {
        Error = ClipErrors.IsEmpty() ? TEXT("could not build the shared wind track") : ClipErrors[0].ToString();
        return false;
    }
    Proof.Track = WindClips->AllocateTrack();
    Proof.SlidingTrack = WindClips->AllocateTrack();
    Proof.BeforeRollTrack = bLeafProof ? WindClips->AllocateTrack() : INDEX_NONE;
    Proof.PeakTime = float(Fit.PeakFrame) / SCTreeWindFit::FrameRate;
    Proof.WindClips = WindClips;
    Moving->SetTransformProvider(WindClips);
    Near->SetTransformProvider(WindClips);
    if (Leaf) Leaf->SetTransformProvider(WindClips);
    if (!Wind(World, 0.f))
    {
        Error = TEXT("could not start the shared wind track");
        return false;
    }
    Still->SetEvaluateWorldPositionOffset(false);
    Moving->SetEvaluateWorldPositionOffset(false);
    Near->SetEvaluateWorldPositionOffset(true);
    Near->SetVisibility(false);
    Still->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Moving->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Near->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    for (int32 Slot = 0; Slot < (*Original)->GetNumMaterials(); ++Slot)
    {
        auto* Material = (*Original)->GetMaterial(Slot);
        Still->SetMaterial(Slot, Material);
        Moving->SetMaterial(Slot, Material);
        float Flexibility;
        if (Material && Material->GetScalarParameterValue(FName(TEXT("Wind_AssetFlexibiliy")), Flexibility))
        {
            auto* Flutter = Near->CreateDynamicMaterialInstance(Slot, Material);
            // The material's push vanishes at zero asset flexibility. Flutter uses its own authored channels.
            Flutter->SetScalarParameterValue(TEXT("Wind_AssetFlexibiliy"), 0.f);
        }
        else Near->SetMaterial(Slot, Material);
        if (Leaf)
        {
            if (LeafMesh->GetMaterials()[Slot].MaterialInterface == LeafMaster)
            {
                auto* Instance = Leaf->CreateDynamicMaterialInstance(Slot, LeafMaster);
                if (auto* SourceMaterial = Cast<UMaterialInstance>(Material))
                    Instance->CopyInterpParameters(SourceMaterial);
            }
            else Leaf->SetMaterial(Slot, Material);
        }
    }
    Still->AddInstance(FTransform(Proof.Direction * -700.));
    Moving->AddInstance(FTransform(Proof.Direction * 700.), Proof.Track);
    Near->AddInstance(bLeafProof ? FTransform::Identity : FTransform(Proof.Direction * 700.),
        bLeafProof ? Proof.BeforeRollTrack : Proof.Track);
    Still->RegisterComponent();
    Moving->RegisterComponent();
    Near->RegisterComponent();
    if (Leaf)
    {
        Leaf->SetEvaluateWorldPositionOffset(true);
        Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Leaf->SetVisibility(false);
        Leaf->AddInstance(FTransform::Identity, Proof.Track);
        Leaf->RegisterComponent();
    }
    // Keep the material instances' imported textures alive, and hide the source placement.
    for (auto* C : Components) C->SetVisibility(false);
    Proof.Actor = Actor;
    Proof.Still = Still;
    Proof.Moving = Moving;
    Proof.Near = Near;
    Proof.Leaf = Leaf;
    Proof.Folder = Folder;
    UE_LOGF(LogTemp, Display, "TREEPROOF ready bones=%d triangles=%d voxel_mask=%llu", Tree.Bones.Num(), Derived.Description.Triangles().Num(),
        Skinned->GetResourceForRendering()->NaniteResourcesPtr->VoxelMaterialsMask);
    UE_LOGF(LogTemp, Display, "TREEPROOF voxel_bytes=%lld triangle_bytes=%lld",
        int64(Skinned->GetResourceSizeBytes(EResourceSizeMode::Exclusive)), int64(Triangles->GetResourceSizeBytes(EResourceSizeMode::Exclusive)));
    return true;
}

void Start(const TArray<FString>& Args, UWorld* World)
{
    if (!World || Args.Num() < 2 || Args.Num() > 3 || Proof.Actor.IsValid()) return;
    const TWeakObjectPtr<UWorld> Weak(World);
    const FString Root = FPaths::ConvertRelativePathToFull(Args[0]);
    const FString Folder = FPaths::ConvertRelativePathToFull(Args[1]);
    const bool bPinFeet = Args.Num() == 3 && Args[2] == TEXT("anchored-leaves");
    const bool bLeafProof = bPinFeet || (Args.Num() == 3 && Args[2] == TEXT("leaves"));
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Root, Folder, bLeafProof, bPinFeet](float) {
        FString Error;
        if (Weak.IsValid() && !Load(*Weak.Get(), Root, Folder, Error, bLeafProof, bPinFeet)) UE_LOGF(LogTemp, Error, "TREEPROOF failed %ls", *Error);
        return false;
    }));
}

void SetPose(int32 Track, int32 Clip, float Seconds)
{
    if (auto* Clips = Proof.WindClips.Get())
    {
        FAnimSequenceTrackManualData Playback;
        Playback.SequenceIndex = Clip;
        Playback.Position = Seconds;
        Playback.LoopMode = EAnimSequenceTrackLoopMode::Clamp;
        Clips->SetManualData(Track, 0, Playback);
    }
}

void Peak(const TArray<FString>&, UWorld*)
{
    SetPose(Proof.Track, 2, Proof.PeakTime);
}

void Pose(const TArray<FString>& Args, UWorld*)
{
    int32 Clip, Frame;
    if (Args.Num() != 2 || !LexTryParseString(Clip, *Args[0]) || !LexTryParseString(Frame, *Args[1])
        || Frame < 0 || (Clip != 1 && Clip != 2)) return;
    const float Seconds = float(Frame) / SCTreeWindFit::FrameRate;
    SetPose(Proof.Track, Clip, Seconds);
    if (Proof.BeforeRollTrack != INDEX_NONE) SetPose(Proof.BeforeRollTrack, Clip + 3, Seconds);
    if (Proof.Still.IsValid() && !Proof.Still->IsVisible() && Proof.Moving.IsValid() && Proof.Moving->IsVisible())
        SetPose(Proof.SlidingTrack, 3, Seconds);
}

void Near(const TArray<FString>& Args, UWorld*)
{
    if (!Proof.Still.IsValid() || !Proof.Moving.IsValid() || !Proof.Near.IsValid() || Args.Num() != 1) return;
    const bool bClose = Args[0] == TEXT("1");
    Proof.Still->SetVisibility(!bClose);
    Proof.Moving->SetVisibility(!bClose);
    Proof.Near->SetVisibility(bClose);
    if (Proof.Leaf.IsValid()) Proof.Leaf->SetVisibility(false);
}

void Leaves(const TArray<FString>& Args, UWorld*)
{
    if (!Proof.Leaf.IsValid() || !Proof.Near.IsValid() || Args.Num() != 1) return;
    Proof.Still->SetVisibility(false);
    Proof.Moving->SetVisibility(false);
    Proof.Near->SetVisibility(Args[0] == TEXT("old"));
    Proof.Leaf->SetVisibility(Args[0] == TEXT("new"));
}

void Compare(const TArray<FString>& Args, UWorld*)
{
    if (!Proof.Still.IsValid() || !Proof.Moving.IsValid() || Args.Num() != 1) return;
    const bool bSliding = Args[0] == TEXT("sliding");
    if (bSliding == !Proof.Still->IsVisible()) return;
    Proof.Still->SetVisibility(!bSliding);
    Proof.Moving->ClearInstances();
    Proof.Moving->AddInstance(FTransform(Proof.Direction * 700.), Proof.Track);
    if (bSliding) Proof.Moving->AddInstance(FTransform(Proof.Direction * -700.), Proof.SlidingTrack);
}

void Meadow(const TArray<FString>&, UWorld* World)
{
    if (!World || !Proof.Actor.IsValid()) return;
    auto* Slab = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_Ground.M_SC_Ground"));
    auto* Grey = LoadObject<UTexture2D>(nullptr, TEXT("/SCBridge/Materials/Textures/T_SC_GreyLinear.T_SC_GreyLinear"));
    if (!Slab || !Material || !Grey) return;
    auto* Ground = NewObject<UStaticMeshComponent>(Proof.Actor.Get());
    Ground->SetStaticMesh(Slab);
    auto* Surface = Ground->CreateDynamicMaterialInstance(0, Material);
    // The ground's albedo overlay saturates with its default white texture.
    for (int32 Layer = 1; Layer <= 4; ++Layer)
        Surface->SetTextureParameterValue(FName(*FString::Printf(TEXT("Color%d"), Layer)), Grey);
    const FLinearColor MeadowColor(.033f, .125f, .01f);
    Surface->SetVectorParameterValue(TEXT("GroundColor"), MeadowColor);
    Surface->SetVectorParameterValue(TEXT("BedrockColor"), MeadowColor);
    Ground->SetupAttachment(Proof.Actor->GetRootComponent());
    Ground->SetRelativeLocation(FVector(0, 0, -50));
    Ground->SetRelativeScale3D(FVector(60000., 60000., 1.));
    Ground->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Ground->SetCastShadow(false);
    Proof.Actor->AddInstanceComponent(Ground);
    Ground->RegisterComponent();
    for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
        if (It->GetComponentsBoundingBox().GetSize().Z < 1000.) It->SetActorHiddenInGame(true);
}

void Lens(const TArray<FString>& Args, UWorld* World)
{
    float Fov;
    if (!World || Args.Num() != 1 || !LexTryParseString(Fov, *Args[0]) || Fov < 15.f || Fov > 120.f) return;
    if (auto* Viewer = USCViewerSubsystem::Get(World))
        if (auto* Pawn = Viewer->GetViewerPawn()) Pawn->Camera->SetFieldOfView(Fov);
}

void Speed(const TArray<FString>& Args, UWorld* World)
{
    float MetersPerSecond = 0.f;
    if (!World || Args.Num() != 1 || !LexTryParseString(MetersPerSecond, *Args[0]) ||
        (MetersPerSecond != 0.f && MetersPerSecond != 6.f && MetersPerSecond != 10.f)) return;
    Wind(*World, MetersPerSecond);
}

void Frames(const TArray<FString>& Args, UWorld*)
{
    if (!Proof.Actor.IsValid() || Args.Num() != 1) return;
    const FString Prefix = Proof.Folder / Args[0];
    const double StartTime = FPlatformTime::Seconds();
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Prefix, StartTime, I = 0](float) mutable {
        if (FPlatformTime::Seconds() - StartTime >= 0.5 * I && !FScreenshotRequest::IsScreenshotRequested())
        {
            FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("%s-%02d.png"), *Prefix, I), false, false);
            ++I;
        }
        return I < 8;
    }));
}

void Benchmark(const TArray<FString>& Args, UWorld* World)
{
    if (!World || !Proof.Still.IsValid() || !Proof.Moving.IsValid() || Args.Num() != 1) return;
    const FString Mode = Args[0];
    const bool bStatic = Mode == TEXT("static");
    const bool bSingle = Mode == TEXT("one-voxel") || Mode == TEXT("one-triangle");
    Proof.Still->ClearInstances();
    Proof.Moving->ClearInstances();
    Proof.Near->ClearInstances();
    Proof.Still->SetVisibility(bStatic);
    Proof.Moving->SetVisibility(!bStatic && Mode != TEXT("one-triangle"));
    Proof.Near->SetVisibility(Mode == TEXT("one-triangle"));
    Wind(*World, Mode == TEXT("wind") || bSingle ? 6.f : 0.f);
    if (bSingle)
        (Mode == TEXT("one-triangle") ? Proof.Near : Proof.Moving)->AddInstance(FTransform(Proof.Direction * 700.), Proof.Track);
    else
        for (int32 Y = 0; Y < 20; ++Y)
            for (int32 X = 0; X < 20; ++X)
            {
                const FTransform At(FVector((X - 9.5) * 1200., (Y - 9.5) * 1200., 0.));
                if (bStatic) Proof.Still->AddInstance(At);
                else Proof.Moving->AddInstance(At, Proof.Track);
            }
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Mode, Warm = 0, Samples = TArray<double>()](float) mutable {
        if (++Warm <= 160) return true;
        const uint32 Cycles = RHIGetGPUFrameCycles();
        if (Cycles) Samples.Add(FPlatformTime::ToMilliseconds(Cycles));
        if (Samples.Num() < 160 && Warm <= 600) return true;
        Samples.Sort();
        UE_LOGF(LogTemp, Display, "TREEGPU mode=%ls samples=%d gpu_ms=%.4f", *Mode, Samples.Num(),
            Samples.IsEmpty() ? 0. : Samples[Samples.Num() / 2]);
        return false;
    }));
}

FAutoConsoleCommandWithWorldAndArgs LoadCommand(TEXT("sc.TreeProof.Load"), TEXT("Load the single-tree wind witness."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Start));
FAutoConsoleCommandWithWorldAndArgs SpeedCommand(TEXT("sc.TreeProof.Speed"), TEXT("Play the material-derived motion at 0, 6 or 10 m/s."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Speed));
FAutoConsoleCommandWithWorldAndArgs PeakCommand(TEXT("sc.TreeProof.Peak"), TEXT("Hold the strongest 10 m/s pose."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Peak));
FAutoConsoleCommandWithWorldAndArgs PoseCommand(TEXT("sc.TreeProof.Pose"), TEXT("Set the wind clip and authored frame."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Pose));
FAutoConsoleCommandWithWorldAndArgs CompareCommand(TEXT("sc.TreeProof.Compare"), TEXT("Show a still or sliding tree on the left."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Compare));
FAutoConsoleCommandWithWorldAndArgs NearCommand(TEXT("sc.TreeProof.Near"), TEXT("Show the triangle-only tree with material flutter."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Near));
FAutoConsoleCommandWithWorldAndArgs LeavesCommand(TEXT("sc.TreeProof.Leaves"), TEXT("Show the old or rigid leaf movement."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Leaves));
FAutoConsoleCommandWithWorldAndArgs MeadowCommand(TEXT("sc.TreeProof.Meadow"), TEXT("Replace the small preview stage with a meadow."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Meadow));
FAutoConsoleCommandWithWorldAndArgs LensCommand(TEXT("sc.TreeProof.Lens"), TEXT("Set the tree proof's field of view in degrees."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Lens));
FAutoConsoleCommandWithWorldAndArgs FramesCommand(TEXT("sc.TreeProof.Frames"), TEXT("Capture eight frames at half-second intervals."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Frames));
FAutoConsoleCommandWithWorldAndArgs BenchmarkCommand(TEXT("sc.TreeProof.Benchmark"), TEXT("Measure 400 copies in the requested wind mode."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Benchmark));
}
#endif
