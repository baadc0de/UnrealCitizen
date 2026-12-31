// WP-W9 §5.3, row J2 (second round): the 1 cm gate for plain planet tiles.
// Installs finest-level leaf tiles through AUCPlanetHost, reads each drawn UStaticMeshComponent's actual
// ComponentTransform and LOD 0 buffers, and traces >= 10,000 strictly-interior triangle points across all 6 faces
// against the canonical ground (finest lattice cell posts joined along uc-planet's fixed (0,0)-(1,1) diagonal).
#if WITH_DEV_AUTOMATION_TESTS
#include "Async/ParallelFor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/MeshNaniteSettings.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetTileMesh.h"
#include "SCMeshes.h"
#include "StaticMeshResources.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetGateTest, Log, All);

namespace
{
constexpr EAutomationTestFlags PlanetGateFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

struct FGateTestWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("UCPlanetGate1Cm"));
    FGateTestWorld()
    {
        if (GEngine) GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }
    ~FGateTestWorld()
    {
        if (GEngine) GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }
};

/** Radial ray from the body centre along unit Dir against triangle (P0, P1, P2) in body-frame cm.
 *  Checks Unreal front-face winding (E2 x E1 outward, so Det = E1 . (Dir x E2) > 0) and writes hit radius in cm. */
bool TraceRadialTriangle(const FVector& Dir, const FVector& P0, const FVector& P1, const FVector& P2, double& OutRadiusCm)
{
    const FVector E1 = P1 - P0;
    const FVector E2 = P2 - P0;
    const FVector H = FVector::CrossProduct(Dir, E2);
    const double Det = FVector::DotProduct(E1, H);
    if (Det <= 1e-12) return false; // back-facing or degenerate
    const double InvDet = 1.0 / Det;
    const FVector S = -P0; // ray origin is (0, 0, 0)
    const double U = FVector::DotProduct(S, H) * InvDet;
    if (U < -1e-5 || U > 1.0 + 1e-5) return false;
    const FVector Q = FVector::CrossProduct(S, E1);
    const double V = FVector::DotProduct(Dir, Q) * InvDet;
    if (V < -1e-5 || U + V > 1.0 + 1e-5) return false;
    OutRadiusCm = FVector::DotProduct(E2, Q) * InvDet;
    return OutRadiusCm > 0.0;
}

bool CanonicalCellHeightMm(const AUCPlanetHost& Host, uint8 BodyK, double BodyRadiusMm, const FVector& Dir,
                           bool bCanonicalDiagonalAC, double& OutHeightMm)
{
    const FSCPlanetNode Cell = SCPlanetLattice::DirectionToNode(Dir, BodyK);
    const FVector DA = SCPlanetLattice::PostDirection(Cell.Face, BodyK, Cell.I, Cell.J);
    const FVector DB = SCPlanetLattice::PostDirection(Cell.Face, BodyK, Cell.I + 1, Cell.J);
    const FVector DC = SCPlanetLattice::PostDirection(Cell.Face, BodyK, Cell.I + 1, Cell.J + 1);
    const FVector DD = SCPlanetLattice::PostDirection(Cell.Face, BodyK, Cell.I, Cell.J + 1);

    int32 HA = 0, HB = 0, HC = 0, HD = 0;
    if (!Host.QueryHeightMm(DA, HA) || !Host.QueryHeightMm(DB, HB) ||
        !Host.QueryHeightMm(DC, HC) || !Host.QueryHeightMm(DD, HD))
    {
        return false;
    }

    const FVector CA = DA * ((BodyRadiusMm + double(HA)) * 0.1);
    const FVector CB = DB * ((BodyRadiusMm + double(HB)) * 0.1);
    const FVector CC = DC * ((BodyRadiusMm + double(HC)) * 0.1);
    const FVector CD = DD * ((BodyRadiusMm + double(HD)) * 0.1);

    // uc-planet's canonical chunk triangulation (crates/uc-planet/src/planet.rs) joins A=(i,j) to C=(i+1,j+1):
    // [a, b, c] and [a, c, d], which in Unreal outward-facing winding are {A, C, B} and {A, D, C}.
    double HitCm = 0.0;
    const bool bHit = bCanonicalDiagonalAC
        ? (TraceRadialTriangle(Dir, CA, CC, CB, HitCm) || TraceRadialTriangle(Dir, CA, CD, CC, HitCm))
        : (TraceRadialTriangle(Dir, CA, CD, CB, HitCm) || TraceRadialTriangle(Dir, CB, CD, CC, HitCm));
    if (!bHit) return false;
    OutHeightMm = HitCm * 10.0 - BodyRadiusMm;
    return true;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetGate1CmTest, "UnrealCitizen.Planet.Gate1Cm", PlanetGateFlags)
