// WP-W9 §5.4 (J1): equiangular cube-sphere lattice matching crates/uc-planet/src/lattice.rs.
#include "Planet/SCPlanetLattice.h"
#include <cmath>

namespace
{
struct FFaceAxes
{
    int32 Normal;
    int32 U;
    int32 V;
    int64 Sign;

    explicit FFaceAxes(uint8 Face)
        : Normal(int32(Face >> 1))
        , U((Normal + 1) % 3)
        , V((Normal + 2) % 3)
        , Sign((Face & 1) == 0 ? 1 : -1)
    {
    }
};

uint8 FaceId(int32 Normal, int64 Sign)
{
    return uint8(2 * Normal + (Sign < 0 ? 1 : 0));
}
} // namespace

namespace SCPlanetLattice
{
double Coord(int64 X, int64 N)
{
    if (X <= 0) return -1.0;
    if (X >= N) return 1.0;
    return std::tan((UE_DOUBLE_PI * 0.25) * (double(2 * X - N) / double(N)));
}

FVector DirectionUV(uint8 Face, double U, double V)
{
    const FFaceAxes F(Face);
    const double R = FMath::Sqrt(1.0 + (U * U + V * V));
    const double S = double(F.Sign);
    double D[3] = {0.0, 0.0, 0.0};
    // Adding +0.0 keeps positive zero on shared edges, matching uc-planet::lattice::direction_uv.
    D[F.Normal] = S * (1.0 / R) + 0.0;
    D[F.U] = (U / R) + 0.0;
    D[F.V] = S * (V / R) + 0.0;
    return FVector(D[0], D[1], D[2]);
}

FVector PostDirection(uint8 Face, uint8 Level, uint32 I, uint32 J)
{
    const int64 N = int64(1) << Level;
    return DirectionUV(Face, Coord(int64(I), N), Coord(int64(J), N));
}

FVector NodeCenterDirection(const FSCPlanetNode& Node)
{
    const int64 N = int64(1) << (Node.Level + 1);
    return DirectionUV(Node.Face, Coord(2 * int64(Node.I) + 1, N), Coord(2 * int64(Node.J) + 1, N));
}

void NodeUVBounds(const FSCPlanetNode& Node, double& OutU0, double& OutU1, double& OutV0, double& OutV1)
{
    const int64 N = int64(1) << Node.Level;
    OutU0 = Coord(int64(Node.I), N);
    OutU1 = Coord(int64(Node.I) + 1, N);
    OutV0 = Coord(int64(Node.J), N);
    OutV1 = Coord(int64(Node.J) + 1, N);
}

void NodeCornerDirections(const FSCPlanetNode& Node, FVector (&OutCorners)[4])
{
    double U0, U1, V0, V1;
    NodeUVBounds(Node, U0, U1, V0, V1);
    OutCorners[0] = DirectionUV(Node.Face, U0, V0);
    OutCorners[1] = DirectionUV(Node.Face, U1, V0);
    OutCorners[2] = DirectionUV(Node.Face, U1, V1);
    OutCorners[3] = DirectionUV(Node.Face, U0, V1);
}

FSCPlanetNode StepNode(const FSCPlanetNode& Node, int32 Di, int32 Dj)
{
    check((Di == -1 || Di == 1) != (Dj == -1 || Dj == 1));
    check(Di >= -1 && Di <= 1 && Dj >= -1 && Dj <= 1);
    const int64 N = int64(1) << Node.Level;
    const int64 Ni = int64(Node.I) + Di;
    const int64 Nj = int64(Node.J) + Dj;
    if (Ni >= 0 && Ni < N && Nj >= 0 && Nj < N)
    {
        return {Node.Face, Node.Level, uint32(Ni), uint32(Nj)};
    }
    // Cell centre on the [-N, N]^3 integer cube: normal = sign * N, u = 2i + 1 - N, v = sign * (2j + 1 - N).
    const FFaceAxes F(Node.Face);
    int64 C[3] = {0, 0, 0};
    C[F.Normal] = F.Sign * N;
    C[F.U] = 2 * int64(Node.I) + 1 - N;
    C[F.V] = F.Sign * (2 * int64(Node.J) + 1 - N);

    uint8 NextFace = 0;
    if (Di != 0)
    {
        NextFace = FaceId(F.U, Di);
        C[F.U] = int64(Di) * N;
        C[F.Normal] = F.Sign * (N - 1);
    }
    else
    {
        NextFace = FaceId(F.V, F.Sign * Dj);
        C[F.V] = F.Sign * int64(Dj) * N;
        C[F.Normal] = F.Sign * (N - 1);
    }
    const FFaceAxes NF(NextFace);
    const int64 Ri = (C[NF.U] + N - 1) / 2;
    const int64 Rj = (NF.Sign * C[NF.V] + N - 1) / 2;
    return {NextFace, Node.Level, uint32(Ri), uint32(Rj)};
}

int32 NodeNeighbors8(const FSCPlanetNode& Node, FSCPlanetNode (&OutNeighbors)[8])
{
    int32 Count = 0;
    auto PushUnique = [&](const FSCPlanetNode& Candidate) {
        for (int32 K = 0; K < Count; ++K)
        {
            if (OutNeighbors[K] == Candidate) return;
        }
        OutNeighbors[Count++] = Candidate;
    };
    const int32 Dirs[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const auto& D : Dirs)
    {
        PushUnique(StepNode(Node, D[0], D[1]));
    }
    const int64 N = int64(1) << Node.Level;
    for (int32 Di : {-1, 1})
    {
        for (int32 Dj : {-1, 1})
        {
            const int64 Ni = int64(Node.I) + Di;
            const int64 Nj = int64(Node.J) + Dj;
            const bool bInI = Ni >= 0 && Ni < N;
            const bool bInJ = Nj >= 0 && Nj < N;
            if (bInI && bInJ)
            {
                PushUnique({Node.Face, Node.Level, uint32(Ni), uint32(Nj)});
            }
            else if (bInI && !bInJ)
            {
                PushUnique(StepNode({Node.Face, Node.Level, uint32(Ni), Node.J}, 0, Dj));
            }
            else if (!bInI && bInJ)
            {
                PushUnique(StepNode({Node.Face, Node.Level, Node.I, uint32(Nj)}, Di, 0));
            }
            // Both out of bounds: cube corner, where only three cells meet (already added as cardinal neighbours).
        }
    }
    return Count;
}

FSCPlanetNode DirectionToNode(const FVector& Direction, uint8 Level)
{
    const double Comp[3] = {Direction.X, Direction.Y, Direction.Z};
    const double AbsComp[3] = {FMath::Abs(Comp[0]), FMath::Abs(Comp[1]), FMath::Abs(Comp[2])};
    // Lowest axis wins on an exact tie, matching uc-planet::lattice::owner.
    int32 Normal = 0;
    if (AbsComp[1] > AbsComp[Normal]) Normal = 1;
    if (AbsComp[2] > AbsComp[Normal]) Normal = 2;
    const int64 Sign = Comp[Normal] >= 0.0 ? 1 : -1;
    const uint8 Face = FaceId(Normal, Sign);
    const FFaceAxes F(Face);
    const double Den = AbsComp[Normal];
    const double U = Den > 0.0 ? FMath::Clamp(Comp[F.U] / Den, -1.0, 1.0) : 0.0;
    const double V = Den > 0.0 ? FMath::Clamp((double(F.Sign) * Comp[F.V]) / Den, -1.0, 1.0) : 0.0;
    const int64 N = int64(1) << Level;
    const auto ToCell = [N](double Tangent) -> uint32 {
        const double Line = (std::atan(Tangent) / (UE_DOUBLE_PI * 0.25) + 1.0) * 0.5 * double(N);
        const int64 Idx = FMath::Clamp<int64>(int64(std::floor(Line)), 0, N - 1);
        return uint32(Idx);
    };
    return {Face, Level, ToCell(U), ToCell(V)};
}

double MaxDotOnNode(const FVector& UnitDir, uint8 Face, double U0, double U1, double V0, double V1)
{
    const FFaceAxes F(Face);
    const double Comp[3] = {UnitDir.X, UnitDir.Y, UnitDir.Z};
    const double S = double(F.Sign);
    const double Dn = S * Comp[F.Normal];
    const double Du = Comp[F.U];
    const double Dv = S * Comp[F.V];

    auto Eval = [Dn, Du, Dv](double U, double V) {
        return (Dn + Du * U + Dv * V) / FMath::Sqrt(1.0 + U * U + V * V);
    };

    double Best = -2.0;
    // Interior stationary point (global maximum +1 when the ray enters the patch).
    if (Dn > 0.0)
    {
        const double Uc = Du / Dn;
        const double Vc = Dv / Dn;
        if (Uc >= U0 && Uc <= U1 && Vc >= V0 && Vc <= V1)
        {
            Best = FMath::Max(Best, Eval(Uc, Vc));
        }
    }
    // Edge maxima along u = U0 and u = U1.
    for (const double Ue : {U0, U1})
    {
        const double A = Dn + Du * Ue;
        if (A > 0.0)
        {
            const double Vc = Dv * (1.0 + Ue * Ue) / A;
            if (Vc >= V0 && Vc <= V1)
            {
                Best = FMath::Max(Best, Eval(Ue, Vc));
            }
        }
    }
    // Edge maxima along v = V0 and v = V1.
    for (const double Ve : {V0, V1})
    {
        const double A = Dn + Dv * Ve;
        if (A > 0.0)
        {
            const double Uc = Du * (1.0 + Ve * Ve) / A;
            if (Uc >= U0 && Uc <= U1)
            {
                Best = FMath::Max(Best, Eval(Uc, Ve));
            }
        }
    }
    // The four corners.
    Best = FMath::Max(Best, Eval(U0, V0));
    Best = FMath::Max(Best, Eval(U1, V0));
    Best = FMath::Max(Best, Eval(U1, V1));
    Best = FMath::Max(Best, Eval(U0, V1));
    return FMath::Clamp(Best, -1.0, 1.0);
}

double NodeMeanEdgeM(uint8 Face, double U0, double U1, double V0, double V1, double RadiusM)
{
    const FVector C00 = DirectionUV(Face, U0, V0);
    const FVector C10 = DirectionUV(Face, U1, V0);
    const FVector C11 = DirectionUV(Face, U1, V1);
    const FVector C01 = DirectionUV(Face, U0, V1);
    const double Sum = (C10 - C00).Size() + (C11 - C10).Size() + (C01 - C11).Size() + (C00 - C01).Size();
    return 0.25 * Sum * RadiusM;
}

double NominalEdgeM(double RadiusM, uint8 Level)
{
    return RadiusM * (UE_DOUBLE_PI * 0.5) / double(int64(1) << Level);
}
} // namespace SCPlanetLattice
