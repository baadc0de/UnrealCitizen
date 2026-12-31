// WP-W9 §5.4 (J1): uc-planet's equiangular cube-sphere lattice in binary64, shared by selection and the tile factory.
// Knows no ucsim and nothing of the game; matches crates/uc-planet/src/lattice.rs and is proved against ucsim in the
// game's tests.
#pragma once
#include "CoreMinimal.h"

/** One quadtree cell on a round body: face 0..5, level 0..23, cell coordinates strictly below 2^level. */
struct SCBRIDGE_API FSCPlanetNode
{
    uint8 Face = 0;
    uint8 Level = 0;
    uint32 I = 0;
    uint32 J = 0;

    /** Unique 64-bit address in uc-planet's Node bit layout (without body byte). */
    uint64 Key() const
    {
        return (uint64(Face) << 53) | (uint64(Level) << 48) | (uint64(I) << 24) | uint64(J);
    }

    bool IsValid() const
    {
        return Face < 6 && Level <= 23 && I < (1u << Level) && J < (1u << Level);
    }

    FSCPlanetNode Parent() const
    {
        return {Face, uint8(Level > 0 ? Level - 1 : 0), I >> 1, J >> 1};
    }

    /** Quadrant 0..3: bit 0 is +i, bit 1 is +j. */
    FSCPlanetNode Child(int32 Quadrant) const
    {
        return {Face, uint8(Level + 1), (I << 1) | uint32(Quadrant & 1), (J << 1) | uint32((Quadrant >> 1) & 1)};
    }

    bool operator==(const FSCPlanetNode& Other) const { return Key() == Other.Key(); }
    bool operator!=(const FSCPlanetNode& Other) const { return Key() != Other.Key(); }
    bool operator<(const FSCPlanetNode& Other) const { return Key() < Other.Key(); }
};

inline uint32 GetTypeHash(const FSCPlanetNode& Node)
{
    return ::GetTypeHash(Node.Key());
}

namespace SCPlanetLattice
{
constexpr uint8 FaceCount = 6;
constexpr uint8 MaxLevel = 23;

/** Equiangular face tangent coordinate in [-1, 1] for grid line X in 0..N (exact +-1 at the edges). */
SCBRIDGE_API double Coord(int64 X, int64 N);

/** Unit direction on Face from its two grid tangents (u, v) in [-1, 1]. */
SCBRIDGE_API FVector DirectionUV(uint8 Face, double U, double V);

/** Unit direction of post (Face, Level, I, J) with 0 <= I, J <= 2^Level. */
SCBRIDGE_API FVector PostDirection(uint8 Face, uint8 Level, uint32 I, uint32 J);

/** Unit direction of a tile's middle post (its radial origin axis, matching UcPlanetTile::axes[2]). */
SCBRIDGE_API FVector NodeCenterDirection(const FSCPlanetNode& Node);

/** Tangent coordinate bounds [U0, U1] x [V0, V1] of Node on its face. */
SCBRIDGE_API void NodeUVBounds(const FSCPlanetNode& Node, double& OutU0, double& OutU1, double& OutV0, double& OutV1);

/** Unit directions of the four corner posts of Node: (i,j), (i+1,j), (i+1,j+1), (i,j+1). */
SCBRIDGE_API void NodeCornerDirections(const FSCPlanetNode& Node, FVector (&OutCorners)[4]);

/** One cardinal cell step (Di, Dj) in {(-1,0), (1,0), (0,-1), (0,1)}, crossing onto the adjacent face over any edge. */
SCBRIDGE_API FSCPlanetNode StepNode(const FSCPlanetNode& Node, int32 Di, int32 Dj);

/** All distinct cells at Node.Level sharing an edge or vertex with Node (4 at level 0, 7 at cube corners, 8 elsewhere). */
SCBRIDGE_API int32 NodeNeighbors8(const FSCPlanetNode& Node, FSCPlanetNode (&OutNeighbors)[8]);

/** Inverse mapping: the cell at Level owning Direction (tie-breaking by lowest face axis, as uc-planet::owner does). */
SCBRIDGE_API FSCPlanetNode DirectionToNode(const FVector& Direction, uint8 Level);

/** Exact maximum dot product between UnitDir and any unit direction on the face patch [U0, U1] x [V0, V1]. */
SCBRIDGE_API double MaxDotOnNode(const FVector& UnitDir, uint8 Face, double U0, double U1, double V0, double V1);

/** Mean of the four chord edge lengths of the patch at RadiusM (metres). */
SCBRIDGE_API double NodeMeanEdgeM(uint8 Face, double U0, double U1, double V0, double V1, double RadiusM);

/** Nominal tile arc width at a face centre for Level: RadiusM * (pi / 2) / 2^Level. */
SCBRIDGE_API double NominalEdgeM(double RadiusM, uint8 Level);
} // namespace SCPlanetLattice
