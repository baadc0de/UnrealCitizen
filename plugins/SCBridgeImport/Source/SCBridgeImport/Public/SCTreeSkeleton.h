#pragma once

#include "CoreMinimal.h"
#include "MeshTypes.h"

namespace SCTreeSkeleton
{
struct FCorner
{
    FVector3d Position;
    FVector2f UV;
    uint8 Phase = 0;
};

struct FTriangle
{
    FIntVector Corners;
    int32 Slot = 0;
    bool bCard = false;
};

enum class EWindGroup : uint8 { Trunk, Limb, Twig };

struct FBone
{
    FVector3d Pivot;
    FVector3d Axis;
    int32 Parent;
    EWindGroup Group;
    int32 Part = INDEX_NONE;
    bool bSpray = false;
};

struct FWeights
{
    int32 Joints[4] = {0, 0, 0, 0};
    float Values[4] = {1, 0, 0, 0};
};

struct FPart
{
    FVector3d Foot = FVector3d::ZeroVector;
    FVector3d Axis = FVector3d::UpVector;
    TArray<int32> Bones;
    int32 Parent = INDEX_NONE;
    double Length = 0;
    double Thickness = 0;
    FVector3d Centre = FVector3d::ZeroVector;
    FWeights Fork;
    bool bCard = false;
};

struct FCardFace
{
    int32 Part;
    FVector Points[3];
};

struct SCBRIDGEIMPORT_API FTree
{
    TArray<FBone> Bones;
    TArray<FPart> Parts;
    TArray<int32> TriangleParts;
    TArray<FCardFace> CardFaces; // Source faces let the proof compare the same contact points in both poses.
    TMap<FTriangleID, int32> RenderParts;

    FWeights Weigh(int32 Part, const FVector3d& Point) const;
};

SCBRIDGEIMPORT_API bool Build(TConstArrayView<FCorner> Corners, TConstArrayView<FTriangle> Triangles, int32 Budget, FTree& Out,
    int32 SprayBudget = 0);
}
