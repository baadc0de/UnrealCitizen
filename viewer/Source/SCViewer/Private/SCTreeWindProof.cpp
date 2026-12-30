#if WITH_EDITOR

#include "SCImporter.h"
#include "SCMeshImporter.h"
#include "SCPackageReader.h"
#include "SCTreeSkeleton.h"
#include "SCTreeWindFit.h"
#include "SCVehicle.h"
#include "SCViewerPawn.h"
#include "SCViewerSubsystem.h"

#include "Animation/Skeleton.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderBuilder.h"
#include "AssetCompilingManager.h"
#include "BoneWeights.h"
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
#include "MeshElementRemappings.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Rendering/NaniteResourceData.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshAttributes.h"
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
    TWeakObjectPtr<UAnimSequenceTransformProviderDataInstance> WindClips;
    int32 Track = INDEX_NONE;
    int32 SlidingTrack = INDEX_NONE;
    float PeakTime = 0.f;
    FVector Direction = FVector::ForwardVector;
    FString Folder;
};
FProof Proof;

FName IndexedName(const TCHAR* Prefix, int32 Index)
{
    return FName(*FString::Printf(TEXT("%s_%d"), Prefix, Index));
}

USkeletalMesh* BuildTree(UPackage& Package, FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree,
                        const UStaticMeshComponent& Static, FString& Error)
{
    auto* Skeleton = NewObject<USkeleton>(&Package, TEXT("TreeSkeleton"), RF_Public | RF_Standalone);
    auto* Mesh = NewObject<USkeletalMesh>(&Package, TEXT("Tree"), RF_Public | RF_Standalone);

    FReferenceSkeleton Reference;
    TArray<FTransform> Global;
    {
        FReferenceSkeletonModifier Modifier(Reference, Skeleton);
        for (const auto& Bone : Tree.Bones)
        {
            const FTransform Pose(FRotationMatrix::MakeFromX(Bone.Axis).ToQuat(), Bone.Pivot);
            const FTransform Local = Bone.Parent == INDEX_NONE ? Pose : Pose.GetRelativeTransform(Global[Bone.Parent]);
            const FName Name = IndexedName(TEXT("Branch"), Global.Num());
            Modifier.Add(FMeshBoneInfo(Name, Name.ToString(), Bone.Parent), Local);
            Global.Add(Pose);
        }
    }
    Mesh->SetRefSkeleton(Reference);
    Mesh->SetSkeleton(Skeleton);
    Skeleton->MergeAllBonesToBoneTree(Mesh);
    Mesh->CalculateInvRefMatrices();

    auto& Description = Derived.Description;
    FSkeletalMeshAttributes Attr(Description);
    Attr.Register(true);
    auto Colors = Attr.GetVertexInstanceColors();
    for (const FVertexInstanceID V : Description.VertexInstances().GetElementIDs())
        Colors[V] = FVector4f(FLinearColor(Colors[V]).ToFColorSRGB().ReinterpretAsLinear());

    auto Groups = Attr.GetPolygonGroupMaterialSlotNames();
    auto SlotName = [&](int32 Slot) { return IndexedName(Derived.CutLeafSlots.Contains(Slot) ? TEXT("Leaf") : TEXT("Wood"), Slot); };
    for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
        Groups[Group] = SlotName(Group.GetValue());
    for (int32 Slot = 0; Slot < Static.GetNumMaterials(); ++Slot)
    {
        auto* Material = Static.GetMaterial(Slot);
        // The persisted mesh can refer to the masters. The witness components bind the imported material instances.
        if (const auto* Instance = Cast<UMaterialInstanceDynamic>(Material)) Material = Instance->Parent;
        if (Material && (!Material->CheckMaterialUsage_Concurrent(MATUSAGE_SkeletalMesh) ||
                         !Material->CheckMaterialUsage_Concurrent(MATUSAGE_Voxels)))
        {
            Error = TEXT("the imported plant master is missing skeletal or voxel usage");
            return nullptr;
        }
        const FName Name = SlotName(Slot);
        Mesh->GetMaterials().Emplace(Material, Name, Name);
    }
    auto Weights = Attr.GetVertexSkinWeights();
    for (const FVertexID V : Description.Vertices().GetElementIDs())
    {
        TArray<UE::AnimationCore::FBoneWeight, TInlineAllocator<4>> Influences;
        if (const auto* W = Derived.SkinWeights.Find(V))
            for (int32 I = 0; I < 4; ++I)
                if (W->Weights[I] > 0) Influences.Emplace(FBoneIndexType(W->Joints[I]), W->Weights[I]);
        if (Influences.IsEmpty()) Influences.Emplace(FBoneIndexType(0), 1.f);
        Weights.Set(V, UE::AnimationCore::FBoneWeights::Create(Influences));
    }
    Attr.ReserveNewBones(Reference.GetNum());
    for (int32 I = 0; I < Reference.GetNum(); ++I)
    {
        const FBoneID Id = Attr.CreateBone();
        Attr.GetBoneNames().Set(Id, Reference.GetBoneName(I));
        Attr.GetBoneParentIndices().Set(Id, Reference.GetParentIndex(I));
        Attr.GetBonePoses().Set(Id, Reference.GetRefBonePose()[I]);
    }

    // The skeletal smoothing pass indexes faces by triangle ID. Cutting and splitting leave sparse IDs.
    FElementIDRemappings Remappings;
    Description.Compact(Remappings);
    Description.ResetIndexers();
    Description.BuildIndexers();
    int32 PolygonTriangles = 0;
    for (const FPolygonID Polygon : Description.Polygons().GetElementIDs())
        PolygonTriangles += Description.GetPolygonTriangles(Polygon).Num();
    if (PolygonTriangles != Description.Triangles().Num())
    {
        Error = FString::Printf(TEXT("skeletal source has %d triangles but %d polygon references"),
            Description.Triangles().Num(), PolygonTriangles);
        return nullptr;
    }

    Mesh->GetImportedModel()->LODModels.Add(new FSkeletalMeshLODModel());
    Mesh->AddLODInfo();
    auto& LOD = *Mesh->GetLODInfo(0);
    LOD.bAllowCPUAccess = true;
    LOD.BuildSettings.BoneInfluenceLimit = 4;
    LOD.BuildSettings.bOptimizeForInstancing = true;
    LOD.BuildSettings.bUseFullPrecisionUVs = true;
    LOD.BuildSettings.bRecomputeNormals = false;
    LOD.BuildSettings.bRecomputeTangents = false;
    LOD.ReductionSettings.NumOfTrianglesPercentage = 1.f;
    LOD.ReductionSettings.NumOfVertPercentage = 1.f;
    LOD.ReductionSettings.MaxDeviationPercentage = 0.f;
    Mesh->SetImportedBounds(Static.GetStaticMesh()->GetBounds());
    Mesh->SetPositiveBoundsExtension(FVector(250.));
    Mesh->SetNegativeBoundsExtension(FVector(250.));
    FMeshNaniteSettings Nanite = Static.GetStaticMesh()->GetNaniteSettings();
    Nanite.bEnabled = true;
    Nanite.ShapePreservation = ENaniteShapePreservation::Voxelize;
    Mesh->SetNaniteSettings(Nanite);
    Mesh->CreateMeshDescription(0, MoveTemp(Description));
    Mesh->CommitMeshDescription(0);
    Mesh->Build();
    FSkinnedAssetCompilingManager::Get().FinishCompilation(TArray<USkinnedAsset*>{Mesh});
    const auto* Render = Mesh->GetResourceForRendering();
    if (!Render || !Render->HasValidNaniteData() || !Render->NaniteResourcesPtr->VoxelMaterialsMask)
    {
        Error = TEXT("skeletal mesh build produced no Nanite voxels");
        return nullptr;
    }

    return Mesh;
}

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
    }
    UE_LOGF(LogTemp, Display, "TREEWIND speed=%.1f x=%.5f y=%.5f z=%.5f", Speed, Proof.Direction.X, Proof.Direction.Y, Proof.Direction.Z);
    return true;
}

