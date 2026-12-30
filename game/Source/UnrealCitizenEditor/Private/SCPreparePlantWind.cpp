#include "SCPreparePlantWind.h"

#include "SCMeshImporter.h"
#include "SCMeshes.h"
#include "SCPlantWind.h"
#include "SCTreeSkeleton.h"
#include "SCTreeWindFit.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderBuilder.h"
#include "Animation/BlendSpace1D.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

bool SCPreparePlantWind::FAsset::Build(const FSCPackageSource& Source, const FString& Glb,
    TConstArrayView<const FSCMaterialSet*> Sidecars, const UStaticMeshComponent& Static,
    const FString& PackagePath, double ReferenceHeight, bool bCover, FString& Error)
{
    const double Started = FPlatformTime::Seconds();
    const double Height = Static.GetStaticMesh()->GetBoundingBox().GetSize().Z;
    const int32 Budget = SCTreeWindFit::BoneBudget(Height, bCover);
    const int32 SprayBudget = SCTreeWindFit::SprayBudget(Height, bCover);
    FSCDerivedMesh Derived;
    SCTreeSkeleton::FTree Tree;
    if (!FSCMeshImporter::Derive(Source, Glb, Derived, Error, Sidecars, nullptr, nullptr, &Tree, Budget, SprayBudget)) return false;
    SCTreeWindFit::FPlantFit Fit;
    if (!SCTreeWindFit::MeasurePlant(Derived, Tree, Static, FMath::Max(Height, ReferenceHeight), Fit))
    {
        Error = TEXT("could not calibrate the plant's bend");
        return false;
    }

    UPackage* Package = CreatePackage(*PackagePath);
    Mesh = SCTreeWindFit::BuildMesh(*Package, FPackageName::GetShortName(PackagePath), Derived, Tree, Static, Error);
    if (!Mesh) return false;
    using SCTreeWindFit::FPlantFit;
    UAnimSequence* Rest = SCTreeWindFit::PlantSequence(*Mesh, *Package, TEXT("Rest"), Fit, 0, 0.);
    Sequences.Add(Rest);
    for (int32 Direction = 0; Direction < SCPlantWind::Directions; ++Direction)
    {
        const FName Name(*FString::Printf(TEXT("Strength_%d"), Direction));
        auto* Blend = NewObject<UBlendSpace1D>(Package, Name, RF_Public | RF_Standalone);
        Blend->SetSkeleton(Mesh->GetSkeleton());
        if (Blend->AddSample(Rest, FVector::ZeroVector) == INDEX_NONE)
        {
            Error = TEXT("could not add the rest pose to the plant's blend space");
            return false;
        }
        for (int32 Speed = 1; Speed < UE_ARRAY_COUNT(FPlantFit::Speeds); ++Speed)
        {
            const FName Clip(*FString::Printf(TEXT("Wind_%d_%d"), Direction, Speed));
            const double Radians = Direction * (2. * UE_DOUBLE_PI / SCPlantWind::Directions);
            UAnimSequence* Sequence = SCTreeWindFit::PlantSequence(*Mesh, *Package, Clip, Fit, Speed, Radians);
            const float X = FPlantFit::Speeds[Speed] * (100.f / SCPlantWind::MaxSpeed);
            if (Blend->AddSample(Sequence, FVector(X, 0, 0)) == INDEX_NONE)
            {
                Error = TEXT("could not add a wind strength to the plant's blend space");
                return false;
            }
            Sequences.Add(Sequence);
        }
        Blend->ResampleData();
        // Adjacent segments share their endpoint, so a sample can appear more than once.
        const TArray<int32> Samples = Blend->GetRuntimeDataSampleIndices();
        for (int32 Speed = 0; Speed < UE_ARRAY_COUNT(FPlantFit::Speeds); ++Speed)
        {
            if (!Samples.Contains(Speed))
            {
                Error = TEXT("the plant's blend space lost a wind strength");
                return false;
            }
        }
        Directions.Add(Blend);
    }

    const FString File = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    FSavePackageArgs Save;
    Save.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(Package, Mesh, *File, Save))
    {
        Error = TEXT("could not save the plant mesh and wind clips into ") + PackagePath;
        return false;
    }
    UE_LOGF(LogTemp, Display, "SC_PREPARE wind mesh=%ls cover=%d height_cm=%.1f bones=%d asset_bytes=%lld mesh_bytes=%lld seconds=%.3f",
        *Glb, bCover, Fit.Height, Tree.Bones.Num(), IFileManager::Get().FileSize(*File), int64(Mesh->GetResourceSizeBytes(EResourceSizeMode::Exclusive)),
        FPlatformTime::Seconds() - Started);
    return true;
}

bool SCPreparePlantWind::FAsset::Bind(UInstancedSkinnedMeshComponent& Component, FString& Error)
{
    Component.SetSkinnedAssetAndUpdate(Mesh);
    if (!Provider)
    {
        auto* Builder = UAnimSequenceTransformProviderBuilder::MakeBuilder(Mesh);
        Builder->SetBoundsQuality(EAnimSequenceBoundsQuality::Conservative);
        for (auto* Sequence : Sequences)
        {
            FAnimSequenceTransformProviderSequence Clip;
            Clip.Sequence = Sequence;
            Builder->AddSequence(Clip);
        }
        for (auto* Direction : Directions)
        {
            FAnimSequenceTransformProviderBlendSpace Blend;
            Blend.BlendSpace = Direction;
            if (Builder->AddBlendSpace(Blend) == INDEX_NONE)
            {
                Error = TEXT("could not register the plant's wind blend space");
                return false;
            }
        }
        TArray<FText> Errors;
        Provider = Builder->Build(&Component, Errors);
        if (!Provider)
        {
            Error = Errors.IsEmpty() ? TEXT("could not build the plant's transform provider") : Errors[0].ToString();
            return false;
        }
        Provider->ClearFlags(RF_Transient);
        for (int32 Direction = 0; Direction < SCPlantWind::Directions; ++Direction)
            for (int32 Phase = 0; Phase < SCPlantWind::Phases; ++Phase)
            {
                FAnimSequenceTrackBlendSpaceData Track;
                Track.BlendSpaceIndex = Direction;
                Track.BlendPosition.X = SCPlantWind::Breeze * (100.f / SCPlantWind::MaxSpeed);
                Track.Position = Phase * (SCPlantWind::PeriodSeconds / SCPlantWind::Phases);
                const int32 Index = Provider->AllocateTrack();
                if (Index != Direction * SCPlantWind::Phases + Phase || !Provider->SetBlendSpaceData(Index, 0, Track))
                {
                    Error = TEXT("could not prepare the plant's shifted wind tracks");
                    return false;
                }
            }
    }
    Component.SetTransformProvider(Provider);
    Component.SetAnimationMinScreenSize(.001f);
    Component.SetEvaluateWorldPositionOffset(false);
    Component.SetCollisionProfileName(TEXT("NoCollision"));
    Component.ComponentTags.Add(SCPlantWind::Tag);
    return true;
}