bool FUCPlanetGate1CmTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    FGateTestWorld TestWorld;
    UWorld* World = TestWorld.World;

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags |= RF_Transient;
    AUCPlanetHost* Host = World->SpawnActor<AUCPlanetHost>(SpawnParams);
    if (!TestNotNull(TEXT("planet host spawned"), Host)) return false;

    // Load the 10 km corpus body (sample pieces, k=14, leaf level 8) through AUCPlanetHost.
    FUCPlanetLoadParams LoadParams;
    LoadParams.BodyId = 0;
    LoadParams.RadiusM = 10000;
    LoadParams.SeaMm = 0;
    LoadParams.Relief = 1.0;
    LoadParams.Seed = uint64(0x7C3A91E500000001ULL);
    LoadParams.Threads = 4;
    LoadParams.CacheDir = TEXT("none");
    LoadParams.bCorpus = true;

    FString Err;
    if (!TestTrue(TEXT("host loaded corpus body: ") + Err, Host->Load(LoadParams, Err)))
    {
        Host->Destroy();
        return false;
    }

    const double Deadline = FPlatformTime::Seconds() + 90.0;
    auto PumpUntil = [&](TFunctionRef<bool()> Cond) -> bool {
        while (!Cond() && !Host->HasBakeFailed() && FPlatformTime::Seconds() < Deadline)
        {
            Host->StepHost(0.016f);
            FPlatformProcess::Sleep(0.002f);
        }
        return Cond();
    };
    if (!TestTrue(TEXT("corpus bake ready"), PumpUntil([Host] { return Host->IsBakeReady(); })))
    {
        Host->Unload();
        Host->Destroy();
        return false;
    }

    const uint8 BodyK = uint8(Host->GetBodyK());
    const uint8 LeafLevel = uint8(Host->GetLeafLevel());
    const double BodyRadiusMm = double(LoadParams.RadiusM) * 1000.0;

    // Six low poses (2 m altitude) covering all 6 cube faces, including a +X/-Y face edge at (0, 45).
    struct FPoseSpot { double LatDeg; double LonDeg; };
    const FPoseSpot Spots[] = {
        {  0.0,   0.0}, // Face 0 (+X)
        {  0.0, 180.0}, // Face 1 (-X)
        {  0.0, -90.0}, // Face 2 (+Y in UE left-handed lon)
        {  0.0,  45.0}, // Face 0 (+X) / Face 3 (-Y) shared edge
        { 90.0,   0.0}, // Face 4 (+Z, north pole)
        {-90.0,   0.0}, // Face 5 (-Z, south pole)
    };

    // Four strictly-interior barycentric triples (all weights >= 0.20, sum == 1.0).
    const double Bary[4][3] = {
        {0.25, 0.35, 0.40},
        {0.45, 0.30, 0.25},
        {0.20, 0.50, 0.30},
        {0.33, 0.34, 0.33},
    };

    constexpr int32 SurfaceTriangles = 2 * 64 * 64; // 8,192 surface triangles before skirt
    constexpr int32 TargetPoints = 10000;
    constexpr int32 PointsPerSpot = 1800; // 6 * 1,800 = 10,800 interior points across all 6 faces

    TSet<FSCPlanetNode> TestedTiles;
    uint32 FacesCoveredMask = 0;
    int32 TestedPoints = 0;
    int32 DrawnMisses = 0;
    int32 CanonicalMisses = 0;
    int32 Exceeds1Cm = 0;
    double WorstInteriorErrMm = 0.0;
    double WorstWrongDiagErrMm = 0.0;
    int32 WrongDiagOver1Cm = 0;

    for (const FPoseSpot& Spot : Spots)
    {
        FUCPlanetKey Key;
        Key.LatitudeDeg = Spot.LatDeg;
        Key.LongitudeDeg = Spot.LonDeg;
        Key.AltitudeM = 2.0;
        Key.HeadingDeg = 0.0;
        Key.PitchDeg = -45.0;
        Key.RollDeg = 0.0;
        Key.TimeS = 0.0;
        FUCPlanetLeg Leg;
        Leg.BodyRadiusM = double(LoadParams.RadiusM);
        Leg.Keys = {Key};

        if (!TestTrue(TEXT("set pose"), Host->SetPoseLeg(Leg, 0.0, Spot.LatDeg, Spot.LonDeg, 0.0, -45.0, 0.0, {}, Err)))
            break;
        if (!TestTrue(FString::Printf(TEXT("host settled at (%.0f, %.0f)"), Spot.LatDeg, Spot.LonDeg),
                      PumpUntil([Host] { return Host->IsSettled(); })))
            break;

        TArray<AUCPlanetHost::FDrawnTileInfo> Drawn;
        Host->GetDrawnTiles(Drawn);
        TArray<AUCPlanetHost::FDrawnTileInfo> LeafDrawn;
        for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
        {
            if (Info.Node.Level == LeafLevel && Info.Component && !TestedTiles.Contains(Info.Node))
                LeafDrawn.Add(Info);
        }
        if (!TestTrue(FString::Printf(TEXT("host installed finest-level tiles at (%.0f, %.0f)"), Spot.LatDeg, Spot.LonDeg),
                      !LeafDrawn.IsEmpty()))
            continue;

        // Sort so we deterministically sample distinct faces first (important at the (0, 45) face edge).
        LeafDrawn.Sort([](const AUCPlanetHost::FDrawnTileInfo& A, const AUCPlanetHost::FDrawnTileInfo& B) {
            return A.Node.Key() < B.Node.Key();
        });

        // Pick up to 6 leaf tiles for this pose (prioritizing uncovered faces first).
        TArray<AUCPlanetHost::FDrawnTileInfo> Selected;
        for (const AUCPlanetHost::FDrawnTileInfo& Info : LeafDrawn)
        {
            if ((FacesCoveredMask & (1u << Info.Node.Face)) == 0 && Selected.Num() < 6)
            {
                Selected.Add(Info);
                FacesCoveredMask |= (1u << Info.Node.Face);
            }
        }
        for (const AUCPlanetHost::FDrawnTileInfo& Info : LeafDrawn)
        {
            if (Selected.Num() >= 6) break;
            bool bAlready = false;
            for (const auto& S : Selected) if (S.Node == Info.Node) { bAlready = true; break; }
            if (!bAlready) Selected.Add(Info);
        }

        const int32 PointsPerTile = (PointsPerSpot + Selected.Num() - 1) / Selected.Num();
        int32 SpotPoints = 0;

        for (const AUCPlanetHost::FDrawnTileInfo& Info : Selected)
        {
            TestedTiles.Add(Info.Node);
            FacesCoveredMask |= (1u << Info.Node.Face);

            const UStaticMeshComponent* Comp = Info.Component;
            if (!TestTrue(TEXT("drawn tile component registered"), Comp->IsRegistered())) continue;
            const UStaticMesh* Mesh = Comp->GetStaticMesh();
            if (!TestNotNull(TEXT("drawn tile has static mesh"), Mesh) || !Mesh->GetRenderData() ||
                Mesh->GetRenderData()->LODResources.IsEmpty())
                continue;

            // Use the component's actual installed world transform, never a test-applied transform.
            const FTransform CompTransform = Comp->GetComponentTransform();
            const FStaticMeshLODResources& LOD = Mesh->GetRenderData()->LODResources[0];
            const FPositionVertexBuffer& PosBuf = LOD.VertexBuffers.PositionVertexBuffer;
            const FIndexArrayView Indices = LOD.IndexBuffer.GetArrayView();
            if (!TestTrue(TEXT("surface triangles present"), Indices.Num() >= SurfaceTriangles * 3)) continue;

            // Odd stride ensures both even (A,C,B) and odd (A,D,C) triangle halves of lattice cells are sampled.
            int32 Stride = FMath::Max(1, SurfaceTriangles / PointsPerTile);
            if ((Stride & 1) == 0 && Stride > 1) --Stride;

            int32 TilePoints = 0;
            for (int32 Tri = 0; Tri < SurfaceTriangles && TilePoints < PointsPerTile && SpotPoints < PointsPerSpot; Tri += Stride)
            {
                const uint32 I0 = Indices[Tri * 3 + 0];
                const uint32 I1 = Indices[Tri * 3 + 1];
                const uint32 I2 = Indices[Tri * 3 + 2];
                const FVector P0 = CompTransform.TransformPosition(FVector(PosBuf.VertexPosition(I0)));
                const FVector P1 = CompTransform.TransformPosition(FVector(PosBuf.VertexPosition(I1)));
                const FVector P2 = CompTransform.TransformPosition(FVector(PosBuf.VertexPosition(I2)));

                const double* W = Bary[TestedPoints & 3];
                const FVector Dir = (P0 * W[0] + P1 * W[1] + P2 * W[2]).GetSafeNormal();

                double DrawnHitCm = 0.0;
                if (!TraceRadialTriangle(Dir, P0, P1, P2, DrawnHitCm))
                {
                    ++DrawnMisses;
                }
                else
                {
                    const double DrawnHeightMm = DrawnHitCm * 10.0 - BodyRadiusMm;
                    double CanonicalHeightMm = 0.0;
                    if (!CanonicalCellHeightMm(*Host, BodyK, BodyRadiusMm, Dir, /*bCanonicalDiagonalAC*/ true, CanonicalHeightMm))
                    {
                        ++CanonicalMisses;
                    }
                    else
                    {
                        const double ErrMm = FMath::Abs(DrawnHeightMm - CanonicalHeightMm);
                        WorstInteriorErrMm = FMath::Max(WorstInteriorErrMm, ErrMm);
                        if (ErrMm > 10.0) ++Exceeds1Cm;
                    }

                    // Check the opposite (B-D) diagonal on every 16th point to prove the gate discriminates the diagonal.
                    if ((TestedPoints & 15) == 0)
                    {
                        double WrongDiagMm = 0.0;
                        if (CanonicalCellHeightMm(*Host, BodyK, BodyRadiusMm, Dir, /*bCanonicalDiagonalAC*/ false, WrongDiagMm))
                        {
                            const double WrongErr = FMath::Abs(DrawnHeightMm - WrongDiagMm);
                            WorstWrongDiagErrMm = FMath::Max(WorstWrongDiagErrMm, WrongErr);
                            if (WrongErr > 10.0) ++WrongDiagOver1Cm;
                        }
                    }
                }

                ++TilePoints;
                ++SpotPoints;
                ++TestedPoints;
            }
        }
    }

    Host->Unload();
    Host->Destroy();

    UE_LOGF(LogUCPlanetGateTest, Display,
            "PLANET_GATE_1CM_INTERIOR points=%d tiles=%d faces=0x%02x drawn_misses=%d canonical_misses=%d "
            "over_1cm=%d worst_interior_mm=%.3f wrong_diag_worst_mm=%.3f wrong_diag_over_1cm=%d",
            TestedPoints, TestedTiles.Num(), FacesCoveredMask, DrawnMisses, CanonicalMisses,
            Exceeds1Cm, WorstInteriorErrMm, WorstWrongDiagErrMm, WrongDiagOver1Cm);

    TestEqual(TEXT("all 6 cube faces tested via host-installed leaves"), FacesCoveredMask, 0x3Fu);
    TestTrue(TEXT("at least 10,000 interior points tested"), TestedPoints >= TargetPoints);
    TestEqual(TEXT("every interior ray hit its host-installed drawn triangle"), DrawnMisses, 0);
    TestEqual(TEXT("every interior ray hit its canonical lattice cell"), CanonicalMisses, 0);
    TestEqual(TEXT("zero interior points exceed 1 cm from canonical ground"), Exceeds1Cm, 0);
    TestTrue(FString::Printf(TEXT("worst interior error %.3f mm <= 10 mm"), WorstInteriorErrMm), WorstInteriorErrMm <= 10.0);
    TestTrue(FString::Printf(TEXT("opposite diagonal B-D produces > 1 cm discrepancy (%.3f mm, %d points)"),
                             WorstWrongDiagErrMm, WrongDiagOver1Cm),
             WorstWrongDiagErrMm > 10.0 && WrongDiagOver1Cm > 0);
    TestEqual(TEXT("zero open handles after gate test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}

#if WITH_EDITOR || SC_WITH_MESH_BUILDER
namespace
{
struct FNaniteTileGrid
{
    static constexpr int32 GridN = 16;
    FTransform CompTransform = FTransform::Identity;
    FTransform InvTransform = FTransform::Identity;
    FVector2D MinXY = FVector2D::ZeroVector;
    FVector2D InvSpanXY = FVector2D(1.0, 1.0);
    TArray<FVector> WorldPos;
    TArray<uint32> Indices;
    TArray<int32> Bins[GridN * GridN];

    void Build(const FSCNaniteFinestLevel& Finest, const FTransform& InCompTransform)
    {
        CompTransform = InCompTransform;
        InvTransform = InCompTransform.Inverse();
        const int32 NumVerts = Finest.Positions.Num();
        WorldPos.SetNumUninitialized(NumVerts);
        FVector2D Lo(BIG_NUMBER, BIG_NUMBER);
        FVector2D Hi(-BIG_NUMBER, -BIG_NUMBER);
        for (int32 V = 0; V < NumVerts; ++V)
        {
            const FVector Local(Finest.Positions[V]);
            Lo.X = FMath::Min(Lo.X, Local.X);
            Lo.Y = FMath::Min(Lo.Y, Local.Y);
            Hi.X = FMath::Max(Hi.X, Local.X);
            Hi.Y = FMath::Max(Hi.Y, Local.Y);
            WorldPos[V] = CompTransform.TransformPosition(Local);
        }
        MinXY = Lo;
        const FVector2D Span = Hi - Lo;
        InvSpanXY.X = Span.X > 1e-3 ? (double(GridN) / Span.X) : 1.0;
        InvSpanXY.Y = Span.Y > 1e-3 ? (double(GridN) / Span.Y) : 1.0;

        Indices = Finest.Indices;
        const int32 NumTris = Indices.Num() / 3;
        for (int32 T = 0; T < NumTris; ++T)
        {
            const FVector3f& A = Finest.Positions[Indices[T * 3 + 0]];
            const FVector3f& B = Finest.Positions[Indices[T * 3 + 1]];
            const FVector3f& C = Finest.Positions[Indices[T * 3 + 2]];
            const double TMinX = FMath::Min3(double(A.X), double(B.X), double(C.X));
            const double TMaxX = FMath::Max3(double(A.X), double(B.X), double(C.X));
            const double TMinY = FMath::Min3(double(A.Y), double(B.Y), double(C.Y));
            const double TMaxY = FMath::Max3(double(A.Y), double(B.Y), double(C.Y));
            const int32 X0 = FMath::Clamp(int32(FMath::FloorToDouble((TMinX - MinXY.X) * InvSpanXY.X)), 0, GridN - 1);
            const int32 X1 = FMath::Clamp(int32(FMath::FloorToDouble((TMaxX - MinXY.X) * InvSpanXY.X)), 0, GridN - 1);
            const int32 Y0 = FMath::Clamp(int32(FMath::FloorToDouble((TMinY - MinXY.Y) * InvSpanXY.Y)), 0, GridN - 1);
            const int32 Y1 = FMath::Clamp(int32(FMath::FloorToDouble((TMaxY - MinXY.Y) * InvSpanXY.Y)), 0, GridN - 1);
            for (int32 Y = Y0; Y <= Y1; ++Y)
                for (int32 X = X0; X <= X1; ++X) Bins[Y * GridN + X].Add(T);
        }
    }

    bool TraceRadial(const FVector& Dir, double ApproxRadiusCm, double& OutHitCm) const
    {
        const FVector LocalEst = InvTransform.TransformPosition(Dir * ApproxRadiusCm);
        const int32 CX = FMath::Clamp(int32(FMath::FloorToDouble((LocalEst.X - MinXY.X) * InvSpanXY.X)), 0, GridN - 1);
        const int32 CY = FMath::Clamp(int32(FMath::FloorToDouble((LocalEst.Y - MinXY.Y) * InvSpanXY.Y)), 0, GridN - 1);
        double BestHit = -1.0;
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            const int32 BY = CY + DY;
            if (BY < 0 || BY >= GridN) continue;
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                const int32 BX = CX + DX;
                if (BX < 0 || BX >= GridN) continue;
                for (const int32 T : Bins[BY * GridN + BX])
                {
                    double HitCm = 0.0;
                    if (TraceRadialTriangle(Dir, WorldPos[Indices[T * 3 + 0]], WorldPos[Indices[T * 3 + 1]],
                                            WorldPos[Indices[T * 3 + 2]], HitCm))
                    {
                        // Take the outermost front-facing surface hit (ignores any lower skirt hit).
                        if (HitCm > BestHit) BestHit = HitCm;
                    }
                }
            }
        }
        if (BestHit > 0.0)
        {
            OutHitCm = BestHit;
            return true;
        }
        return false;
    }
};
} // namespace

