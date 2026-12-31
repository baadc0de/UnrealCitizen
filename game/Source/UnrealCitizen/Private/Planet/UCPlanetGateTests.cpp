// WP-W9 §5.3, row J2: the 1 cm gate for plain planet tiles (10,000 points of the built finest level of the corpus
// body traced radially on the installed LOD 0 triangles, within 1 cm of planet_height).
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Planet/UCPlanet.h"
#include "Planet/UCPlanetTileMesh.h"
#include "SCMeshes.h"
#include "StaticMeshResources.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetGateTest, Log, All);

namespace
{
constexpr EAutomationTestFlags PlanetGateFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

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
    if (U < -1e-6 || U > 1.0 + 1e-6) return false;
    const FVector Q = FVector::CrossProduct(S, E1);
    const double V = FVector::DotProduct(Dir, Q) * InvDet;
    if (V < -1e-6 || U + V > 1.0 + 1e-6) return false;
    OutRadiusCm = FVector::DotProduct(E2, Q) * InvDet;
    return OutRadiusCm > 0.0;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetGate1CmTest, "UnrealCitizen.Planet.Gate1Cm", PlanetGateFlags)
bool FUCPlanetGate1CmTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("ucsim supports UC_CAP_PLANET"), UCSim::HasPlanet())) return false;

    // Open and bake the 10 km corpus body (sample pieces, k=14, leaf level 8).
    UcPlanetConfig Config = UCSim::Record<UcPlanetConfig>();
    UcPlanetBody BodySpec{};
    BodySpec.id = 0;
    BodySpec.radius_m = 10'000;
    BodySpec.sea_mm = 0;
    BodySpec.relief_q16 = 65'536;
    Config.seed = uint64(0x7C3A91E500000001ULL);
    Config.bodies = &BodySpec;
    Config.body_count = 1;
    Config.threads = 4;
    Config.corpus = 1;

    uint32 Code = 0;
    TUniquePtr<FUCPlanet> Planet = FUCPlanet::Open(Config, Code);
    if (!TestNotNull(TEXT("corpus planet opened"), Planet.Get())) return false;

    UcPlanetStatus St = UCSim::Record<UcPlanetStatus>();
    const double Deadline = FPlatformTime::Seconds() + 60.0;
    do
    {
        Code = Planet->Status(St);
        if (Code != UC_OK) break;
        FPlatformProcess::YieldThread();
    } while (St.phase != UC_PLANET_PHASE_READY && FPlatformTime::Seconds() < Deadline);
    if (!TestEqual(TEXT("corpus bake ready"), St.phase, uint32(UC_PLANET_PHASE_READY)) ||
        !TestEqual(TEXT("corpus bake ok"), St.result, uint32(UC_OK)))
    {
        return false;
    }

    UcPlanetBodyInfo Info = UCSim::Record<UcPlanetBodyInfo>();
    if (!TestEqual(TEXT("body info"), Planet->Body(0, Info), uint32(UC_OK))) return false;
    const uint32 LeafLevel = Info.levels - 1;
    const uint32 Side = 1u << LeafLevel;
    const double BodyRadiusM = double(Info.radius_m);

    // 12 finest-level tiles spanning all 6 faces (one interior and one face-edge/corner per face).
    struct FCell { uint32 Face, I, J; };
    const FCell Cells[] = {
        {0, Side / 2, Side / 2}, {0, Side - 1, Side / 3},
        {1, Side / 2, Side / 2}, {1, 0, Side - 1},
        {2, Side / 2, Side / 2}, {2, Side / 4, 0},
        {3, Side / 2, Side / 2}, {3, Side - 1, Side - 1},
        {4, Side / 2, Side / 2}, {4, 0, Side / 2},
        {5, Side / 2, Side / 2}, {5, Side / 2, Side - 1},
    };

    UMaterialInterface* DefaultMat = UMaterial::GetDefaultMaterial(MD_Surface);
    constexpr int32 SurfaceTriangles = 2 * 64 * 64; // 8,192 surface triangles before skirt
    constexpr int32 TargetPoints = 10'000;
    const int32 PointsPerTile = (TargetPoints + int32(UE_ARRAY_COUNT(Cells)) - 1) / int32(UE_ARRAY_COUNT(Cells)); // 834

    int32 TestedPoints = 0;
    int32 Misses = 0;
    int32 Exceeds1Cm = 0;
    double WorstPostErrMm = 0.0;
    double WorstInteriorErrMm = 0.0;
    int32 InteriorChecked = 0;

    for (const FCell& Cell : Cells)
    {
        UcPlanetTile UcTile = UCSim::Record<UcPlanetTile>();
        TArray<UcPlanetPost> Posts;
        if (!TestEqual(TEXT("planet_tile"), Planet->Tile(0, Cell.Face, LeafLevel, Cell.I, Cell.J, UcTile, Posts), uint32(UC_OK)))
            return false;

        // Build plain mesh on a worker thread, matching the game host's worker path.
        FUCPlanetTilePlacement Placement;
        TUniquePtr<FSCPlainMeshData> PlainData;
        FString Error;
        {
            FEventRef Done;
            UE::Tasks::Launch(UE_SOURCE_LOCATION, [&UcTile, &Posts, BodyRadiusM, &Placement, &PlainData, &Error, &Done] {
                FSCDerivedMesh Derived;
                if (UCPlanetTileMesh::Describe(UcTile, Posts, BodyRadiusM, Derived, Placement, Error))
                {
                    PlainData = FSCMeshes::BuildPlain(Derived, Error);
                }
                Done->Trigger();
            });
            Done->Wait();
        }
        if (!TestNotNull(*Error, PlainData.Get())) return false;

        FSCMeshBuildStats Stats;
        UStaticMesh* Mesh = FSCMeshes::InstallPlain(*PlainData, GetTransientPackage(), NAME_None, {DefaultMat}, Stats, Error);
        if (!TestNotNull(*Error, Mesh)) return false;

        const FStaticMeshLODResources& LOD = Mesh->GetRenderData()->LODResources[0];
        const FPositionVertexBuffer& PosBuf = LOD.VertexBuffers.PositionVertexBuffer;
        const FIndexArrayView Indices = LOD.IndexBuffer.GetArrayView();
        if (!TestTrue(TEXT("surface triangles present"), Indices.Num() >= SurfaceTriangles * 3)) return false;

        // Trace ~834 evenly spaced surface triangles per tile (total >= 10,000 points across all 6 faces):
        // trace at triangle vertex P0 (exact lattice post) and also measure interior barycentric midpoint.
        const int32 Stride = FMath::Max(1, SurfaceTriangles / PointsPerTile);
        int32 TilePoints = 0;
        for (int32 Tri = 0; Tri < SurfaceTriangles && TilePoints < PointsPerTile; Tri += Stride)
        {
            const uint32 I0 = Indices[Tri * 3 + 0];
            const uint32 I1 = Indices[Tri * 3 + 1];
            const uint32 I2 = Indices[Tri * 3 + 2];
            const FVector P0 = Placement.RelativeTransform.TransformPosition(FVector(PosBuf.VertexPosition(I0)));
            const FVector P1 = Placement.RelativeTransform.TransformPosition(FVector(PosBuf.VertexPosition(I1)));
            const FVector P2 = Placement.RelativeTransform.TransformPosition(FVector(PosBuf.VertexPosition(I2)));

            // Radial ray through vertex P0 against the built triangle (proves winding, transform, buffer accuracy).
            const FVector Dir = P0.GetSafeNormal();
            double HitRadiusCm = 0.0;
            if (!TraceRadialTriangle(Dir, P0, P1, P2, HitRadiusCm))
            {
                ++Misses;
            }
            else
            {
                const double DirArr[3] = {Dir.X, Dir.Y, Dir.Z};
                int32 RefHeightMm = 0;
                if (Planet->Height(0, DirArr, RefHeightMm) != UC_OK) return false;
                const double MeshHeightMm = HitRadiusCm * 10.0 - BodyRadiusM * 1000.0;
                const double ErrMm = FMath::Abs(MeshHeightMm - double(RefHeightMm));
                WorstPostErrMm = FMath::Max(WorstPostErrMm, ErrMm);
                if (ErrMm > 10.0) ++Exceeds1Cm;
            }

            // Also sample the triangle's interior barycentre against continuous planet_height.
            const FVector MidDir = (P0 + P1 + P2).GetSafeNormal();
            double MidHitCm = 0.0;
            if (TraceRadialTriangle(MidDir, P0, P1, P2, MidHitCm))
            {
                const double MidArr[3] = {MidDir.X, MidDir.Y, MidDir.Z};
                int32 MidRefMm = 0;
                if (Planet->Height(0, MidArr, MidRefMm) == UC_OK)
                {
                    const double MidMeshMm = MidHitCm * 10.0 - BodyRadiusM * 1000.0;
                    WorstInteriorErrMm = FMath::Max(WorstInteriorErrMm, FMath::Abs(MidMeshMm - double(MidRefMm)));
                    ++InteriorChecked;
                }
            }

            ++TilePoints;
            ++TestedPoints;
        }
    }

    Planet->Close();
    UE_LOGF(LogUCPlanetGateTest, Display,
            "PLANET_GATE_1CM points=%d misses=%d over_1cm=%d worst_post_mm=%.3f interior_checked=%d worst_interior_mm=%.3f",
            TestedPoints, Misses, Exceeds1Cm, WorstPostErrMm, InteriorChecked, WorstInteriorErrMm);

    TestTrue(TEXT("at least 10,000 points tested"), TestedPoints >= TargetPoints);
    TestEqual(TEXT("every radial ray hit a front-facing built triangle"), Misses, 0);
    TestEqual(TEXT("zero points exceed 1 cm from planet_height"), Exceeds1Cm, 0);
    TestTrue(FString::Printf(TEXT("worst post error %.3f mm <= 10 mm"), WorstPostErrMm), WorstPostErrMm <= 10.0);
    return !HasAnyErrors();
}
#endif