bool Load(UWorld& World, const FString& PackageRoot, const FString& Folder, FString& Error)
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
    if (!FSCMeshImporter::Derive(Source, Placement.MeshAsset, Derived, Error, Sets, nullptr, &Tree, 64, 160)) return false;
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
    if (!SCTreeWindFit::Measure(Derived, Tree, **Original, Proof.Direction, Fit))
    {
        Error = TEXT("could not fit the skeletal motion to the measured material wind");
        return false;
    }

    IFileManager::Get().MakeDirectory(*Folder, true);
    FPackageName::RegisterMountPoint(TEXT("/TreeProof/"), Folder / TEXT(""));
    UPackage* Asset = CreatePackage(TEXT("/TreeProof/Tree"));
    auto* Skinned = BuildTree(*Asset, Derived, Tree, **Original, Error);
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
    Actor->SetRootComponent(Still);
    Moving->SetupAttachment(Still);
    Near->SetupAttachment(Still);
    Actor->AddInstanceComponent(Still);
    Actor->AddInstanceComponent(Moving);
    Actor->AddInstanceComponent(Near);
    Still->SetStaticMesh((*Original)->GetStaticMesh());
    Moving->SetSkinnedAssetAndUpdate(Skinned);
    Near->SetSkinnedAssetAndUpdate(Triangles);
    auto* Builder = UAnimSequenceTransformProviderBuilder::MakeBuilder(Skinned);
    for (int32 ClipIndex = 0; ClipIndex < UE_ARRAY_COUNT(Fit.Tracks) + 1; ++ClipIndex)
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
    Proof.PeakTime = float(Fit.PeakFrame) / SCTreeWindFit::FrameRate;
    Proof.WindClips = WindClips;
    Moving->SetTransformProvider(WindClips);
    Near->SetTransformProvider(WindClips);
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
    }
    Still->AddInstance(FTransform(Proof.Direction * -700.));
    Moving->AddInstance(FTransform(Proof.Direction * 700.), Proof.Track);
    Near->AddInstance(FTransform(Proof.Direction * 700.), Proof.Track);
    Still->RegisterComponent();
    Moving->RegisterComponent();
    Near->RegisterComponent();
    // Keep the material instances' imported textures alive, and hide the source placement.
    for (auto* C : Components) C->SetVisibility(false);
    Proof.Actor = Actor;
    Proof.Still = Still;
    Proof.Moving = Moving;
    Proof.Near = Near;
    Proof.Folder = Folder;
    UE_LOGF(LogTemp, Display, "TREEPROOF ready bones=%d triangles=%d voxel_mask=%llu", Tree.Bones.Num(), Derived.Description.Triangles().Num(),
        Skinned->GetResourceForRendering()->NaniteResourcesPtr->VoxelMaterialsMask);
    UE_LOGF(LogTemp, Display, "TREEPROOF voxel_bytes=%lld triangle_bytes=%lld",
        int64(Skinned->GetResourceSizeBytes(EResourceSizeMode::Exclusive)), int64(Triangles->GetResourceSizeBytes(EResourceSizeMode::Exclusive)));
    return true;
}

