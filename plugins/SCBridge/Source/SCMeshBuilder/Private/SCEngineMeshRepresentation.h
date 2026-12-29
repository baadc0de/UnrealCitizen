#pragma once

#include "CoreMinimal.h"


// The files SCEngine*.cpp compile the engine's card and distance field sources in a game target. They include the
// private header of MeshUtilities, which names editor types in declarations that nobody calls here. The names are
// given first; then the header, so that its include guard keeps it out of the sources.
#include "MeshUtilities.h"

class FExtender;
class FUICommandList;
namespace SkeletalMeshImportData
{
struct FMeshWedge
{
    FVector2f UVs[MAX_STATIC_TEXCOORDS];
};
}
#include "MeshUtilitiesPrivate.h"

class FDistanceFieldVolumeData;
class FLumenCardBuildData;

/// The engine's functions that fill a mesh's distance field. The engine's source defines them as members of
/// FMeshUtilities; the wrapper renames that class to this one, which has nothing but these.
class FSCEngineDistanceField
{
public:
    static int64_t MemoryForGenerateSignedDistanceFieldVolumeData(const FMeshDataForDerivedDataTask& MeshData, float ResolutionScale);
    static void GenerateSignedDistanceFieldVolumeData(FString MeshName, const FMeshDataForDerivedDataTask& MeshData,
        float ResolutionScale, bool bAsIfTwoSided, FDistanceFieldVolumeData& Out);
};

namespace SCMeshBuilder
{
/// Lumen cards of a mesh, by the engine's generator. `DistanceField` may be null; with it the cards cover its bounds.
bool GenerateCards(const FString& MeshName, const FMeshDataForDerivedDataTask& MeshData, const FDistanceFieldVolumeData* DistanceField,
    int32 MaxCards, FBox& OutBounds, bool& bOutMostlyTwoSided, TArray<FLumenCardBuildData>& OutCards);
}

