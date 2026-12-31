#if WITH_EDITOR
#include "SCLeafWindStrain.h"
#include "SCTreeWindFit.h"
#include "SCTreeSkeleton.h"
#include "SCMeshes.h"
#include "Animation/Skeleton.h"
#include "BoneWeights.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshElementRemappings.h"
#include "RenderUtils.h"
#include "Rendering/NaniteResourceData.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshAttributes.h"
#include "SkinnedAssetCompiler.h"
#include "UObject/Package.h"

static FName IndexedName(const TCHAR* Prefix, int32 Index)
{
    return FName(*FString::Printf(TEXT("%s_%d"), Prefix, Index));
}

bool SCTreeWindFit::FLeafTurn::Check(const FSCDerivedMesh& Derived, FString& Error) const
{
    if (Derived.bUnsafeLeafTurn)
    {
        Error = TEXT("the atlas leaf crosses a folded card");
        return false;
    }
    float Gain;
    if (!Master.GetScalarParameterValue(FName(TEXT("LeafFlutterLookGain")), Gain))
    {
        Error = TEXT("the leaf material has no flutter gain");
        return false;
    }
    const auto Strain = SCLeafWind::MeasureStrain(Derived, Materials, WindDirection, Gain);
    UE_LOGF(LogTemp, Display, "LEAF_TURN blades=%d triangles=%d torn=%d worst_percent=%.5f",
        Derived.RigidLeafCount, Strain.Triangles, Strain.Torn, Strain.MaxRelativeChange * 100.);
    if (Strain.Torn || Strain.MixedSkin)
    {
        Error = FString::Printf(TEXT("leaf turn stretches %d of %d triangles (max %.3f%%), %d have mixed weights"),
            Strain.Torn, Strain.Triangles, Strain.MaxRelativeChange * 100., Strain.MixedSkin);
        return false;
    }
    return true;
}

USkeletalMesh* SCTreeWindFit::BuildMesh(UPackage& Package, const FString& Name, FSCDerivedMesh&& Derived, const SCTreeSkeleton::FTree& Tree,
                        const UStaticMeshComponent& Static, FString& Error, const FLeafTurn* LeafTurn)
{
    auto* Skeleton = NewObject<USkeleton>(&Package, FName(*(Name + TEXT("_Skeleton"))), RF_Public | RF_Standalone);
    auto* Mesh = NewObject<USkeletalMesh>(&Package, FName(*Name), RF_Public | RF_Standalone);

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
        auto* Material = LeafTurn && Derived.RigidLeafSlots.Contains(Slot) ? &LeafTurn->Master : Static.GetMaterial(Slot);
        // The persisted mesh can refer to the masters. The witness components bind the imported material instances.
        if (const auto* Instance = Cast<UMaterialInstanceDynamic>(Material)) Material = Instance->Parent;
        if (Material && (!Material->CheckMaterialUsage_Concurrent(MATUSAGE_SkeletalMesh) ||
                         !Material->CheckMaterialUsage_Concurrent(MATUSAGE_Voxels)))
        {
            Error = TEXT("the imported plant master is missing skeletal or voxel usage");
            return nullptr;
        }
        const FName MaterialName = SlotName(Slot);
        Mesh->GetMaterials().Emplace(Material, MaterialName, MaterialName);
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
    {
        FElementIDRemappings Remappings;
        Description.Compact(Remappings);
    }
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
    const double BoundAllowance = Static.GetStaticMesh()->GetBoundingBox().GetSize().Z * .25;
    Mesh->SetPositiveBoundsExtension(FVector(BoundAllowance));
    Mesh->SetNegativeBoundsExtension(FVector(BoundAllowance));
    FMeshNaniteSettings Nanite = Static.GetStaticMesh()->GetNaniteSettings();
    Nanite.bEnabled = true;
    const bool bNeedsVoxels = Derived.bVoxelizePlant && !LeafTurn && NaniteVoxelsSupported();
    if (LeafTurn)
    {
        Nanite.ShapePreservation = ENaniteShapePreservation::PreserveArea;
        Nanite.bExplicitTangents = true;
    }
    else if (Derived.bVoxelizePlant)
        Nanite.ShapePreservation = bNeedsVoxels ? ENaniteShapePreservation::Voxelize : ENaniteShapePreservation::PreserveArea;
    Mesh->SetNaniteSettings(Nanite);
    Mesh->CreateMeshDescription(0, MoveTemp(Description));
    Derived = {};
    Mesh->CommitMeshDescription(0);
    Mesh->Build();
    FSkinnedAssetCompilingManager::Get().FinishCompilation(TArray<USkinnedAsset*>{Mesh});
    const auto* Render = Mesh->GetResourceForRendering();
    if (!Render || !Render->HasValidNaniteData() || (bNeedsVoxels && !Render->NaniteResourcesPtr->VoxelMaterialsMask))
    {
        Error = TEXT("skeletal mesh build produced no Nanite voxels");
        return nullptr;
    }

    return Mesh;
}

#endif