void Start(const TArray<FString>& Args, UWorld* World)
{
    if (!World || Args.Num() != 2 || Proof.Actor.IsValid()) return;
    const TWeakObjectPtr<UWorld> Weak(World);
    const FString Root = FPaths::ConvertRelativePathToFull(Args[0]);
    const FString Folder = FPaths::ConvertRelativePathToFull(Args[1]);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Root, Folder](float) {
        FString Error;
        if (Weak.IsValid() && !Load(*Weak.Get(), Root, Folder, Error)) UE_LOGF(LogTemp, Error, "TREEPROOF failed %ls", *Error);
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
FAutoConsoleCommandWithWorldAndArgs MeadowCommand(TEXT("sc.TreeProof.Meadow"), TEXT("Replace the small preview stage with a meadow."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Meadow));
FAutoConsoleCommandWithWorldAndArgs LensCommand(TEXT("sc.TreeProof.Lens"), TEXT("Set the tree proof's field of view in degrees."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Lens));
FAutoConsoleCommandWithWorldAndArgs FramesCommand(TEXT("sc.TreeProof.Frames"), TEXT("Capture eight frames at half-second intervals."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Frames));
FAutoConsoleCommandWithWorldAndArgs BenchmarkCommand(TEXT("sc.TreeProof.Benchmark"), TEXT("Measure 400 copies in the requested wind mode."), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Benchmark));
}
#endif
