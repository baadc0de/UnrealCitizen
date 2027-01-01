#pragma once
#include "CoreMinimal.h"
#include "SCMeshes.h"
#include "SCPackageSource.h"

struct FSCMaterialSet;
namespace SCLeafOutline { class FCache; }
namespace SCTreeSkeleton { struct FTree; }

/** Reads a package's meshes into FSCDerivedMesh (building them is FSCMeshes). */
class SCBRIDGEIMPORT_API FSCMeshImporter
{
public:
    enum class ELeafTurn { None, Crown, Stalk, Legacy, LegacyStalk, Patch };
    static constexpr uint32 DerivedFormatVersion = 4;
    static int32 LeafOutlineVersion();
    static bool Derive(const FSCPackageSource& Source, const FString& Path, FSCDerivedMesh& Out, FString& Error,
        TConstArrayView<const FSCMaterialSet*> Sidecars = {}, SCLeafOutline::FCache* LeafCache = nullptr, double* ReadSeconds = nullptr,
        SCTreeSkeleton::FTree* Tree = nullptr, int32 TreeBudget = 32, int32 SprayBudget = 0, ELeafTurn LeafTurn = ELeafTurn::None);
};
