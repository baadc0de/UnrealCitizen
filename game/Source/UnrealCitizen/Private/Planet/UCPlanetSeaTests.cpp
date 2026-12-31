#include "Planet/UCPlanetTileMesh.h"
#include "Planet/UCPlanetSea.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/SCPlanetSelection.h"
#include "Planet/UCSky.h"
#include "Materials/Material.h"
#if WITH_EDITOR
#include "Materials/MaterialEditorOnlyData.h"
#endif
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include <cmath>

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaTest, "UnrealCitizen.Planet.SeaDepth",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaTest::RunTest(const FString&)
{
    UcPlanetTile Tile = UCSim::Record<UcPlanetTile>();
    Tile.face = 4;
    Tile.level = 12;
    Tile.i = Tile.j = 2048;
    constexpr double RadiusM = 1000000.0;
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    const FVector Up = SCPlanetLattice::NodeCenterDirection({uint8(Tile.face), uint8(Tile.level), Tile.i, Tile.j});
    const FVector AxisX = FVector::VectorPlaneProject(FVector::XAxisVector, Up).GetSafeNormal();
    const FVector AxisY = FVector::CrossProduct(Up, AxisX);
    for (int32 I = 0; I < 3; ++I)
    {
        Tile.center_mm[I] = FMath::RoundToInt64(Up[I] * RadiusM * 1000.0);
        Tile.axes[0][I] = AxisX[I];
        Tile.axes[1][I] = AxisY[I];
        Tile.axes[2][I] = Up[I];
    }
    const FVector CentreMm(Tile.center_mm[0], Tile.center_mm[1], Tile.center_mm[2]);
    const FTransform PostFrame(FMatrix(AxisX, AxisY, Up, FVector::ZeroVector).ToQuat(), CentreMm);
    Tile.height_range_mm[0] = 750;
    Tile.height_range_mm[1] = 1250;
    TArray<UcPlanetPost> Posts;
    Posts.SetNumZeroed(UC_PLANET_TILE_POSTS);
    for (int32 Y = 0; Y < UC_PLANET_TILE_SIDE; ++Y)
        for (int32 X = 0; X < UC_PLANET_TILE_SIDE; ++X)
        {
            UcPlanetPost& Post = Posts[Y * UC_PLANET_TILE_SIDE + X];
            Post.height_mm = X % 2 ? 750 : 1250;
            const FVector Dir = SCPlanetLattice::PostDirection(Tile.face, Tile.level + 6, Tile.i * Quads + X - 1, Tile.j * Quads + Y - 1);
            const FVector Local = PostFrame.InverseTransformPositionNoScale(Dir * (RadiusM * 1000.0 + Post.height_mm));
            for (int32 I = 0; I < 3; ++I) Post.position_mm[I] = float(Local[I]);
        }

    FSCDerivedMesh Mesh;
    FUCPlanetTilePlacement Placement;
    FString Error;
    if (!TestTrue(TEXT("build a tile crossing a sea at 1 m"), UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Mesh, Placement, Error, 1000)))
        return false;
    if (!TestEqual(TEXT("ground, sea surface and sea skirt slots"), Mesh.MaterialNames.Num(), 3)) return false;

    const FStaticMeshConstAttributes Attributes(Mesh.Description);
    const auto Colours = Attributes.GetVertexInstanceColors();
    const auto Positions = Attributes.GetVertexPositions();
    const auto Triangle = Mesh.Description.GetPolygonGroupTriangles(FPolygonGroupID(1))[0];
    const auto Corners = Mesh.Description.GetTriangleVertexInstances(Triangle);
    auto DepthM = [&](FVertexInstanceID Corner) {
        const FColor Colour = FLinearColor(Colours[Corner]).ToFColorSRGB();
        return (int32(Colour.R) * 256 + int32(Colour.G) - 32768) / 32.0;
    };
    TestEqual(TEXT("depth at the wet post"), DepthM(Corners[0]), 0.25);
    TestEqual(TEXT("the dry post keeps its signed depth"), DepthM(Corners[2]), -0.25);
    TestEqual(TEXT("depth interpolates to zero at the shore"), (DepthM(Corners[0]) + DepthM(Corners[2])) * 0.5, 0.0);
    const FVector Position = Placement.RelativeTransform.TransformPosition(FVector(Positions[Mesh.Description.GetVertexInstanceVertex(Corners[0])]));
    TestNearlyEqual(TEXT("sea lies on its body sphere within shoreline bias"), Position.Size(), 100000100.0, 3.0);
    const TUniquePtr<FSCPlainMeshData> Plain = FSCMeshes::BuildPlain(Mesh, Error);
    if (!TestNotNull(TEXT("build a plain shore mesh"), Plain.Get())) return false;
    UCPlanetSea::SetSectionFlags(*Plain);
    const auto& Sections = Plain->Render->LODResources[0].Sections;
    if (!TestEqual(TEXT("plain shore renders all three sections"), Sections.Num(), 3)) return false;
    TestTrue(TEXT("land casts shadows onto water"), Sections[0].bCastShadow);
    TestTrue(TEXT("the sea surface casts its horizon shadow"), Sections[1].bCastShadow);
    TestFalse(TEXT("sea surface stays out of static ray-tracing BLAS"), Sections[1].bVisibleInRayTracing);
    TestEqual(TEXT("the casting sea surface has only grid triangles"), Sections[1].NumTriangles, uint32(2 * Quads * Quads));
    TestFalse(TEXT("sea skirts cast no shadows onto water"), Sections[2].bCastShadow);
    TestFalse(TEXT("sea skirts stay out of static ray-tracing BLAS"), Sections[2].bVisibleInRayTracing);

