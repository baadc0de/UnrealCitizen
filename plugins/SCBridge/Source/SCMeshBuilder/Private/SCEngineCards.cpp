// Compiles the engine's MeshCardRepresentationUtilities.cpp in place for a game target (SCMeshBuilder.Build.cs).
#include "CoreMinimal.h"

// The generator also fills a record for the editor's debug view, a member that the card classes have only with
// editor-only data. So this file sees the classes with that member, under names of its own: the program's real classes
// keep their layout, and only the plain card list leaves this file. Everything the header includes comes first, so that
// only the header itself is read with the changed macro.
#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Matrix.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "RenderDeferredCleanup.h"
#include "Serialization/Archive.h"
#include <atomic>

#define FMeshCardsBuildData FSCMeshCardsBuildDataWithDebug
#define FCardRepresentationData FSCCardRepresentationDataWithDebug
#pragma push_macro("WITH_EDITORONLY_DATA")
#undef WITH_EDITORONLY_DATA
#define WITH_EDITORONLY_DATA 1
#include "MeshCardRepresentation.h"
#pragma pop_macro("WITH_EDITORONLY_DATA")
#undef FCardRepresentationData
#undef FMeshCardsBuildData

#include "SCEngineMeshRepresentation.h"

class FSCEngineCards
{
public:
    static int64 MemoryForGenerateMeshCardRepresentation(uint64_t IndexCount);
    static bool GenerateCardRepresentationData(FString MeshName, const FMeshDataForDerivedDataTask& MeshData,
        const FDistanceFieldVolumeData* DistanceField, int32 MaxCards, bool bAsIfTwoSided, FSCCardRepresentationDataWithDebug& Out);
};

// Read under their own names before the renaming below.
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "MeshCardBuild.h"
#include "StaticMeshResources.h"

#define FMeshUtilities FSCEngineCards
#define FCardRepresentationData FSCCardRepresentationDataWithDebug
#define FMeshCardsBuildData FSCMeshCardsBuildDataWithDebug
#include "MeshCardRepresentationUtilities.cpp"
#undef FMeshCardsBuildData
#undef FCardRepresentationData
#undef FMeshUtilities

bool SCMeshBuilder::GenerateCards(const FString& MeshName, const FMeshDataForDerivedDataTask& MeshData,
    const FDistanceFieldVolumeData* DistanceField, int32 MaxCards, FBox& OutBounds, bool& bOutMostlyTwoSided,
    TArray<FLumenCardBuildData>& OutCards)
{
    FSCCardRepresentationDataWithDebug Built;
    if (!FSCEngineCards::GenerateCardRepresentationData(MeshName, MeshData, DistanceField, MaxCards, false, Built)) return false;
    OutBounds = Built.MeshCardsBuildData.Bounds;
    bOutMostlyTwoSided = Built.MeshCardsBuildData.bMostlyTwoSided;
    OutCards = MoveTemp(Built.MeshCardsBuildData.CardBuildData);
    return true;
}