// WP-W9 §5.3, row L: the 1 cm gate for the Nanite form (what Nanite keeps at its finest level, quantized onto
// Resources.PositionPrecision, with trimmed error counted and proven by a trimmed negative control). Listed on $nightlyTests.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetGate1CmNaniteTest, "UnrealCitizen.Planet.Gate1CmNanite", PlanetGateFlags)
bool FUCPlanetGate1CmNaniteTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;
    FSCMeshes::PrepareNaniteBuilder();

    FGateTestWorld TestWorld;
    UWorld* World = TestWorld.World;

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags |= RF_Transient;
    AUCPlanetHost* Host = World->SpawnActor<AUCPlanetHost>(SpawnParams);
    if (!TestNotNull(TEXT("planet host spawned"), Host)) return false;

    FUCPlanetLoadParams LoadParams;
    LoadParams.BodyId = 0;
    LoadParams.RadiusM = 10000;
    LoadParams.SeaMm = 0;
    LoadParams.Relief = 1.0;
    LoadParams.Seed = uint64(0x7C3A91E500000001ULL);
    LoadParams.Threads = 4;
    LoadParams.CacheDir = TEXT("none");
    LoadParams.bCorpus = true;

    FString Err;
    if (!TestTrue(TEXT("host loaded corpus body: ") + Err, Host->Load(LoadParams, Err)))
    {
        Host->Destroy();
        return false;
    }

    const double Deadline = FPlatformTime::Seconds() + 90.0;
    auto PumpUntil = [&](TFunctionRef<bool()> Cond) -> bool {
        while (!Cond() && !Host->HasBakeFailed() && FPlatformTime::Seconds() < Deadline)
        {
            Host->StepHost(0.016f);
            FPlatformProcess::Sleep(0.002f);
        }
        return Cond();
    };
    if (!TestTrue(TEXT("corpus bake ready"), PumpUntil([Host] { return Host->IsBakeReady(); })))
    {
        Host->Unload();
        Host->Destroy();
        return false;
    }

    const uint8 BodyK = uint8(Host->GetBodyK());
    const uint8 LeafLevel = uint8(Host->GetLeafLevel());
    const double BodyRadiusM = double(LoadParams.RadiusM);
    const double BodyRadiusMm = BodyRadiusM * 1000.0;

    struct FPoseSpot { double LatDeg; double LonDeg; };
    const FPoseSpot Spots[] = {
        {  0.0,   0.0},
        {  0.0, 180.0},
        {  0.0, -90.0},
        {  0.0,  45.0},
        { 90.0,   0.0},
        {-90.0,   0.0},
    };

    struct FSelectedLeaf
    {
        FSCPlanetNode Node;
        FTransform CompTransform;
        UcPlanetTile UcTile{};
        TArray<UcPlanetPost> Posts;
        FSCNaniteFinestLevel Finest;
        FString BuildError;
        bool bBuilt = false;
    };

    TArray<FSelectedLeaf> Leaves;
    TSet<FSCPlanetNode> SeenNodes;
    uint32 FacesCoveredMask = 0;

    for (const FPoseSpot& Spot : Spots)
    {
        FUCPlanetKey Key;
        Key.LatitudeDeg = Spot.LatDeg;
        Key.LongitudeDeg = Spot.LonDeg;
        Key.AltitudeM = 2.0;
        Key.PitchDeg = -45.0;
        FUCPlanetLeg Leg;
        Leg.BodyRadiusM = BodyRadiusM;
        Leg.Keys = {Key};

        if (!TestTrue(TEXT("set pose"), Host->SetPoseLeg(Leg, 0.0, Spot.LatDeg, Spot.LonDeg, 0.0, -45.0, 0.0, {}, Err)))
            break;
        if (!TestTrue(FString::Printf(TEXT("host settled at (%.0f, %.0f)"), Spot.LatDeg, Spot.LonDeg),
                      PumpUntil([Host] { return Host->IsSettled(); })))
            break;

        TArray<AUCPlanetHost::FDrawnTileInfo> Drawn;
        Host->GetDrawnTiles(Drawn);
        TArray<AUCPlanetHost::FDrawnTileInfo> LeafDrawn;
        for (const AUCPlanetHost::FDrawnTileInfo& Info : Drawn)
        {
            if (Info.Node.Level == LeafLevel && Info.Component && !SeenNodes.Contains(Info.Node))
                LeafDrawn.Add(Info);
        }
        LeafDrawn.Sort([](const AUCPlanetHost::FDrawnTileInfo& A, const AUCPlanetHost::FDrawnTileInfo& B) {
            return A.Node.Key() < B.Node.Key();
        });

        TArray<AUCPlanetHost::FDrawnTileInfo> Picked;
        for (const AUCPlanetHost::FDrawnTileInfo& Info : LeafDrawn)
        {
            if ((FacesCoveredMask & (1u << Info.Node.Face)) == 0 && Picked.Num() < 6)
            {
                Picked.Add(Info);
                FacesCoveredMask |= (1u << Info.Node.Face);
            }
        }
        for (const AUCPlanetHost::FDrawnTileInfo& Info : LeafDrawn)
        {
            if (Picked.Num() >= 6) break;
            if (!Picked.ContainsByPredicate([&Info](const auto& S) { return S.Node == Info.Node; }))
                Picked.Add(Info);
        }

        for (const AUCPlanetHost::FDrawnTileInfo& Info : Picked)
        {
            SeenNodes.Add(Info.Node);
            FacesCoveredMask |= (1u << Info.Node.Face);
            FSelectedLeaf& Leaf = Leaves.AddDefaulted_GetRef();
            Leaf.Node = Info.Node;
            Leaf.CompTransform = Info.Component->GetComponentTransform();
            TestTrue(TEXT("queried ucsim tile"), Host->QueryTile(Info.Node, Leaf.UcTile, Leaf.Posts));
        }
    }

    // Build Nanite finest-level data for all 36 host-selected leaf tiles in parallel.
    ParallelFor(Leaves.Num(), [&](int32 Idx) {
        FSelectedLeaf& Leaf = Leaves[Idx];
        FSCDerivedMesh Derived;
        FUCPlanetTilePlacement Placement;
        if (!UCPlanetTileMesh::Describe(Leaf.UcTile, Leaf.Posts, BodyRadiusM, Derived, Placement, Leaf.BuildError, true))
            return;
        const FString Label = FString::Printf(TEXT("Gate1CmNanite_%u_%u_%u_%u"),
                                              Leaf.Node.Face, Leaf.Node.Level, Leaf.Node.I, Leaf.Node.J);
        Leaf.bBuilt = FSCMeshes::BuildNaniteFinestLevel(Derived, Label, Leaf.Finest, Leaf.BuildError);
    });

    const double Bary[4][3] = {
        {0.25, 0.35, 0.40},
        {0.45, 0.30, 0.25},
        {0.20, 0.50, 0.30},
        {0.33, 0.34, 0.33},
    };
    constexpr int32 InteriorCells = 62 * 62; // strictly inside [1..62] x [1..62], clear of tile skirts
    constexpr int32 PointsPerTile = 300;     // 36 * 300 = 10,800 >= 10,000 points across all 6 faces
    constexpr int32 CellStride = 11;         // coprime to 62, covers both halves of cells evenly

    int32 TestedPoints = 0;
    int32 NaniteMisses = 0;
    int32 CanonicalMisses = 0;
    int32 Exceeds1Cm = 0;
    double WorstNaniteErrMm = 0.0;
    int32 MinPositionPrecision = MAX_int32;
    int32 SteepestIdx = 0;
    int32 SteepestReliefMm = -1;

    for (int32 Idx = 0; Idx < Leaves.Num(); ++Idx)
    {
        const FSelectedLeaf& Leaf = Leaves[Idx];
        if (!TestTrue(FString::Printf(TEXT("Nanite finest build succeeded (%s)"), *Leaf.BuildError), Leaf.bBuilt))
            continue;
        TestTrue(TEXT("Nanite produced clusters"), Leaf.Finest.NumClusters > 0);
        TestTrue(TEXT("Nanite produced root pages"), Leaf.Finest.NumRootPages > 0);
        TestEqual(TEXT("untrimmed planet Nanite keeps all source triangles"),
                  Leaf.Finest.NumKeptTriangles, Leaf.Finest.NumSourceTriangles);
        MinPositionPrecision = FMath::Min(MinPositionPrecision, Leaf.Finest.PositionPrecision);

        const int32 ReliefMm = Leaf.UcTile.height_range_mm[1] - Leaf.UcTile.height_range_mm[0];
        if (ReliefMm > SteepestReliefMm)
        {
            SteepestReliefMm = ReliefMm;
            SteepestIdx = Idx;
        }

        FNaniteTileGrid Grid;
        Grid.Build(Leaf.Finest, Leaf.CompTransform);
        const double ApproxRadiusCm = (BodyRadiusMm + 0.5 * double(Leaf.UcTile.height_range_mm[0] + Leaf.UcTile.height_range_mm[1])) * 0.1;
        const uint32 BaseI = Leaf.Node.I * 64u;
        const uint32 BaseJ = Leaf.Node.J * 64u;

        for (int32 P = 0; P < PointsPerTile; ++P)
        {
            const int32 CellIdx = (P * CellStride) % InteriorCells;
            const uint32 CI = BaseI + 1u + uint32(CellIdx % 62);
            const uint32 CJ = BaseJ + 1u + uint32(CellIdx / 62);
            const FVector DA = SCPlanetLattice::PostDirection(Leaf.Node.Face, BodyK, CI, CJ);
            const FVector DB = SCPlanetLattice::PostDirection(Leaf.Node.Face, BodyK, CI + 1, CJ);
            const FVector DC = SCPlanetLattice::PostDirection(Leaf.Node.Face, BodyK, CI + 1, CJ + 1);
            const FVector DD = SCPlanetLattice::PostDirection(Leaf.Node.Face, BodyK, CI, CJ + 1);

            const double* W = Bary[TestedPoints & 3];
            const bool bUpperHalf = (P & 1) != 0;
            const FVector Dir = (bUpperHalf ? (DA * W[0] + DD * W[1] + DC * W[2])
                                            : (DA * W[0] + DC * W[1] + DB * W[2])).GetSafeNormal();

            double NaniteHitCm = 0.0;
            if (!Grid.TraceRadial(Dir, ApproxRadiusCm, NaniteHitCm))
            {
                ++NaniteMisses;
            }
            else
            {
                const double NaniteHeightMm = NaniteHitCm * 10.0 - BodyRadiusMm;
                double CanonicalHeightMm = 0.0;
                if (!CanonicalCellHeightMm(*Host, BodyK, BodyRadiusMm, Dir, true, CanonicalHeightMm))
                {
                    ++CanonicalMisses;
                }
                else
                {
                    const double ErrMm = FMath::Abs(NaniteHeightMm - CanonicalHeightMm);
                    WorstNaniteErrMm = FMath::Max(WorstNaniteErrMm, ErrMm);
                    if (ErrMm > 10.0) ++Exceeds1Cm;
                }
            }
            ++TestedPoints;
        }
    }

    // Negative control: verify trimmed Nanite error is caught by the gate when KeepPercentTriangles / TrimRelativeError trims the mesh.
    double WorstTrimmedErrMm = 0.0;
    int32 TrimmedOver1Cm = 0;
    uint32 TrimmedKeptTris = 0;
    uint32 TrimmedSourceTris = 0;
    if (Leaves.IsValidIndex(SteepestIdx))
    {
        const FSelectedLeaf& Steep = Leaves[SteepestIdx];
        FSCDerivedMesh Derived;
        FUCPlanetTilePlacement Placement;
        FString TrimErr;
        if (TestTrue(TEXT("described steepest leaf for trim control"),
                     UCPlanetTileMesh::Describe(Steep.UcTile, Steep.Posts, BodyRadiusM, Derived, Placement, TrimErr, true)))
        {
            FMeshNaniteSettings TrimSettings = FSCMeshes::NaniteSettings(Derived);
            TrimSettings.KeepPercentTriangles = 0.05f;
            TrimSettings.TrimRelativeError = 5.0f;
            FSCNaniteFinestLevel Trimmed;
            if (TestTrue(TEXT("built trimmed Nanite control: ") + TrimErr,
                         FSCMeshes::BuildNaniteFinestLevel(Derived, TEXT("Gate1CmNanite_TrimControl"), Trimmed, TrimErr, &TrimSettings)))
            {
                TrimmedKeptTris = Trimmed.NumKeptTriangles;
                TrimmedSourceTris = Trimmed.NumSourceTriangles;
                FNaniteTileGrid TrimGrid;
                TrimGrid.Build(Trimmed, Steep.CompTransform);
                const double ApproxRadiusCm = (BodyRadiusMm + 0.5 * double(Steep.UcTile.height_range_mm[0] + Steep.UcTile.height_range_mm[1])) * 0.1;
                const uint32 BaseI = Steep.Node.I * 64u;
                const uint32 BaseJ = Steep.Node.J * 64u;
                for (int32 P = 0; P < PointsPerTile; ++P)
                {
                    const int32 CellIdx = (P * CellStride) % InteriorCells;
                    const uint32 CI = BaseI + 1u + uint32(CellIdx % 62);
                    const uint32 CJ = BaseJ + 1u + uint32(CellIdx / 62);
                    const FVector DA = SCPlanetLattice::PostDirection(Steep.Node.Face, BodyK, CI, CJ);
                    const FVector DB = SCPlanetLattice::PostDirection(Steep.Node.Face, BodyK, CI + 1, CJ);
                    const FVector DC = SCPlanetLattice::PostDirection(Steep.Node.Face, BodyK, CI + 1, CJ + 1);
                    const FVector DD = SCPlanetLattice::PostDirection(Steep.Node.Face, BodyK, CI, CJ + 1);
                    const double* W = Bary[P & 3];
                    const FVector Dir = ((P & 1) ? (DA * W[0] + DD * W[1] + DC * W[2])
                                                 : (DA * W[0] + DC * W[1] + DB * W[2])).GetSafeNormal();
                    double HitCm = 0.0, CanonMm = 0.0;
                    if (TrimGrid.TraceRadial(Dir, ApproxRadiusCm, HitCm) &&
                        CanonicalCellHeightMm(*Host, BodyK, BodyRadiusMm, Dir, true, CanonMm))
                    {
                        const double ErrMm = FMath::Abs(HitCm * 10.0 - BodyRadiusMm - CanonMm);
                        WorstTrimmedErrMm = FMath::Max(WorstTrimmedErrMm, ErrMm);
                        if (ErrMm > 10.0) ++TrimmedOver1Cm;
                    }
                }
            }
        }
    }

    Host->Unload();
    Host->Destroy();

    UE_LOGF(LogUCPlanetGateTest, Display,
            "PLANET_GATE_1CM_NANITE points=%d tiles=%d faces=0x%02x min_pos_prec=%d nanite_misses=%d canonical_misses=%d "
            "over_1cm=%d worst_nanite_mm=%.3f trim_kept=%u/%u trim_worst_mm=%.3f trim_over_1cm=%d",
            TestedPoints, Leaves.Num(), FacesCoveredMask, MinPositionPrecision, NaniteMisses, CanonicalMisses,
            Exceeds1Cm, WorstNaniteErrMm, TrimmedKeptTris, TrimmedSourceTris, WorstTrimmedErrMm, TrimmedOver1Cm);

    TestEqual(TEXT("all 6 cube faces tested via Nanite finest level"), FacesCoveredMask, 0x3Fu);
    TestTrue(TEXT("at least 10,000 interior points tested on Nanite finest level"), TestedPoints >= 10000);
    TestEqual(TEXT("zero Nanite ray misses"), NaniteMisses, 0);
    TestEqual(TEXT("zero canonical ray misses"), CanonicalMisses, 0);
    TestEqual(TEXT("zero Nanite points exceed 1 cm from canonical ground"), Exceeds1Cm, 0);
    TestTrue(FString::Printf(TEXT("worst Nanite finest-level error %.3f mm <= 10 mm"), WorstNaniteErrMm), WorstNaniteErrMm <= 10.0);
    TestTrue(FString::Printf(TEXT("trimmed negative control reduced triangles (%u < %u) and exceeded 1 cm (%.3f mm, %d points)"),
                             TrimmedKeptTris, TrimmedSourceTris, WorstTrimmedErrMm, TrimmedOver1Cm),
             TrimmedKeptTris < TrimmedSourceTris && WorstTrimmedErrMm > 10.0 && TrimmedOver1Cm > 0);
    TestEqual(TEXT("zero open handles after Nanite gate test"), AUCPlanetHost::OpenHandleCount(), 0);
    return !HasAnyErrors();
}
#endif
#endif