#if WITH_EDITOR || SC_WITH_MESH_BUILDER
    // Verify the Nanite build path keeps the same 3 slots (ground, sea surface, sea skirt), skirt shadow exclusion,
    // and signed-depth vertex colours for wet sand/foam.
    FSCMeshes::PrepareNaniteBuilder();
    FSCDerivedMesh NaniteShore;
    FUCPlanetTilePlacement NanitePlacement;
    if (!TestTrue(TEXT("describe a Nanite shore tile"),
                  UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, NaniteShore, NanitePlacement, Error, 1000, true)))
        return false;
    TestTrue(TEXT("Nanite shore tile enables Nanite"), NaniteShore.bEnableNanite);
    TestTrue(TEXT("Nanite shore marks skirt slot non-shadow-casting"), NaniteShore.NoShadowSlots.Contains(2));
    FSCNaniteBuildCheck NaniteCheck;
    if (!TestTrue(TEXT("build Nanite shore tile: ") + Error,
                  FSCMeshes::BuildNaniteForGate(NaniteShore, TEXT("SeaDepthNaniteShore"), NaniteCheck, Error)))
        return false;
    if (TestEqual(TEXT("Nanite shore keeps all 3 sections"), NaniteCheck.SectionCastShadows.Num(), 3))
    {
        TestTrue(TEXT("Nanite land section casts shadows"), NaniteCheck.SectionCastShadows[0]);
        TestTrue(TEXT("Nanite sea surface section casts shadows"), NaniteCheck.SectionCastShadows[1]);
        TestFalse(TEXT("Nanite sea skirt stays out of shadow maps"), NaniteCheck.SectionCastShadows[2]);
    }
    TestEqual(TEXT("Nanite shore kept all triangles including sea skirts"),
              NaniteCheck.NumKeptTriangles, NaniteCheck.NumSourceTriangles);
    TestEqual(TEXT("Nanite shore preserves vertex colours for every corner"),
              NaniteCheck.InputColors.Num(), NaniteCheck.InputPositions.Num());
    bool bFoundWetColor = false, bFoundDryColor = false;
    for (const FColor& C : NaniteCheck.InputColors)
    {
        const double D = (int32(C.R) * 256 + int32(C.G) - 32768) / 32.0;
        if (FMath::IsNearlyEqual(D, 0.25, 1e-4) && C.B == 0 && C.A == 255) bFoundWetColor = true;
        if (FMath::IsNearlyEqual(D, -0.25, 1e-4) && C.B == 0 && C.A == 255) bFoundDryColor = true;
    }
    TestTrue(TEXT("Nanite shore carries exact wet and dry signed-depth vertex colours"), bFoundWetColor && bFoundDryColor);
#endif

    Tile.height_range_mm[0] = Tile.height_range_mm[1] = -1000;
    for (UcPlanetPost& Post : Posts) Post.height_mm = -1000;
    if (!TestTrue(TEXT("build a submerged tile"), UCPlanetTileMesh::Describe(Tile, Posts, RadiusM, Mesh, Placement, Error, 1000)))
        return false;
    TestEqual(TEXT("submerged tile's draw bound reaches the sea surface"), Placement.MaxHeightM, 1.0);
    for (FTriangleID Id : Mesh.Description.Triangles().GetElementIDs())
        if (!TestTrue(TEXT("a submerged tile has no ground triangles"), Mesh.Description.GetTrianglePolygonGroup(Id).GetValue() != 0))
            return false;
    const TUniquePtr<FSCPlainMeshData> Ocean = FSCMeshes::BuildPlain(Mesh, Error);
    if (!TestNotNull(TEXT("build a plain open ocean tile"), Ocean.Get())) return false;
    UCPlanetSea::SetSectionFlags(*Ocean);
    const auto& OceanSections = Ocean->Render->LODResources[0].Sections;
    TestEqual(TEXT("ocean draws surface and skirt only"), OceanSections.Num(), 2);
    if (OceanSections.Num() == 2)
    {
        TestTrue(TEXT("open water still casts its horizon shadow"), OceanSections[0].bCastShadow);
        TestFalse(TEXT("its skirts remain out of shadow maps"), OceanSections[1].bCastShadow);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaClockTest, "UnrealCitizen.Planet.SeaClock",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaClockTest::RunTest(const FString&)
{
    constexpr uint64 Period = 64 * 60;
    constexpr uint64 Late = (uint64(1) << 42) * Period;
    TestEqual(TEXT("the same tick gives the same phase after many periods"), UCPlanetSea::PhaseAtTick(Late + 11), UCPlanetSea::PhaseAtTick(11));
    TestNearlyEqual(TEXT("one tick advances the late clock by one phase step"),
                    UCPlanetSea::PhaseAtTick(Late + 12) - UCPlanetSea::PhaseAtTick(Late + 11), 1.f / Period, 1e-8f);
    TestEqual(TEXT("a full period wraps to zero"), UCPlanetSea::PhaseAtTick(Late), 0.f);
    UMaterialInstanceDynamic* Sea = UCPlanetSea::CreateMaterial(*GetTransientPackage());
    if (!TestNotNull(TEXT("load the sea master"), Sea)) return false;
    TestTrue(TEXT("the saved sea master supports Nanite"), Sea->GetMaterial()->GetUsageByFlag(MATUSAGE_Nanite));
    float Phase = -1.f;
    TestTrue(TEXT("the sea master has a shared phase scalar"), Sea->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("WavePhase")), Phase));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaPhaseTest, "UnrealCitizen.Planet.SeaPhase",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaPhaseTest::RunTest(const FString&)
{
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    constexpr double RadiusM = 1000000.0;
    constexpr double CellCm = 25600.0;
    TArray<UcPlanetPost> Posts;
    Posts.SetNumZeroed(UC_PLANET_TILE_POSTS);

    for (const FSCPlanetNode Node : {FSCPlanetNode{0, 10, 527, 643}, FSCPlanetNode{0, 10, 1023, 643}})
    {
        const FSCPlanetNode Neighbour = SCPlanetLattice::StepNode(Node, 1, 0);
        const FVector Up = SCPlanetLattice::PostDirection(Node.Face, Node.Level + 6, (Node.I + 1) * Quads, Node.J * Quads + Quads / 2);
        const FVector SharedPoint = Up * (RadiusM * 100.0 - 2.0);
        for (const FSCPlanetNode TileNode : {Node, Neighbour, Neighbour.Parent()})
        {
            UcPlanetTile Tile = UCSim::Record<UcPlanetTile>();
            Tile.face = TileNode.Face;
            Tile.level = TileNode.Level;
            Tile.i = TileNode.I;
            Tile.j = TileNode.J;
            const FVector Radial = SCPlanetLattice::NodeCenterDirection(TileNode);
            const FTransform Placement(FRotationMatrix::MakeFromZ(Radial).ToQuat(), Radial * RadiusM * 100.0);
            FSCDerivedMesh Mesh;
            UCPlanetSea::Append(Tile, Posts, RadiusM, 0, Placement, Mesh);
            const FStaticMeshConstAttributes Attributes(Mesh.Description);
            const auto Positions = Attributes.GetVertexPositions();
            const auto UVs = Attributes.GetVertexInstanceUVs();

            bool bFound = false;
            bool bSkirtOverlaps = false;
            for (const FVertexInstanceID Corner : Mesh.Description.VertexInstances().GetElementIDs())
            {
                const FVector Position = Placement.TransformPosition(FVector(Positions[Mesh.Description.GetVertexInstanceVertex(Corner)]));
                const FVector2f LocalXY = UVs.Get(Corner, 0);
                const FVector2f LocalZCellZ = UVs.Get(Corner, 1);
                const FVector2f CellXY = UVs.Get(Corner, 2);
                const FVector Local(LocalXY.X, LocalXY.Y, LocalZCellZ.X);
                const FVector Cell(CellXY.X, CellXY.Y, LocalZCellZ.Y);
                const FVector WavePoint = (Cell + Local) * CellCm;
                if (Position.Equals(SharedPoint, 0.1))
                {
                    TestTrue(TEXT("split wave coordinates reconstruct the same point across tiles, levels and faces"),
                             WavePoint.Equals(SharedPoint, 0.1));
                    bFound = true;
                }
                else if (WavePoint.Equals(SharedPoint, 0.1))
                {
                    const FVector Outward = FVector::VectorPlaneProject(SharedPoint - Placement.GetLocation(), Up).GetSafeNormal();
                    bSkirtOverlaps = FVector::DotProduct(Position - SharedPoint, Outward) > 1.0;
                }
            }
            TestTrue(TEXT("the neighbour has the shared sea post"), bFound);
            TestTrue(TEXT("the skirt overlaps the neighbour and keeps the surface wave phase"), bSkirtOverlaps);
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetSeaWavesTest, "UnrealCitizen.Planet.SeaWaves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCPlanetSeaWavesTest::RunTest(const FString&)
{
    // 1. Material exposes all wind, fade, and previous-frame motion-vector parameters.
    UMaterialInstanceDynamic* Sea = UCPlanetSea::CreateMaterial(*GetTransientPackage());
    if (!TestNotNull(TEXT("load the sea master"), Sea)) return false;
    TestTrue(TEXT("sea master supports Nanite"), Sea->GetMaterial()->GetUsageByFlag(MATUSAGE_Nanite));
    TestTrue(TEXT("sea master expands WPO bounds"),
             Sea->GetMaterial()->MaxWorldPositionOffsetDisplacement >= UCPlanetSea::MaxWpoDisplacementCm - 1.f);
#if WITH_EDITOR
    TestTrue(TEXT("sea master connects WPO"), Sea->GetMaterial()->GetEditorOnlyData()->WorldPositionOffset.IsConnected());
#endif
    for (const TCHAR* Scalar : {TEXT("WavePhase"), TEXT("PrevWavePhase"), TEXT("WindSpeed"), TEXT("PrevWindSpeed"),
                                TEXT("WaveFadeStartM"), TEXT("WaveFadeEndM")})
    {
        float Val = -1.f;
        TestTrue(*FString::Printf(TEXT("sea master has scalar %ls"), Scalar),
                 Sea->GetScalarParameterValue(FHashedMaterialParameterInfo(Scalar), Val));
    }
    for (const TCHAR* Vec : {TEXT("WindDirection"), TEXT("PrevWindDirection")})
    {
        FLinearColor Val;
        TestTrue(*FString::Printf(TEXT("sea master has vector %ls"), Vec),
                 Sea->GetVectorParameterValue(FHashedMaterialParameterInfo(Vec), Val));
    }

    // 2. Determinism across periods and exact match against the shared formula constants.
    const FUCSkyWind DefaultWind = UCSky::DefaultWind();
    TestTrue(TEXT("default wind has unit direction and positive speed"),
             DefaultWind.Direction.IsNormalized() && DefaultWind.SpeedMps > 0.f);
    const FIntVector Origin(3071, -234, 2402);
    const FVector3f Local(0.37f, 0.61f, 0.42f);
    constexpr uint64 PeriodTicks = 64 * 60;
    constexpr uint64 Late = (uint64(1) << 40) * PeriodTicks;
    const UCPlanetSea::FWaveSample Early =
        UCPlanetSea::EvaluateWave(Origin, Local, 50.f, 25.f, true, 731, DefaultWind.Direction, 18.f);
    const UCPlanetSea::FWaveSample Repeated =
        UCPlanetSea::EvaluateWave(Origin, Local, 50.f, 25.f, true, Late + 731, DefaultWind.Direction, 18.f);
    TestEqual(TEXT("height is equal at the same tick across periods"), Early.HeightM, Repeated.HeightM);
    TestEqual(TEXT("chop is equal at the same tick across periods"), Early.ChopM, Repeated.ChopM);
    TestEqual(TEXT("folding is equal at the same tick across periods"), Early.Folding, Repeated.Folding);
    TestEqual(TEXT("lasting crest foam is equal at the same tick across periods"), Early.CrestFoam, Repeated.CrestFoam);

    // Independent check of height, chop, and folding against the material's closed-form formula (one source of numbers).
    {
        auto CornerRef = [](const FIntVector& C) {
            uint32 H = (uint32(C.X) * 1597334677u) ^ (uint32(C.Y) * 3812015801u) ^ (uint32(C.Z) * 2798796415u);
            H = (H ^ (H >> 16)) * 0x7feb352du;
            H = (H ^ (H >> 15)) * 0x846ca68bu;
            H ^= H >> 16;
            return FVector4f(float(H & 255u), float((H >> 8) & 255u), float((H >> 16) & 255u), float(H >> 24)) / 255.f;
        };
        auto SampleRef = [&](const FIntVector& O, const FVector3f& L) {
            const FIntVector F(FMath::FloorToInt(L.X), FMath::FloorToInt(L.Y), FMath::FloorToInt(L.Z));
            const FIntVector C = O + F;
            FVector3f T(L.X - F.X, L.Y - F.Y, L.Z - F.Z);
            T = T * T * (FVector3f(3.f) - T * 2.f);
            auto Mix = [](const FVector4f& A, const FVector4f& B, float S) { return A + (B - A) * S; };
            return Mix(Mix(Mix(CornerRef(C), CornerRef(C + FIntVector(1, 0, 0)), T.X),
                           Mix(CornerRef(C + FIntVector(0, 1, 0)), CornerRef(C + FIntVector(1, 1, 0)), T.X), T.Y),
                       Mix(Mix(CornerRef(C + FIntVector(0, 0, 1)), CornerRef(C + FIntVector(1, 0, 1)), T.X),
                           Mix(CornerRef(C + FIntVector(0, 1, 1)), CornerRef(C + FIntVector(1, 1, 1)), T.X), T.Y), T.Z);
        };
        const float Phase = UCPlanetSea::PhaseAtTick(731);
        const float U = 18.f;
        const float G = UCPlanetSea::GravityMps2;
        const float Wp = FMath::Max(0.855f * G / U, 22.f * std::pow((G * G) / (U * UCPlanetSea::FetchM), 1.f / 3.f));
        const float AlphaJ = 0.076f * std::pow((U * U) / (G * UCPlanetSea::FetchM), 0.22f);
        const float Gamma = 1.f + 2.3f * FMath::Clamp((U - 3.5f) / 14.5f, 0.f, 1.f);
        const FVector3f UpRef = (FVector3f(float(Origin.X), float(Origin.Y), float(Origin.Z)) + Local).GetSafeNormal();
        const FVector3f TxRef = FVector3f::CrossProduct(FVector3f::UpVector, UpRef).GetSafeNormal();
        const FVector3f TyRef = FVector3f::CrossProduct(UpRef, TxRef);
        const FVector3f W0 = FVector3f(DefaultWind.Direction).GetSafeNormal();
        const FVector3f B1 = FVector3f::CrossProduct(FMath::Abs(W0.Z) < 0.9f ? FVector3f(0, 0, 1) : FVector3f(1, 0, 0), W0).GetSafeNormal();
        const FVector3f B2 = FVector3f::CrossProduct(W0, B1);
        double RefH = 0.0;
        FVector3f RefChop = FVector3f::ZeroVector;
        float Jxx = 1.f, Jyy = 1.f, Jxy = 0.f;
        int32 Idx = 0;
        for (int32 Band = 0; Band < 2; ++Band)
        {
            const FVector3f Travel = W0 * (UCPlanetSea::PeriodSeconds * UCPlanetSea::GroupSpeedMps[Band] / UCPlanetSea::WaveCellM);
            const FVector4f Pkt = SampleRef(Origin * UCPlanetSea::BandCells[Band], (Local - Travel * Phase) * float(UCPlanetSea::BandCells[Band]));
            for (int32 W = 0; W < UCPlanetSea::BandSizes[Band]; ++W, ++Idx)
            {
                const UCPlanetSea::FCarrierSpec& C = UCPlanetSea::Carriers[Idx];
                const float KMag = UCPlanetSea::WaveCellM / C.WavelengthM;
                const FVector3f WVec = (W0 * std::cos(C.SpreadRad) + (B1 * std::cos(C.RollRad) + B2 * std::sin(C.RollRad)) * std::sin(C.SpreadRad)) * KMag;
                const FVector3f KProj = WVec - UpRef * FVector3f::DotProduct(WVec, UpRef);
                const float KLen = KProj.Size();
                const FVector3f KHat = KProj / KLen;
                const float Wt = FMath::Clamp((Pkt[(W + 1) & 3] - 0.16f) / 0.68f, 0.f, 1.f);
                const float Gate = FMath::Lerp(0.08f, 1.60f, Wt * Wt * (3.f - 2.f * Wt));
                const float Omega = std::sqrt(G * UE_TWO_PI / C.WavelengthM);
                const float R = Wp / Omega;
                const float Sigma = Omega <= Wp ? 0.07f : 0.09f;
                const float D = (Omega - Wp) / (Sigma * Wp);
                const float Slope = std::sqrt(2.f * AlphaJ * C.BinDlnW) * std::exp(-0.625f * R * R * R * R) *
                                    std::pow(Gamma, 0.5f * std::exp(-0.5f * D * D)) * 1.08f * Gate * (KLen / KMag);
                const float Amp = Slope / (UE_TWO_PI / C.WavelengthM);
                const double ExactDot = double(WVec.X) * (double(Origin.X) + Local.X) +
                                        double(WVec.Y) * (double(Origin.Y) + Local.Y) +
                                        double(WVec.Z) * (double(Origin.Z) + Local.Z);
                const float Cycles = FMath::RoundToFloat(UCPlanetSea::PeriodSeconds * std::sqrt(1.5607765f * KMag / UCPlanetSea::WaveCellM));
                const float Ang = UE_TWO_PI * float(ExactDot - std::floor(ExactDot) + UCPlanetSea::BandPhaseWarp[Band] * (Pkt[W & 3] - 0.5f) - Phase * Cycles);
                const float Cs = std::cos(Ang), Sn = std::sin(Ang);
                RefH += Amp * Cs;
                RefChop -= KHat * (C.ChopQ * Amp * Sn);
                const float Kx = FVector3f::DotProduct(KHat, TxRef), Ky = FVector3f::DotProduct(KHat, TyRef);
                Jxx -= C.ChopQ * Slope * Cs * Kx * Kx;
                Jyy -= C.ChopQ * Slope * Cs * Ky * Ky;
                Jxy -= C.ChopQ * Slope * Cs * Kx * Ky;
            }
        }
        TestNearlyEqual(TEXT("height matches binary64 material formula"), Early.HeightM, RefH, 1e-4);
        TestTrue(TEXT("chop matches binary64 material formula"), Early.ChopM.Equals(FVector(RefChop), 1e-4));
        TestNearlyEqual(TEXT("folding matches binary64 material formula"), Early.Folding, FMath::Max(0.f, 1.f - (Jxx * Jyy - Jxy * Jxy)), 1e-4f);
    }

    // 3. Zero WPO beyond the 60-110 m fade, zero on non-leaf tiles, and capped fade on smaller bodies.
    const UCPlanetSea::FWaveSample BeyondFade =
        UCPlanetSea::EvaluateWave(Origin, Local, 50.f, 110.f, true, 731, DefaultWind.Direction, 18.f);
    TestEqual(TEXT("WPO fade is zero at 110 m"), BeyondFade.WpoFade, 0.f);
    TestEqual(TEXT("height is zero at 110 m"), BeyondFade.HeightM, 0.0);
    TestTrue(TEXT("chop is zero at 110 m"), BeyondFade.ChopM.IsZero());
    TestTrue(TEXT("displacement is zero beyond the fade"),
             UCPlanetSea::EvaluateWave(Origin, Local, 50.f, 250.f, true, 731, DefaultWind.Direction, 18.f).DisplacementM.IsZero());

    const UCPlanetSea::FWaveSample NonLeaf =
        UCPlanetSea::EvaluateWave(Origin, Local, 50.f, 20.f, false, 731, DefaultWind.Direction, 18.f);
    TestEqual(TEXT("WPO is zero where finest tiles are not drawn"), NonLeaf.HeightM, 0.0);
    TestTrue(TEXT("chop is zero on non-leaf tiles"), NonLeaf.ChopM.IsZero());

    float Start1000 = 0.f, End1000 = 0.f;
    UCPlanetSea::WpoFadeRange(1000000.0, 15, Start1000, End1000);
    TestNearlyEqual(TEXT("1,000 km body uses 60 m fade start"), Start1000, 60.f, 1e-4f);
    TestNearlyEqual(TEXT("1,000 km body uses 110 m fade end"), End1000, 110.f, 1e-4f);

    float Start100 = 0.f, End100 = 0.f;
    UCPlanetSea::WpoFadeRange(100000.0, 12, Start100, End100);
    const double MoonCap = 0.85 * SCPlanetSelection::SplitRatioK * SCPlanetLattice::NominalEdgeM(100000.0, 11);
    TestTrue(TEXT("100 km moon caps WPO fade inside leaf ring"), End100 <= float(MoonCap) + 1e-3f && End100 < 110.f);
    TestTrue(TEXT("100 km moon displacement is zero past its capped fade"),
             UCPlanetSea::EvaluateWave(Origin, Local, 50.f, End100 + 1.f, true, 731, DefaultWind.Direction, 18.f, Start100, End100)
                 .DisplacementM.IsZero());

    // 4. Calm vs storm physics: calm is low with zero crest foam; storm has tall sharp crests and lasting foam.
    double MaxCalmH = 0.0, MaxStormH = 0.0;
    float MaxCalmFoam = 0.f, MaxStormFoam = 0.f, MaxStormFold = 0.f;
    double CrestFoldSum = 0.0, TroughFoldSum = 0.0;
    int32 CrestCount = 0, TroughCount = 0;
    bool bFoundTrailingFoam = false;
    const FVector3f Up = (FVector3f(float(Origin.X), float(Origin.Y), float(Origin.Z)) + Local).GetSafeNormal();
    const FVector3f TanX = FVector3f::CrossProduct(FVector3f::UpVector, Up).GetSafeNormal();
    const FVector3f TanY = FVector3f::CrossProduct(Up, TanX);
    for (int32 Iy = 0; Iy < 16; ++Iy)
    {
        for (int32 Ix = 0; Ix < 16; ++Ix)
        {
            const FVector3f Step = TanX * (float(Ix) * 4.f / 256.f) + TanY * (float(Iy) * 4.f / 256.f);
            const FVector3f SampleLocal = Local + Step;
            const UCPlanetSea::FWaveSample Calm =
                UCPlanetSea::EvaluateWave(Origin, SampleLocal, 50.f, 20.f, true, 500, DefaultWind.Direction, 3.f);
            const UCPlanetSea::FWaveSample Storm =
                UCPlanetSea::EvaluateWave(Origin, SampleLocal, 50.f, 20.f, true, 500, DefaultWind.Direction, 18.f);
            MaxCalmH = FMath::Max(MaxCalmH, FMath::Abs(Calm.HeightM));
            MaxCalmFoam = FMath::Max(MaxCalmFoam, Calm.CrestFoam);
            MaxStormH = FMath::Max(MaxStormH, FMath::Abs(Storm.HeightM));
            MaxStormFold = FMath::Max(MaxStormFold, Storm.Folding);
            MaxStormFoam = FMath::Max(MaxStormFoam, Storm.CrestFoam);
            if (Storm.HeightM > 0.35)
            {
                CrestFoldSum += Storm.Folding;
                ++CrestCount;
            }
            else if (Storm.HeightM < -0.35)
            {
                TroughFoldSum += Storm.Folding;
                ++TroughCount;
            }
            if (Storm.Folding < UCPlanetSea::FoamFoldLow && Storm.CrestFoam > 0.05f)
            {
                bFoundTrailingFoam = true;
            }
        }
    }
    TestTrue(TEXT("calm sea (3 m/s) stays low"), MaxCalmH > 0.01 && MaxCalmH < 0.25);
    TestEqual(TEXT("calm sea has zero crest foam (no grey film)"), MaxCalmFoam, 0.f);
    TestTrue(TEXT("storm sea (18 m/s) builds tall waves"), MaxStormH > 0.65 && MaxStormH > MaxCalmH * 4.0);
    TestTrue(TEXT("storm sea folds and foams on crests"), MaxStormFold > UCPlanetSea::FoamFoldLow && MaxStormFoam > 0.25f);
    TestTrue(TEXT("Gerstner crests fold more than troughs (sharp crests, flat troughs)"),
             CrestCount > 0 && TroughCount > 0 && (CrestFoldSum / CrestCount) > (TroughFoldSum / TroughCount));
    TestTrue(TEXT("crest foam persists after instantaneous folding drops"), bFoundTrailingFoam);

    // 5. Equal on both sides of a 256 m cell border, an interior tile border, and a cube-face border.
    for (const FIntVector Shift : {FIntVector(1, 0, 0), FIntVector(0, -1, 1), FIntVector(-1, 1, 0)})
    {
        const FIntVector ShiftedOrigin = Origin + Shift;
        const FVector3f ShiftedLocal = Local - FVector3f(float(Shift.X), float(Shift.Y), float(Shift.Z));
        const UCPlanetSea::FWaveSample A =
            UCPlanetSea::EvaluateWave(Origin, Local, 50.f, 30.f, true, 900, DefaultWind.Direction, 18.f);
        const UCPlanetSea::FWaveSample B =
            UCPlanetSea::EvaluateWave(ShiftedOrigin, ShiftedLocal, 50.f, 30.f, true, 900, DefaultWind.Direction, 18.f);
        TestNearlyEqual(TEXT("height matches across 256 m cell border"), A.HeightM, B.HeightM, 1e-4);
        TestTrue(TEXT("chop matches across 256 m cell border"), A.ChopM.Equals(B.ChopM, 1e-4));
        TestNearlyEqual(TEXT("folding matches across 256 m cell border"), A.Folding, B.Folding, 1e-4f);
        TestNearlyEqual(TEXT("crest foam matches across 256 m cell border"), A.CrestFoam, B.CrestFoam, 1e-4f);
    }

    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    constexpr double RadiusM = 1000000.0;
    TArray<UcPlanetPost> Posts;
    Posts.SetNumZeroed(UC_PLANET_TILE_POSTS);
    for (UcPlanetPost& P : Posts) P.height_mm = -50000;
    for (const FSCPlanetNode Node : {FSCPlanetNode{0, 15, 16384, 16384}, FSCPlanetNode{0, 15, 32767, 16384}})
    {
        const FSCPlanetNode Neighbour = SCPlanetLattice::StepNode(Node, 1, 0);
        const FVector SharedUp = SCPlanetLattice::PostDirection(Node.Face, Node.Level + 6, (Node.I + 1) * Quads, Node.J * Quads + Quads / 2);
        const FVector SharedPoint = SharedUp * (RadiusM * 100.0 - 2.0);
        TOptional<UCPlanetSea::FWaveSample> FirstSample;
        for (const FSCPlanetNode TileNode : {Node, Neighbour})
        {
            UcPlanetTile Tile = UCSim::Record<UcPlanetTile>();
            Tile.face = TileNode.Face;
            Tile.level = TileNode.Level;
            Tile.i = TileNode.I;
            Tile.j = TileNode.J;
            const FVector Radial = SCPlanetLattice::NodeCenterDirection(TileNode);
            const FTransform Placement(FRotationMatrix::MakeFromZ(Radial).ToQuat(), Radial * RadiusM * 100.0);
            FSCDerivedMesh Mesh;
            UCPlanetSea::Append(Tile, Posts, RadiusM, 0, Placement, Mesh);
            const FStaticMeshConstAttributes Attributes(Mesh.Description);
            const auto Positions = Attributes.GetVertexPositions();
            const auto UVs = Attributes.GetVertexInstanceUVs();
            bool bFound = false;
            for (const FVertexInstanceID Corner : Mesh.Description.VertexInstances().GetElementIDs())
            {
                const FVector Pos = Placement.TransformPosition(FVector(Positions[Mesh.Description.GetVertexInstanceVertex(Corner)]));
                if (!Pos.Equals(SharedPoint, 0.1)) continue;
                const FVector2f UV0 = UVs.Get(Corner, 0);
                const FVector2f UV1 = UVs.Get(Corner, 1);
                const FVector2f UV2 = UVs.Get(Corner, 2);
                const FIntVector TileOrigin(FMath::RoundToInt(UV2.X), FMath::RoundToInt(UV2.Y), FMath::RoundToInt(UV1.Y));
                const FVector3f TileLocal(UV0.X, UV0.Y, UV1.X);
                const UCPlanetSea::FWaveSample Sample =
                    UCPlanetSea::EvaluateWave(TileOrigin, TileLocal, 50.f, 25.f, true, 1234, DefaultWind.Direction, 18.f);
                if (!FirstSample.IsSet()) FirstSample = Sample;
                else
                {
                    TestNearlyEqual(TEXT("height matches across tile/face border"), FirstSample->HeightM, Sample.HeightM, 1e-4);
                    TestTrue(TEXT("chop matches across tile/face border"), FirstSample->ChopM.Equals(Sample.ChopM, 1e-4));
                    TestNearlyEqual(TEXT("folding matches across tile/face border"), FirstSample->Folding, Sample.Folding, 1e-4f);
                }
                bFound = true;
                break;
            }
            TestTrue(TEXT("found shared edge vertex on neighbour tile"), bFound);
        }
    }
    return !HasAnyErrors();
}
#endif
