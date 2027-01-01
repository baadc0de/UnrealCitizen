// sc.RuntimeMesh.Test (WP-U7): builds meshes with Nanite, ray tracing and collision, on request cards and a distance
// field, in a running game, puts them into the level and logs what each cost. WP-W9 pull request B adds what the cost
// of a tile needs (docs/work-packages/WP-W9-planet-in-unreal.md section 4): `collision=0`, a planet tile (`tile=planet`),
// `rings`, a camera path beside which the tiles install, and the logs that say what was measured alone and what beside
// the camera. WP-W9 pull request C adds `plain=1` and BLAS GPU timing. Development games only; nothing runs until it is
// typed. The options, the planet tile and the rings layout (SCRuntimeMeshTest.h) need no world and no Nanite, so tests
// check them where no game runs (SCRuntimeMeshTestTests.cpp); the command itself is the guarded half below.
#include "SCRuntimeMeshTest.h"
#include "Components/DirectionalLightComponent.h"
#include "CoreMinimal.h"
#include "GPUProfiler.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"
#include "StaticMeshAttributes.h"
#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogSCRuntimeMesh, Log, All);

namespace SCRuntimeMeshTest
{
void FSunTurn::Take(UDirectionalLightComponent& Light)
{
    Sun = &Light;
    Original = Light.GetComponentQuat();
}

void FSunTurn::Restore()
{
    if (Sun.IsValid()) Sun->SetWorldRotation(Original);
    Sun.Reset();
}
// Relief in cm over world position: hills with finer bumps on them. Any smooth function stands in for the planet's
// heights (WP-W9 section 4); the real ones come from uc-planet, which is not linked here.
float Relief(float X, float Y)
{
    const auto Noise = [X, Y](float Period) { return FMath::PerlinNoise2D(FVector2D(X + 1234.5f, Y - 987.6f) / Period); };
    return 1500.0f * Noise(9000.0f) + 350.0f * Noise(1700.0f) + 60.0f * Noise(370.0f);
}

int32 PlanetHeightMm(int64 Xmm, int64 Ymm)
{
    return int32(10.0 * Relief(float(double(Xmm) / 10.0), float(double(Ymm) / 10.0)));
}

double RingHeightM(double Xm, double Ym, int32 Level)
{
    struct FWave { double Metres, Height, Cos, Sin, PhaseU, PhaseV; };
    static const TArray<FWave> Waves = [] {
        TArray<FWave> Out;
        for (int32 I = 0; I < 16; ++I)
        {
            const double Metres = 3.0 * double(1 << I);
            // Slopes of 25 degrees near the camera, hundreds of metres of relief over the wide rings.
            const double Height = Metres <= 800.0 ? 0.03 * Metres : 24.0 * FMath::Pow(Metres / 800.0, 0.85);
            Out.Add({Metres, Height, FMath::Cos(2.4 * I), FMath::Sin(2.4 * I), 1.7 * I, 2.9 * I});
        }
        return Out;
    }();
    const auto Hills = [](double X, double Y, double FinestM) {
        double Sum = 0;
        for (const FWave& W : Waves)
            if (W.Metres >= FinestM)
                Sum += W.Height * FMath::Sin(UE_DOUBLE_TWO_PI * (W.Cos * X + W.Sin * Y) / W.Metres + W.PhaseU) *
                       FMath::Sin(UE_DOUBLE_TWO_PI * (W.Cos * Y - W.Sin * X) / (1.13 * W.Metres) + W.PhaseV);
        return Sum;
    };
    // The crest that the camera stands over: searched for, so that no near hill hides the far rings.
    constexpr double CrestX = 32038.0, CrestY = -15360.0, RiseM = 6000.0, RiseAtM = 200000.0;
    static const double Origin = Hills(CrestX, CrestY, 0.0);
    const double StepM = double(PlanetStepMm) / 1000.0 * double(uint64(1) << Level);
    return Hills(CrestX + Xm, CrestY + Ym, 4.0 * StepM) - Origin + RiseM * (Xm * Xm + Ym * Ym) / (RiseAtM * RiseAtM);
}

bool DescribePlanetTile(const FPlanetTile& Tile, FSCDerivedMesh& Out, FString& Error)
{
    // The posts, (64 + 3)² of them: the outermost only shape the normals (SCTerrainTile.h).
    FSCTerrainTile Posts;
    Posts.Quads = PlanetQuads;
    Posts.StepMm = PlanetStepMm;
    Posts.CentreMm = FIntVector(Tile.TileX * PlanetTileMm, Tile.TileY * PlanetTileMm, 0);
    const int32 Stride = Posts.Stride();
    Posts.Heights.SetNumUninitialized(Stride * Stride);
    Posts.Weights.SetNumUninitialized(Stride * Stride);
    Posts.Cover.SetNumUninitialized(Stride * Stride);
    Posts.Climate.SetNumUninitialized(Stride * Stride);
    const int64 BaseX = int64(Tile.TileX) * PlanetTileMm, BaseY = int64(Tile.TileY) * PlanetTileMm;
    const auto Noise = [](int64 X, int64 Y, float PeriodMm) { return FMath::PerlinNoise2D(FVector2D(float(X), float(Y)) / PeriodMm); };
    // A ring's tile is described at 48 m and scaled as a whole, heights too: the builder's error is then the one of a tile
    // of its real size, and Nanite draws it with the detail that it needs.
    const double Scale = Tile.Level == INDEX_NONE ? 1.0 : double(uint64(1) << Tile.Level);
    const auto HeightMm = [&](int64 X, int64 Y) {
        return Tile.Level == INDEX_NONE ? PlanetHeightMm(X, Y)
                                        : FMath::RoundToInt32(1000.0 / Scale * RingHeightM(X * Scale / 1000.0, Y * Scale / 1000.0, Tile.Level));
    };
    // One post more on every side than the tile has, for the slopes.
    const int32 Wide = Stride + 2;
    TArray<int32> Ground;
    Ground.SetNumUninitialized(Wide * Wide);
    for (int32 J = 0; J < Wide; ++J)
        for (int32 I = 0; I < Wide; ++I) Ground[J * Wide + I] = HeightMm(BaseX + (I - 2) * int64(PlanetStepMm), BaseY + (J - 2) * int64(PlanetStepMm));
    for (int32 J = -1; J <= PlanetQuads + 1; ++J)
        for (int32 I = -1; I <= PlanetQuads + 1; ++I)
        {
            const int32 Post = (J + 1) * Stride + (I + 1), Here = (J + 2) * Wide + (I + 2);
            const int64 X = BaseX + I * int64(PlanetStepMm), Y = BaseY + J * int64(PlanetStepMm);
            Posts.Heights[Post] = Ground[Here];
            // The layers' shares (soil, scree, rock, sand) and the cover, moisture and warmth of UV1 and UV2: any
            // smooth functions (WP-W9 section 4), rock rising with the slope, the shares summing to 255.
            const double Slope = double(FMath::Abs(Ground[Here + 1] - Ground[Here - 1]) + FMath::Abs(Ground[Here + Wide] - Ground[Here - Wide])) / double(2 * PlanetStepMm);
            const double Rock = FMath::SmoothStep(0.1, 0.5, Slope);
            const double Soil = (1.0 - Rock) * (0.55 + 0.2 * Noise(X, Y, 26000.f));
            const double Scree = Rock * (0.3 + 0.3 * Noise(X, Y, 11000.f));
            const double Sand = FMath::Max(0.0, 1.0 - Rock - Soil - Scree) * (0.5 + 0.5 * Noise(X, Y, 41000.f));
            const double Sum = FMath::Max(1e-3, Rock + Soil + Scree + Sand);
            Posts.Weights[Post] = FColor(uint8(255.5 * Rock / Sum), uint8(255.5 * Scree / Sum), uint8(255.5 * Soil / Sum), uint8(255.5 * Sand / Sum));
            Posts.Cover[Post] = FVector2f(float((1.0 - Rock) * (0.5 + 0.5 * Noise(X, Y, 19000.f))), float(0.5 + 0.5 * Noise(X, Y, 23000.f)));
            Posts.Climate[Post] = FVector2f(float(0.5 + 0.5 * Noise(X, Y, 31000.f)), float(0.9 - FMath::Abs(double(Y)) / 4.0e8));
        }
    Posts.SkirtMm = 2000; // a leaf's measured depth stands in (WP-W9 section 5.1 names the real one)
    Posts.BodyCentreCm = FVector(0, 0, -double(PlanetRadiusMm) / 10.0 / Scale); // a 1,000 km body: the skirt drops radially (section 5.3)
    Posts.bUV0FromCentre = true; // UV0 in metres from the tile's centre, Nanite's 14-bit step below a pixel (section 5.3)
    if (!SCTerrainTile::Describe(Posts, Out, Error)) return false;
    if (!Tile.bSea) return true;

    // The sea (section 5.6): the tile's own grid at its sea level — the centre post's height is the stand-in's level —
    // as a second section, its depth in the vertex colour. The sea material is WP-W9 M's; this one is measured, not seen.
    const int32 Centre = (PlanetQuads / 2 + 1) * Stride + PlanetQuads / 2 + 1;
    const double SeaMm = Posts.Heights[Centre];
    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes Attributes(Mesh);
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Slot_1");
    Out.MaterialNames.Add(TEXT("Sea"));
    const auto Positions = Attributes.GetVertexPositions();
    const auto Normals = Attributes.GetVertexInstanceNormals();
    const auto Tangents = Attributes.GetVertexInstanceTangents();
    const auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    const auto Colors = Attributes.GetVertexInstanceColors();
    const auto UVs = Attributes.GetVertexInstanceUVs();
    TArray<FVertexInstanceID> Grid;
    Grid.Reserve((PlanetQuads + 1) * (PlanetQuads + 1));
    for (int32 J = 0; J <= PlanetQuads; ++J)
        for (int32 I = 0; I <= PlanetQuads; ++I)
        {
            const double X = I * PlanetStepMm - PlanetTileMm / 2.0, Y = J * PlanetStepMm - PlanetTileMm / 2.0;
            const FVertexID Id = Mesh.CreateVertex();
            Positions[Id] = FVector3f(X / 10.0, Y / 10.0, SeaMm / 10.0);
            const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
            Normals[Corner] = FVector3f::UpVector;
            Tangents[Corner] = FVector3f(1, 0, 0);
            Signs[Corner] = 1.f; // V grows along +Y
            UVs.Set(Corner, 0, FVector2f(X / 1000.0, Y / 1000.0));
            UVs.Set(Corner, 1, FVector2f::ZeroVector);
            UVs.Set(Corner, 2, FVector2f::ZeroVector);
            const double Depth = FMath::Clamp((SeaMm - Posts.Heights[(J + 1) * Stride + (I + 1)]) / 100000.0, 0.0, 1.0); // metres over the sea
            Colors[Corner] = FVector4f(float(Depth), 0.f, 0.f, 1.f);
            Grid.Add(Corner);
        }
    for (int32 J = 0; J < PlanetQuads; ++J)
        for (int32 I = 0; I < PlanetQuads; ++I)
        {
            const FVertexInstanceID A = Grid[J * (PlanetQuads + 1) + I], B = Grid[J * (PlanetQuads + 1) + I + 1],
                                    C = Grid[(J + 1) * (PlanetQuads + 1) + I + 1], D = Grid[(J + 1) * (PlanetQuads + 1) + I];
            Mesh.CreateTriangle(Group, {A, C, B});
            Mesh.CreateTriangle(Group, {A, D, C});
        }
    return true;
}

void DescribeBareTile(int32 TileX, int32 TileY, FSCDerivedMesh& Out)
{
    Out = FSCDerivedMesh();
    Out.MaterialNames.Add(TEXT("Ground"));
    Out.bHasGeometry = true;
    Out.bEnableNanite = false;
    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes Attributes(Mesh);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    const int32 Side = BareTileQuads + 1;
    Mesh.ReserveNewVertices(Side * Side);
    Mesh.ReserveNewVertexInstances(Side * Side);
    Mesh.ReserveNewTriangles(2 * BareTileQuads * BareTileQuads);
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Slot_0");
    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colors = Attributes.GetVertexInstanceColors();
    auto UVs = Attributes.GetVertexInstanceUVs();
    const float BaseX = TileX * BareTileCm, BaseY = TileY * BareTileCm;
    TArray<FVertexInstanceID> Grid;
    Grid.Reserve(Side * Side);
    for (int32 J = 0; J <= BareTileQuads; ++J)
        for (int32 I = 0; I <= BareTileQuads; ++I)
        {
            const float X = I * BareQuadCm, Y = J * BareQuadCm, WX = BaseX + X, WY = BaseY + Y;
            const FVector3f AlongX(2 * BareQuadCm, 0, Relief(WX + BareQuadCm, WY) - Relief(WX - BareQuadCm, WY));
            const FVector3f AlongY(0, 2 * BareQuadCm, Relief(WX, WY + BareQuadCm) - Relief(WX, WY - BareQuadCm));
            const FVector3f Normal = (AlongX ^ AlongY).GetSafeNormal();
            const FVector3f Tangent = (AlongX - Normal * (AlongX | Normal)).GetSafeNormal();
            const FVertexID Id = Mesh.CreateVertex();
            Positions[Id] = FVector3f(X, Y, Relief(WX, WY));
            const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
            Normals[Corner] = Normal;
            Tangents[Corner] = Tangent;
            Signs[Corner] = 1.f;
            Colors[Corner] = FVector4f(1.f, 1.f, 1.f, 1.f);
            UVs.Set(Corner, 0, FVector2f(WX / 400.0f, WY / 400.0f));
            Grid.Add(Corner);
        }
    for (int32 J = 0; J < BareTileQuads; ++J)
        for (int32 I = 0; I < BareTileQuads; ++I)
        {
            const FVertexInstanceID A = Grid[J * Side + I], B = Grid[J * Side + I + 1],
                                    C = Grid[(J + 1) * Side + I], D = Grid[(J + 1) * Side + I + 1];
            Mesh.CreateTriangle(Group, {A, C, B});
            Mesh.CreateTriangle(Group, {B, C, D});
        }
}

TUniquePtr<FSCPlainMeshData> BuildPlainTile(const FPlanetTile& Tile, bool bPlanet, double& OutDescribeMs, FString& Error)
{
    const double Start = FPlatformTime::Seconds();
    FSCDerivedMesh Mesh;
    if (bPlanet)
    {
        if (!DescribePlanetTile(Tile, Mesh, Error)) return nullptr;
    }
    else DescribeBareTile(Tile.TileX, Tile.TileY, Mesh);
    OutDescribeMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    return FSCMeshes::BuildPlain(Mesh, Error);
}

void FBlasAccounting::BeginDuring()
{
    FScopeLock Guard(&Lock);
    if (Phase == EPhase::Before) Phase = EPhase::During;
}

void FBlasAccounting::MarkLastInstall()
{
    FScopeLock Guard(&Lock);
    if (Phase == EPhase::During)
    {
        Phase = EPhase::Draining;
        DrainedFrames = 0;
    }
    else if (Phase == EPhase::Before) Phase = EPhase::Closed;
}

void FBlasAccounting::Close()
{
    FScopeLock Guard(&Lock);
    Phase = EPhase::Closed;
}

bool FBlasAccounting::IsClosed() const
{
    FScopeLock Guard(&Lock);
    return Phase == EPhase::Closed;
}

bool FBlasAccounting::HasSamples() const
{
    FScopeLock Guard(&Lock);
    return BeforeFrames > 0 || DuringFrames > 0;
}

void FBlasAccounting::RecordFrame(double BusyMs)
{
    const double ClampedMs = FMath::Max(0.0, BusyMs);
    FScopeLock Guard(&Lock);
    if (Phase == EPhase::Before)
    {
        BeforeSumMs += ClampedMs;
        ++BeforeFrames;
    }
    else if (Phase == EPhase::During)
    {
        DuringSumMs += ClampedMs;
        ++DuringFrames;
    }
    else if (Phase == EPhase::Draining)
    {
        DuringSumMs += ClampedMs;
        ++DuringFrames;
        if (++DrainedFrames >= DrainFrames) Phase = EPhase::Closed;
    }
}

FBlasAccounting::FResult FBlasAccounting::Summarize(int32 TileCount, int32 MaxBuiltPrimitivesPerFrame) const
{
    FScopeLock Guard(&Lock);
    FResult Out;
    Out.BaselineFrames = BeforeFrames;
    Out.MeasuredFrames = DuringFrames;
    Out.RawSumMs = DuringSumMs;
    Out.bHasBaseline = BeforeFrames > 0;
    Out.bBuildLimitSet = MaxBuiltPrimitivesPerFrame > 0;
    if (Out.bHasBaseline)
    {
        Out.BaselineMsPerFrame = BeforeSumMs / BeforeFrames;
        Out.AboveBaselineMs = FMath::Max(0.0, DuringSumMs - Out.BaselineMsPerFrame * DuringFrames);
    }
    Out.bHasPerTile = DuringFrames > 0 && TileCount > 0 && Out.bHasBaseline && !Out.bBuildLimitSet;
    Out.PerTileMs = Out.bHasPerTile ? Out.AboveBaselineMs / TileCount : 0.0;
    return Out;
}

FString FBlasAccounting::Format(const FResult& Result)
{
    if (Result.MeasuredFrames <= 0) return TEXT("rt_geometry_gpu: unavailable");
    const FString BaselineAndSum = Result.bHasBaseline
        ? FString::Printf(TEXT("baseline_ms_per_frame=%.3f(%d) raw_sum_ms=%.3f above_baseline_ms=%.3f"),
              Result.BaselineMsPerFrame, Result.BaselineFrames, Result.RawSumMs, Result.AboveBaselineMs)
        : FString::Printf(TEXT("baseline=none raw_sum_ms=%.3f"), Result.RawSumMs);
    const FString PerTile = Result.bBuildLimitSet ? TEXT("n/a (build limit set)")
        : Result.bHasPerTile                      ? FString::Printf(TEXT("%.3f"), Result.PerTileMs)
                                                  : TEXT("n/a");
    return FString::Printf(TEXT("rt_geometry_gpu: frames=%d %ls per_tile_ms=%ls"), Result.MeasuredFrames, *BaselineAndSum, *PerTile);
}

// Watches the renderer's RayTracingGeometry GPU stat (BLAS builds in DeferredShadingRenderer) across a test's
// baseline, install and post-install drain windows. Lives outside SC_WITH_MESH_BUILDER so editor targets compile-check
// the RHI API.
class FBlasObserver
{
public:
    void Begin()
    {
#if HAS_GPU_STATS
        if (bActive) return;
        State = MakeShared<FBlasAccounting>();
        Token = ++GNextToken;
        bActive = true;
        UE::RHI::GPUProfiler::FGPUStat::SetGlobalObserver(FName(TEXT("RayTracingGeometry")),
            [S = State](double BusyMs) { S->RecordFrame(BusyMs); });
#endif
    }
    void MarkDuring()
    {
        if (State) State->BeginDuring();
    }
    void MarkLastInstall()
    {
        if (State) State->MarkLastInstall();
    }
    void End()
    {
        if (State) State->Close();
#if HAS_GPU_STATS
        if (!bActive) return;
        bActive = false;
        if (GNextToken.load() == Token) UE::RHI::GPUProfiler::FGPUStat::SetGlobalObserver(NAME_None, nullptr);
#endif
    }
    ~FBlasObserver() { End(); }

    bool IsClosed() const { return !State || State->IsClosed(); }
    bool HasSamples() const { return State && State->HasSamples(); }
    FBlasAccounting::FResult Summarize(int32 TileCount, int32 MaxBuiltPrimitivesPerFrame = -1) const
    {
        return State ? State->Summarize(TileCount, MaxBuiltPrimitivesPerFrame) : FBlasAccounting::FResult{};
    }

private:
#if HAS_GPU_STATS
    static inline std::atomic<uint64> GNextToken = 0;
    uint64 Token = 0;
    bool bActive = false;
#endif
    TSharedPtr<FBlasAccounting> State;
};

void RingsTiles(TArray<FPlacedTile>& Out)
{
    Out.Reset();
    for (int32 Level = 0; Level < RingLevels; ++Level)
    {
        const double Scale = double(uint64(1) << Level), EdgeCm = PlanetTileMm / 10.0 * Scale;
        for (int32 J = -2; J < 4; ++J)
            for (int32 I = -6; I < 4; ++I)
            {
                if (Level > 0 && I >= -3 && I < 2 && J >= -1 && J < 2) continue; // the finer levels' ground
                if (Level == RingLevels - 1 && (I < -4 || (I == -4 && J < 1))) continue; // far behind the camera
                FPlacedTile& Tile = Out.AddDefaulted_GetRef();
                Tile.Level = Level;
                Tile.TileX = I;
                Tile.TileY = J;
                Tile.Place = FTransform(FQuat::Identity, FVector((I + 0.5) * EdgeCm, (J + 0.5) * EdgeCm, AboveTheLevel), FVector(Scale));
            }
    }
}

FString Usage()
{
    return TEXT("sc.RuntimeMesh.Test tile|tiles|ring|rings|sun|clear [count=] [sections=] [budget_ms=] [workers=] [before=] "
                "[lux=] [fallback=0..1] [field=0..126] [cards=0|1] [material=] [collision=0|1] [tile=bare|planet] [plain=0|1] "
                "[camera=<m/s>] [out=<folder>]");
}

bool Parse(const TArray<FString>& Args, FOptions& Out, FString& Refusal)
{
    Out = FOptions();
    Refusal.Reset();
    const FString Kind = Args.IsEmpty() ? FString() : Args[0];
    if (Kind == TEXT("tile")) Out.Kind = EKind::Tile;
    else if (Kind == TEXT("tiles")) { Out.Kind = EKind::Tiles; Out.Count = 500; }
    else if (Kind == TEXT("ring")) Out.Kind = EKind::Ring;
    else if (Kind == TEXT("rings")) Out.Kind = EKind::Rings;
    else if (Kind == TEXT("sun")) Out.Kind = EKind::Sun;
    else if (Kind == TEXT("clear")) Out.Kind = EKind::Clear;
    else Refusal = Usage();
    if (!Refusal.IsEmpty()) return false;
    Out.Sections = Out.Kind == EKind::Ring ? 6 : 1;

    bool bSawFallback = false, bSawCollision = false;
    for (int32 I = 1; I < Args.Num(); ++I)
    {
        const FString& Token = Args[I];
        const int32 Equal = Token.Find(TEXT("="));
        if (Equal == INDEX_NONE) { Refusal = Usage(); return false; }
        const FString Name = Token.Left(Equal), Value = Token.Mid(Equal + 1);
        const auto NotANumber = [&Refusal, &Token] { Refusal = FString::Printf(TEXT("%ls needs a number"), *Token); };
        if (Name == TEXT("count"))
        {
            if (!LexTryParseString(Out.Count, *Value)) { NotANumber(); return false; }
            if (Out.Kind == EKind::Rings) { Refusal = TEXT("rings has its own 495 tiles: no count="); return false; }
        }
        else if (Name == TEXT("sections")) { if (!LexTryParseString(Out.Sections, *Value)) { NotANumber(); return false; } }
        else if (Name == TEXT("budget_ms")) { if (!LexTryParseString(Out.BudgetMs, *Value)) { NotANumber(); return false; } }
        else if (Name == TEXT("workers")) { if (!LexTryParseString(Out.Workers, *Value)) { NotANumber(); return false; } }
        else if (Name == TEXT("before")) { if (!LexTryParseString(Out.FramesBefore, *Value)) { NotANumber(); return false; } }
        else if (Name == TEXT("lux")) { if (!LexTryParseString(Out.Lux, *Value)) { NotANumber(); return false; } }
        else if (Name == TEXT("fallback"))
        {
            if (!LexTryParseString(Out.FallbackPercent, *Value)) { NotANumber(); return false; }
            bSawFallback = true;
        }
        else if (Name == TEXT("field")) { if (!LexTryParseString(Out.DistanceFieldVoxels, *Value)) { NotANumber(); return false; } }
        else if (Name == TEXT("cards") || Name == TEXT("collision") || Name == TEXT("plain"))
        {
            if (Name == TEXT("plain") && (Out.Kind == EKind::Ring || Out.Kind == EKind::Sun || Out.Kind == EKind::Clear))
            {
                Refusal = TEXT("plain= is for tile, tiles and rings");
                return false;
            }
            bool& To = Name == TEXT("cards") ? Out.bCards : (Name == TEXT("collision") ? Out.bCollision : Out.bPlain);
            if (Value == TEXT("0")) To = false;
            else if (Value == TEXT("1")) To = true;
            else { Refusal = FString::Printf(TEXT("%ls is 0 or 1"), *Token); return false; }
            if (Name == TEXT("collision")) bSawCollision = true;
        }
        else if (Name == TEXT("material")) Out.MaterialPath = Value;
        else if (Name == TEXT("tile"))
        {
            if (Out.Kind == EKind::Ring || Out.Kind == EKind::Sun || Out.Kind == EKind::Clear)
            {
                Refusal = TEXT("tile= is for tile, tiles and rings");
                return false;
            }
            if (Value != TEXT("bare") && Value != TEXT("planet")) { Refusal = TEXT("tile= is bare or planet"); return false; }
            Out.bPlanet = Value == TEXT("planet");
            if (Out.Kind == EKind::Rings && !Out.bPlanet)
            {
                Refusal = TEXT("rings builds the planet tile: tile=bare is for tile and tiles");
                return false;
            }
        }
        else if (Name == TEXT("camera"))
        {
            if (Out.Kind == EKind::Sun || Out.Kind == EKind::Clear)
            {
                Refusal = TEXT("camera= is for tile, tiles, ring and rings");
                return false;
            }
            if (!LexTryParseString(Out.CameraMps, *Value) || Out.CameraMps <= 0.0)
            {
                Refusal = TEXT("camera= needs a speed in metres a second");
                return false;
            }
        }
        else if (Name == TEXT("out"))
        {
            if (Out.Kind != EKind::Rings)
            {
                Refusal = TEXT("out= is for rings: the folder for its pictures and its frames");
                return false;
            }
            Out.OutPath = Value;
        }
        else
        {
            Refusal = FString::Printf(TEXT("unknown option %ls: %ls"), *Token, *Usage());
            return false;
        }
    }
    if (Out.bPlain)
    {
        if (Out.bCards) { Refusal = TEXT("plain=1 has no Lumen cards: drop cards=1"); return false; }
        if (Out.DistanceFieldVoxels != 0) { Refusal = TEXT("plain=1 has no distance field: drop field="); return false; }
        if (bSawFallback) { Refusal = TEXT("plain=1 has no Nanite fallback: drop fallback="); return false; }
        if (bSawCollision && Out.bCollision) { Refusal = TEXT("plain=1 builds without collision: drop collision=1"); return false; }
        Out.bCollision = false;
    }
    // WP-U7's clamps keep their numbers; a planet tile takes one optional second section.
    if (Out.Kind == EKind::Ring)
    {
        Out.Sections = FMath::Clamp(Out.Sections, 1, 64);
        Out.Count = FMath::Clamp(Out.Count, 1, 1000);
    }
    else
    {
        Out.Count = FMath::Clamp(Out.Count, 1, 4096);
        if (Out.bPlanet || Out.Kind == EKind::Rings) Out.Sections = FMath::Clamp(Out.Sections, 1, 2);
    }
    Out.Workers = FMath::Max(1, Out.Workers);
    return true;
}

bool FScopedClipmapLastLevel::Hold(int32 Level, FString& Error)
{
    IConsoleVariable* const Var = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Clipmap.LastLevel"));
    if (!Var)
    {
        Error = TEXT("the build has no console variable r.Shadow.Virtual.Clipmap.LastLevel");
        return false;
    }
    Old = Var->GetInt();
    bHeld = true;
    Var->SetWithCurrentPriority(Level);
    UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_CLIPMAP set=%d was=%d", Level, Old);
    return true;
}

void FScopedClipmapLastLevel::Release()
{
    if (!bHeld) return;
    bHeld = false;
    if (IConsoleVariable* const Var = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Clipmap.LastLevel")))
    {
        Var->SetWithCurrentPriority(Old);
        UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_CLIPMAP restored=%d", Old);
    }
}

namespace
{
void AddVertex(FMeshBuildVertexData& Out, const FVector3f& Position, const FVector3f& Along, const FVector3f& Normal, const FVector2f& UV)
{
    const FVector3f Tangent = (Along - Normal * (Along | Normal)).GetSafeNormal();
    Out.Position.Add(Position);
    Out.TangentX.Add(Tangent);
    Out.TangentY.Add((Normal ^ Tangent).GetSafeNormal());
    Out.TangentZ.Add(Normal);
    Out.UVs[0].Add(UV);
}

// The two triangles of a quad whose corner indices are A, B (next along the first axis), C (next along the second), D.
void AddQuad(TArray<uint32>& Out, uint32 A, uint32 B, uint32 C, uint32 D) { Out.Append({A, C, B, B, C, D}); }

FBareMesh TerrainTile(int32 TileX, int32 TileY)
{
    FBareMesh Out;
    Out.Name = FString::Printf(TEXT("Tile_%d_%d"), TileX, TileY);
    Out.Vertices.Empty(FMath::Square(BareTileQuads + 1), 1);
    const float BaseX = TileX * BareTileCm, BaseY = TileY * BareTileCm;
    for (int32 J = 0; J <= BareTileQuads; ++J)
        for (int32 I = 0; I <= BareTileQuads; ++I)
        {
            const float X = I * BareQuadCm, Y = J * BareQuadCm, WX = BaseX + X, WY = BaseY + Y;
            // From the height function, not from the triangles: neighbouring tiles agree along their edge.
            const FVector3f AlongX(2 * BareQuadCm, 0, Relief(WX + BareQuadCm, WY) - Relief(WX - BareQuadCm, WY));
            const FVector3f AlongY(0, 2 * BareQuadCm, Relief(WX, WY + BareQuadCm) - Relief(WX, WY - BareQuadCm));
            AddVertex(Out.Vertices, {X, Y, Relief(WX, WY)}, AlongX, (AlongX ^ AlongY).GetSafeNormal(), {WX / 400.0f, WY / 400.0f});
        }
    constexpr uint32 Row = BareTileQuads + 1;
    for (uint32 J = 0; J < BareTileQuads; ++J)
        for (uint32 I = 0; I < BareTileQuads; ++I) AddQuad(Out.Indices, J * Row + I, J * Row + I + 1, (J + 1) * Row + I, (J + 1) * Row + I + 1);
    Out.Sections.Add({0, 0, uint32(Out.Indices.Num() / 3), false});
    return Out;
}

// A ribbed ring of 320 x 160 quads (102,400 triangles) in `SectionCount` sections.
FBareMesh Ring(int32 SectionCount)
{
    SectionCount = FMath::Clamp(SectionCount, 1, 64);
    constexpr int32 Around = 320, Tube = 160;
    FBareMesh Out;
    Out.Name = TEXT("Ring");
    Out.Vertices.Empty((Around + 1) * (Tube + 1), 1);
    const auto Point = [](float U, float V) {
        const float Radius = 130.0f + 14.0f * FMath::Sin(24 * U) * FMath::Cos(3 * V) + 5.0f * FMath::Sin(40 * V);
        const float Reach = 400.0f + Radius * FMath::Cos(V);
        return FVector3f(Reach * FMath::Cos(U), Reach * FMath::Sin(U), Radius * FMath::Sin(V));
    };
    for (int32 I = 0; I <= Around; ++I)
        for (int32 J = 0; J <= Tube; ++J)
        {
            const float U = UE_TWO_PI * I / Around, V = UE_TWO_PI * J / Tube, Step = 0.002f;
            const FVector3f AlongU = Point(U + Step, V) - Point(U - Step, V), AlongV = Point(U, V + Step) - Point(U, V - Step);
            AddVertex(Out.Vertices, Point(U, V), AlongU, (AlongU ^ AlongV).GetSafeNormal(), {24.0f * I / Around, 8.0f * J / Tube});
        }
    constexpr uint32 Row = Tube + 1;
    for (int32 Section = 0; Section < SectionCount; ++Section)
    {
        const uint32 First = Out.Indices.Num();
        for (uint32 I = Around * Section / SectionCount; I < uint32(Around * (Section + 1) / SectionCount); ++I)
            for (uint32 J = 0; J < Tube; ++J) AddQuad(Out.Indices, I * Row + J, (I + 1) * Row + J, I * Row + J + 1, (I + 1) * Row + J + 1);
        Out.Sections.Add({Section, First, (Out.Indices.Num() - First) / 3, false});
    }
    return Out;
}
} // namespace

void MakeJobs(const FOptions& Options, TArray<FJob>& Out)
{
    Out.Reset();
    const bool bPlanet = Options.bPlanet || Options.Kind == EKind::Rings;
    const bool bSea = bPlanet && Options.Sections > 1;
    if (Options.Kind == EKind::Ring)
    {
        const int32 Sections = FMath::Clamp(Options.Sections, 1, 64);
        for (int32 I = 0; I < FMath::Clamp(Options.Count, 1, 1000); ++I)
        {
            FJob Job;
            Job.Source = FJob::ESource::Ring;
            Job.Name = TEXT("Ring");
            Job.Place = FTransform(FVector(0, I * 1200.0, AboveTheLevel + 2500.0));
            Job.Materials = Sections;
            Out.Add(MoveTemp(Job));
        }
    }
    else if (Options.Kind == EKind::Rings)
    {
        TArray<FPlacedTile> Placed;
        RingsTiles(Placed);
        for (const FPlacedTile& PlacedTile : Placed)
        {
            FJob Job;
            Job.Source = FJob::ESource::PlanetTile;
            Job.Name = FString::Printf(TEXT("PlanetRing_%d_%d"), PlacedTile.Level, Out.Num());
            Job.Place = PlacedTile.Place;
            Job.Materials = bSea ? 2 : 1;
            Job.TileX = PlacedTile.TileX;
            Job.TileY = PlacedTile.TileY;
            Job.Level = PlacedTile.Level;
            Job.bSea = bSea;
            const FVector Centre = PlacedTile.Place.GetTranslation(); // cm
            Job.CentreXmm = int64(Centre.X * 10.0);
            Job.CentreYmm = int64(Centre.Y * 10.0);
            Job.RadialMm = PlanetRadiusMm + int64(1000.0 * RingHeightM(Centre.X / 100.0, Centre.Y / 100.0, PlacedTile.Level));
            Out.Add(MoveTemp(Job));
        }
    }
    else if (Options.Kind == EKind::Tile || Options.Kind == EKind::Tiles)
    {
        // A square patch around the origin.
        const float PlanetTileCm = float(PlanetTileMm) / 10.0f;
        const int32 Count = FMath::Clamp(Options.Count, 1, 4096);
        const int32 Side = FMath::CeilToInt(FMath::Sqrt(float(Count)));
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 X = I % Side - Side / 2, Y = I / Side - Side / 2;
            FJob Job;
            if (bPlanet)
            {
                Job.Source = FJob::ESource::PlanetTile;
                Job.Name = FString::Printf(TEXT("Planet_%d_%d"), X, Y);
                Job.Place = FTransform(FVector((X + 0.5) * PlanetTileCm, (Y + 0.5) * PlanetTileCm, AboveTheLevel));
                Job.Materials = bSea ? 2 : 1;
                Job.TileX = X;
                Job.TileY = Y;
                Job.bSea = bSea;
                Job.CentreXmm = int64(X) * PlanetTileMm;
                Job.CentreYmm = int64(Y) * PlanetTileMm;
                Job.RadialMm = PlanetRadiusMm + PlanetHeightMm(Job.CentreXmm, Job.CentreYmm);
            }
            else
            {
                Job.Source = FJob::ESource::BareTile;
                Job.Name = FString::Printf(TEXT("Tile_%d_%d"), X, Y);
                Job.Place = FTransform(FVector(X * BareTileCm, Y * BareTileCm, AboveTheLevel));
                Job.TileX = X;
                Job.TileY = Y;
            }
            Out.Add(MoveTemp(Job));
        }
    }
}

FBareMesh BuildBareMesh(const FJob& Job)
{
    if (Job.Source == FJob::ESource::Ring) return Ring(Job.Materials);
    if (Job.Source == FJob::ESource::BareTile) return TerrainTile(Job.TileX, Job.TileY);
    checkNoEntry();
    return {};
}
} // namespace SCRuntimeMeshTest

#if SC_WITH_MESH_BUILDER
#include "Algo/Count.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/MpscQueue.h"
#include "Containers/Ticker.h"
#include "DynamicRHI.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PrimitiveSceneProxy.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderTimer.h"
#include "RenderingThread.h"
#include "SCRuntimeMesh.h"
#include "UnrealClient.h"

// Per frame in rings.csv: the view that it belongs to (from 1; 0 while one settles), whether the run is plain (1 or 0),
// and whether the sun jumped in it.
CSV_DEFINE_CATEGORY(SCRuntimeMesh, true);

namespace
{
const FName TestTag(TEXT("SCRuntimeMeshTest"));
// The camera path (WP-W9 section 4): 215 m over the level — some 200 m over the ground — pitched 20 degrees down,
// from the west edge of the tiles (the rings' centre), along +X at the speed the caller named. The same every time.
constexpr double CameraEyeCm = 21500.0, CameraPitch = -20.0;
// What the ground of `rings` costs to draw (WP-W9 section 4), once its last tile stands: views along +X from 2 m and from
// 200 m over the origin, standing and moving through it, the sun 25 degrees up, at rest and jumping by 0.1 degree once a
// second as the sky lets it jump, each without the tiles and with them. A view settles before it is measured.
constexpr double ViewSettles = 3.0, ViewSeconds = 10.0, SunElevation = 25.0, SunYaw = 135.0, SunJump = 0.1;
// Has the usage flag "Nanite" (a cooked material without it is not drawn as Nanite) and a colour.
const TCHAR* const TintedMaterial = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

// A movable sun already in the level, and one made to order for a level without (as `sun` makes it).
UDirectionalLightComponent* FindSun(UWorld& World);
UDirectionalLightComponent* AddSun(UWorld& World, float Lux);

// Frame times, and which of the engine's threads worked how long in the slowest frames.
struct FFrameTimes
{
    TArray<double> Frame, Game, Render, Rhi, Gpu;

    void Sample()
    {
        Frame.Add(FApp::GetDeltaTime() * 1000.0);
        Game.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
        Render.Add(FPlatformTime::ToMilliseconds(GRenderThreadTime));
        Rhi.Add(FPlatformTime::ToMilliseconds(GRHIThreadTime));
        Gpu.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
    }
    static FString Describe(const TCHAR* Name, TArray<double>& Ms)
    {
        Ms.Sort();
        return FString::Printf(TEXT(" %s_ms=%.2f/%.2f/%.2f"), Name, Ms[Ms.Num() / 2], Ms[Ms.Num() * 99 / 100], Ms.Last());
    }
    FString Describe()
    {
        const int32 Count = Frame.Num();
        if (Count == 0) return TEXT("frames=0");
        const int32 Hitches = Algo::CountIf(Frame, [](double Ms) { return Ms > 33.3; });
        return FString::Printf(TEXT("frames=%d over_33ms=%d median/p99/worst"), Count, Hitches) + Describe(TEXT("frame"), Frame) +
               Describe(TEXT("game"), Game) + Describe(TEXT("render"), Render) + Describe(TEXT("rhi"), Rhi) + Describe(TEXT("gpu"), Gpu);
    }
};

class FTest : public TSharedFromThis<FTest>
{
public:
    FTest(UWorld& InWorld, const SCRuntimeMeshTest::FOptions& InOptions, UMaterialInterface* InMaterial)
        : World(&InWorld), Title(InOptions.KindWord()), Material(InMaterial), BudgetMs(InOptions.BudgetMs), Workers(InOptions.Workers),
          FramesBefore(InOptions.FramesBefore), Sections(InOptions.Sections), CameraMps(InOptions.CameraMps),
          bRings(InOptions.Kind == SCRuntimeMeshTest::EKind::Rings), bPlanet(InOptions.UsesPlanetTiles()), bPlain(InOptions.bPlain),
          OutPath(InOptions.OutPath)
    {
        if (bPlanet)
            UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_OPTIONS test=%ls ignored=%ls", *Title, InOptions.IgnoredMeshOptions());
        Work->bPlain = InOptions.bPlain;
        Work->Options.bCards = InOptions.bCards;
        Work->Options.bCollision = InOptions.bCollision;
        Work->Options.FallbackPercent = InOptions.FallbackPercent;
        Work->Options.DistanceFieldVoxels = InOptions.DistanceFieldVoxels;
    }
    // Dropped by the ticker: at the end, after `clear`, when the world has gone and when the game exits.
    ~FTest() { Stop(); }

    // Cancels the run from `clear`: marks it inactive at once so a clean run can follow right away.
    void Cancel()
    {
        bCleared = true;
        bActive = false;
        Stop();
    }

    // The workers end at their next step, the clipmap goes back, any CSV capture ends and the camera stops drawing.
    void Stop()
    {
        Work->Cancel.Cancel();
        Blas.End();
        Clipmap.Release();
        EndCsvCapture();
        if (World.IsValid() && !World->bIsTearingDown) LevelSun.Restore();
        if (Camera.IsValid() && World.IsValid() && !World->bIsTearingDown)
        {
            if (Player.IsValid() && Player->GetViewTarget() == Camera.Get())
            {
                AActor* const Back = OldView.IsValid() ? OldView.Get() : Player->GetPawn().Get();
                if (Back) Player->SetViewTarget(Back);
            }
            Camera->Destroy();
        }
    }
    bool IsActiveIn(const UWorld* Other) const { return World == Other && bActive; }

    void Start(TArray<SCRuntimeMeshTest::FJob>&& InJobs)
    {
        bActive = true;
        Work->Jobs = MoveTemp(InJobs);
        // Beside which the tiles install (WP-W9 section 4): the camera starts one tile west of the first, the rings' centre.
        double West = 0;
        for (const SCRuntimeMeshTest::FJob& Job : Work->Jobs)
            West = FMath::Min(West, Job.Place.GetTranslation().X - SCRuntimeMeshTest::BareTileCm);
        CameraStartX = bRings ? 0.0 : West;
        Blas.Begin();
        FTSTicker::GetCoreTicker().AddTicker(TEXT("SCRuntimeMeshTest"), 0.0f, [Self = AsShared()](float) { return Self->Tick(); });
    }

private:
    struct FBuilt
    {
        int32 Job = 0;
        FString Name, Error;
        TUniquePtr<FSCRuntimeMeshData> Data;
        TUniquePtr<FSCPlainMeshData> Plain;
        double DescribeMs = 0;
    };
    // What the workers share with the test, which may go before the last of them: nothing here belongs to the game thread.
    struct FWork
    {
        TArray<SCRuntimeMeshTest::FJob> Jobs;
        FSCRuntimeMeshOptions Options;
        bool bPlain = false;
        FSCRuntimeMeshCancel Cancel;
        TMpscQueue<TUniquePtr<FBuilt>> Queue;
        double StartSeconds = 0;
        std::atomic<double> WorkersDone = 0;
        std::atomic<int32> NextJob = 0;
    };
    struct FRenderTimes
    {
        std::atomic<int64> Microseconds = 0;
    };

    // One of the views of `rings` (TickViews).
    struct FView
    {
        int32 HeightM = 0;
        bool bMoves = false, bTiles = false, bJumps = false;
    };

    void EndCsvCapture()
    {
        if (!bCsvCapture) return;
        bCsvCapture = false;
#if CSV_PROFILER
        if (FCsvProfiler* Profiler = FCsvProfiler::Get())
            if (Profiler->IsCapturing() || Profiler->IsStartCapturePending()) Profiler->EndCapture();
#endif
    }

    // One job's build, on a worker: the bare source through the runtime builder; the planet tile through SCTerrainTile's
    // description and FSCMeshes::BuildRuntimeNanite, which is the path the planet's tiles take (WP-W9 section 5.3).
    static TUniquePtr<FSCRuntimeMeshData> Build(const SCRuntimeMeshTest::FJob& Job, const FSCRuntimeMeshOptions& Options,
        const FSCRuntimeMeshCancel& Cancel, FString& Error)
    {
        if (!Job.IsPlanet())
        {
            SCRuntimeMeshTest::FBareMesh Bare = SCRuntimeMeshTest::BuildBareMesh(Job);
            FSCRuntimeMeshSource Source;
            Source.Name = MoveTemp(Bare.Name);
            Source.Vertices = MoveTemp(Bare.Vertices);
            Source.Indices = MoveTemp(Bare.Indices);
            Source.Sections.Reserve(Bare.Sections.Num());
            for (const SCRuntimeMeshTest::FBareSection& Section : Bare.Sections)
                Source.Sections.Add({Section.Material, Section.FirstIndex, Section.Triangles, Section.bTwoSided});
            return SCRuntimeMesh::Build(MoveTemp(Source), Options, Error, &Cancel);
        }
        SCRuntimeMeshTest::FPlanetTile Tile;
        Tile.TileX = Job.TileX;
        Tile.TileY = Job.TileY;
        Tile.Level = Job.Level;
        Tile.bSea = Job.bSea;
        FSCDerivedMesh Mesh;
        FString DescribeError;
        if (!SCRuntimeMeshTest::DescribePlanetTile(Tile, Mesh, DescribeError))
        {
            Error = DescribeError;
            return nullptr;
        }
        return FSCMeshes::BuildRuntimeNanite(Mesh, Job.Name, Error, &Cancel);
    }

    bool Tick()
    {
        if (!World.IsValid() || World->bIsTearingDown || bCleared || (Work->Cancel.IsCancelled() && !bRefused))
        {
            bActive = false;
            Stop();
            return false;
        }
        // The frame rate before the work, to hold the work's frames against.
        if (!bLaunched)
        {
            Before.Sample();
            if (Before.Frame.Num() < FramesBefore) return true;
            Launch();
            return true;
        }
        if (Views.IsEmpty()) During.Sample(); // the builds; the views have lines of their own
        if (Camera.IsValid() && Views.IsEmpty()) PoseCamera(FPlatformTime::Seconds() - Work->StartSeconds);
        const double FrameStart = FPlatformTime::Seconds();
        TUniquePtr<FBuilt> Built;
        while ((FPlatformTime::Seconds() - FrameStart) * 1000.0 < BudgetMs && !bRefused && Work->Queue.Dequeue(Built)) Place(*Built);
        WorstTickMs = FMath::Max(WorstTickMs, (FPlatformTime::Seconds() - FrameStart) * 1000.0);
        if (Finished < Work->Jobs.Num() && !bRefused) return true;
        if (DoneSeconds == 0)
        {
            DoneSeconds = FPlatformTime::Seconds() - Work->StartSeconds;
            Blas.MarkLastInstall();
        }
        if (bRings && !bRefused && TickViews()) return true;
        if (++FramesAfter < 60) return true; // the scene proxies exist and the last frames' cost is in
        Report();
        bActive = false;
        Stop();
        return false;
    }

    void Launch()
    {
        bLaunched = true;
        Work->StartSeconds = FPlatformTime::Seconds();
        if (bRings)
        {
            FString Error;
            if (!Clipmap.Hold(SCRuntimeMeshTest::FScopedClipmapLastLevel::RingsLevel, Error))
            {
                UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED %ls", *Error);
                bRefused = true;
                Stop();
                return;
            }
        }
        if (CameraMps > 0)
        {
            LookThroughCamera();
            if (!Camera.IsValid())
            {
                UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED no camera actor for the path");
                bRefused = true;
                Stop();
                return;
            }
            PoseCamera(0.0);
        }
        UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_START test=%ls tiles=%d workers=%d tile=%ls plain=%d sections=%d collision=%d camera_mps=%.0f",
            *Title, Work->Jobs.Num(), Workers, bPlanet ? TEXT("planet") : TEXT("bare"), bPlain, Sections, !bPlanet && Work->Options.bCollision, CameraMps);
        Blas.MarkDuring();
        for (int32 Worker = 0; Worker < FMath::Min(Workers, Work->Jobs.Num()); ++Worker)
            SCRuntimeMesh::Launch([Work = Work] {
                const int32 I = Work->NextJob++;
                if (I >= Work->Jobs.Num() || Work->Cancel.IsCancelled()) return false;
                auto Built = MakeUnique<FBuilt>();
                Built->Job = I;
                Built->Name = Work->Jobs[I].Name;
                if (Work->bPlain)
                {
                    SCRuntimeMeshTest::FPlanetTile Tile;
                    Tile.TileX = Work->Jobs[I].TileX;
                    Tile.TileY = Work->Jobs[I].TileY;
                    Tile.Level = Work->Jobs[I].Level;
                    Tile.bSea = Work->Jobs[I].bSea;
                    Built->Plain = SCRuntimeMeshTest::BuildPlainTile(Tile, Work->Jobs[I].IsPlanet(), Built->DescribeMs, Built->Error);
                }
                else Built->Data = Build(Work->Jobs[I], Work->Options, Work->Cancel, Built->Error);
                Work->WorkersDone = FPlatformTime::Seconds() - Work->StartSeconds;
                Work->Queue.Enqueue(MoveTemp(Built));
                return true;
            });
    }

    void PoseCamera(double Elapsed)
    {
        // The path (WP-W9 section 4): a fixed speed along +X from a fixed place, the same every time.
        const FVector At(CameraStartX + CameraMps * 100.0 * Elapsed, 0.0, SCRuntimeMeshTest::AboveTheLevel + CameraEyeCm);
        Camera->SetActorLocationAndRotation(At, FRotator(CameraPitch, 0.0, 0.0).Quaternion());
    }

    // `rings`, once every tile is in the scene: the views, one after the other. False when the last one is done.
    bool TickViews()
    {
        const double Now = FPlatformTime::Seconds();
        if (Views.IsEmpty())
        {
            ++RingsDrainFrames;
            // A tile has its scene proxy when its material's pipelines are compiled. One that never gets it shows in the
            // line RUNTIME_MESH_DRAWN. Also wait for late GPU profiler frames from the final installs before closing the
            // observer and starting the views (capped at 60 ticks if GPU stats are absent).
            const int32 Proxies = Algo::CountIf(Components, [](const auto& Component) { return Component.IsValid() && Component->GetSceneProxy(); });
            const bool bProxiesReady = Proxies >= Components.Num() || Now - Work->StartSeconds >= DoneSeconds + 30.0;
            const bool bBlasReady = Blas.IsClosed() || RingsDrainFrames >= 60 ||
                                    (!Blas.HasSamples() && RingsDrainFrames >= SCRuntimeMeshTest::FBlasAccounting::DrainFrames);
            if (!bProxiesReady || !bBlasReady) return true;
            return BeginViews();
        }
        if (!Views.IsValidIndex(ViewIndex) || !Camera.IsValid() || !Sun.IsValid())
        {
            EndCsvCapture();
            return false;
        }
        const FView& View = Views[ViewIndex];
        const double Seconds = Now - ViewStart;
        if (Seconds < ViewSeconds)
        {
            Pose(View, Seconds);
            if (Seconds < 0) return true; // it settles
            ViewTimes.Sample();
            CSV_CUSTOM_STAT(SCRuntimeMesh, View, ViewIndex + 1, ECsvCustomStatOp::Set);
            CSV_CUSTOM_STAT(SCRuntimeMesh, Plain, bPlain ? 1 : 0, ECsvCustomStatOp::Set);
            if (const int32 Jumps = View.bJumps ? FMath::FloorToInt32(Seconds + 0.5) : 0; Jumps != SunJumps)
            {
                TurnSun(Jumps);
                CSV_CUSTOM_STAT(SCRuntimeMesh, SunJump, 1, ECsvCustomStatOp::Set);
            }
            return true;
        }
        const bool bPicture = !View.bMoves && !View.bJumps && !OutPath.IsEmpty();
        if (!bViewReported)
        {
            bViewReported = true;
            const FString Name = FString::Printf(TEXT("height=%dm camera=%ls sun=%ls tiles=%ls"), View.HeightM, View.bMoves ? TEXT("moves") : TEXT("stands"),
                View.bJumps ? TEXT("jumps") : TEXT("rests"), View.bTiles ? TEXT("shown") : TEXT("hidden"));
            UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_VIEW test=%ls view=%d %ls %ls", *Title, ViewIndex + 1, *Name, *ViewTimes.Describe());
            if (bPicture)
                FScreenshotRequest::RequestScreenshot(FPaths::Combine(OutPath, FString::Printf(TEXT("rings-%dm%ls.png"), View.HeightM, View.bTiles ? TEXT("") : TEXT("-hidden"))),
                    /*bShowUI*/ false, /*bAddFilenameSuffix*/ false);
        }
        if (bPicture && Seconds < ViewSeconds + 0.5) return true; // the picture is of this view
        if (Views.IsValidIndex(ViewIndex + 1))
        {
            EnterView(ViewIndex + 1);
            return true;
        }
        ++ViewIndex;
        EndCsvCapture();
        return false;
    }

    bool BeginViews()
    {
        // Stop BLAS accumulation before the views run so only the tiles' installation window is counted.
        Blas.End();
        Sun = FindSun(*World);
        if (Sun.IsValid()) LevelSun.Take(*Sun);
        else Sun = AddSun(*World, 2500.0f);
        if (!Camera.IsValid()) LookThroughCamera();
        if (!Sun.IsValid() || !Camera.IsValid())
        {
            UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED no sun or no camera for the views");
            bRefused = true;
            Stop();
            return false;
        }
        for (const int32 HeightM : {2, 200})
            for (const bool bMoves : {false, true})
                for (const bool bTiles : {false, true})
                    for (const bool bJumps : {false, true}) Views.Add({HeightM, bMoves, bTiles, bJumps});
        // What a reader of the numbers has to know about the session.
        FString Settings;
        for (const TCHAR* Name : {TEXT("r.VSync"), TEXT("t.MaxFPS"), TEXT("r.ScreenPercentage"), TEXT("r.DynamicRes.OperationMode"), TEXT("r.AntiAliasingMethod"),
                 TEXT("r.NGX.DLSS.Enable"), TEXT("r.Nanite.MaxNodes"), TEXT("r.Nanite.Streaming.NumInitialRootPages"), TEXT("r.Shadow.Virtual.MaxPhysicalPages"),
                 TEXT("r.Shadow.Virtual.Clipmap.LastLevel"), TEXT("r.GPUCsvStatsEnabled"), TEXT("r.GPUCsvStats.AccumulationMode")})
        {
            const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
            Settings += FString::Printf(TEXT(" %ls=%ls"), Name, Var ? *Var->GetString() : TEXT("-"));
        }
        FVector2D Size = FVector2D::ZeroVector;
        if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
        UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_SETTINGS viewport=%.0fx%.0f%ls", Size.X, Size.Y, *Settings);
#if CSV_PROFILER
        if (!OutPath.IsEmpty())
        {
            FCsvProfiler* Profiler = FCsvProfiler::Get();
            if (!Profiler->IsCapturing() && !Profiler->IsStartCapturePending())
            {
                Profiler->BeginCapture(-1, OutPath, TEXT("rings.csv"));
                bCsvCapture = true;
            }
            else UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_CSV capture already running; rings.csv skipped");
        }
#endif
        EnterView(0);
        return true;
    }

    void EnterView(int32 Index)
    {
        // A component hidden in the game leaves the scene: no pass draws it, the shadows' neither.
        if (Index == 0 || Views[Index].bTiles != Views[Index - 1].bTiles)
            for (const auto& Component : Components)
                if (Component.IsValid()) Component->SetHiddenInGame(!Views[Index].bTiles);
        ViewIndex = Index;
        ViewStart = FPlatformTime::Seconds() + ViewSettles;
        ViewTimes = FFrameTimes();
        bViewReported = false;
        TurnSun(0);
        Pose(Views[Index], -ViewSettles);
    }

    void TurnSun(int32 Jumps)
    {
        SunJumps = Jumps;
        Sun->SetWorldRotation(FRotator(-SunElevation - SunJump * Jumps, SunYaw, 0));
    }

    // Moving, the camera passes the origin in the middle of the view: at 10 m/s over the ground's every bump from 2 m, at
    // 100 m/s over its hills from 200 m.
    void Pose(const FView& View, double Seconds)
    {
        const double Xm = View.bMoves ? (View.HeightM < 100 ? 10.0 : 100.0) * (Seconds - ViewSeconds / 2.0) : 0.0;
        const double Zm = SCRuntimeMeshTest::RingHeightM(Xm, 0.0, View.HeightM < 100 ? 0 : 5) + View.HeightM;
        Camera->SetActorLocationAndRotation(FVector(Xm * 100.0, 0.0, SCRuntimeMeshTest::AboveTheLevel + Zm * 100.0), FRotator::ZeroRotator);
    }

    // A camera of the test's own as the player's view.
    void LookThroughCamera()
    {
        Player = World->GetFirstPlayerController();
        Camera = World->SpawnActor<ACameraActor>();
        if (!Camera.IsValid()) return;
        Camera->Tags.Add(TestTag);
        Camera->GetCameraComponent()->bConstrainAspectRatio = false;
        if (Player.IsValid())
        {
            OldView = Player->GetViewTarget();
            Player->SetViewTarget(Camera.Get());
        }
    }

    void Place(FBuilt& Built)
    {
        ++Finished;
        LastPlaceSeconds = FPlatformTime::Seconds() - Work->StartSeconds;
        if (bPlain ? !Built.Plain : !Built.Data)
        {
            ++Failed;
            UE_LOGF(LogSCRuntimeMesh, Error, "RUNTIME_MESH name=%ls failed: %ls", *Built.Name, *Built.Error);
            return;
        }
        if (!Actor.IsValid())
        {
            Actor = World->SpawnActor<AActor>();
            Actor->Tags.Add(TestTag);
            auto* Root = NewObject<USceneComponent>(Actor.Get());
            Actor->SetRootComponent(Root);
            Root->RegisterComponent();
        }
        const auto Mark = [Times = RenderTimes](int64 Sign) {
            ENQUEUE_RENDER_COMMAND(SCRuntimeMeshMark)([Times, Sign](FRHICommandListImmediate&) {
                Times->Microseconds += Sign * int64(FPlatformTime::Seconds() * 1e6);
            });
        };
        const SCRuntimeMeshTest::FJob& Job = Work->Jobs[Built.Job];
        TArray<UMaterialInterface*> Materials;
        for (int32 I = 0; I < Job.Materials; ++I)
            Materials.Add(Job.IsPlanet() && I == 0 ? Material.Get() : SectionMaterial(I)); // the ground master, untinted
        Mark(-1);
        UStaticMesh* Mesh = nullptr;
        if (bPlain)
        {
            FSCMeshBuildStats PlainStats;
            Mesh = FSCMeshes::InstallPlain(*Built.Plain, Actor.Get(), NAME_None, Materials, PlainStats, Built.Error);
        }
        else Mesh = SCRuntimeMesh::Install(*Built.Data, Actor.Get(), Materials, Built.Error);
        Mark(1);
        if (!Mesh)
        {
            ++Failed;
            if (bPlain)
            {
                UE_LOGF(LogSCRuntimeMesh, Error, "RUNTIME_MESH name=%ls install failed: %ls", *Built.Name, *Built.Error);
                return;
            }
            // The log has the reason. The rest would be built for nothing.
            bRefused = true;
            Stop();
            return;
        }
        const double PlaceStart = FPlatformTime::Seconds();
        auto* Component = NewObject<UStaticMeshComponent>(Actor.Get());
        if (Job.IsPlanet())
        {
            // The planet's set-up (WP-W9 section 5.3): the mesh before registering, static, no collision, no height
            // field, and the tile's offsets as custom primitive data for the ground master's wrap.
            Component->SetStaticMesh(Mesh);
            Component->SetWorldTransform(Job.Place);
            SCTerrainTile::SetUpPlanet(*Component, Material.Get(), Job.CentreXmm, Job.CentreYmm, Job.RadialMm);
        }
        else
        {
            Component->SetMobility(EComponentMobility::Movable);
            Component->SetStaticMesh(Mesh);
            Component->SetWorldTransform(Job.Place);
            Component->SetCollisionProfileName(Work->Options.bCollision ? TEXT("BlockAll") : TEXT("NoCollision"));
        }
        Component->RegisterComponent();
        const double PlaceMs = (FPlatformTime::Seconds() - PlaceStart) * 1000.0;
        Components.Add(Component);

        if (bPlain)
        {
            const auto& P = Built.Plain->Stats;
            Threads.Add(P.BuildThread);
            UE_LOGF(LogSCRuntimeMesh, Display,
                "RUNTIME_MESH name=%ls triangles=%d fallback_triangles=%d clusters=0 pages=0 cards=0 | nanite_ms=0.00 distance_field_ms=0.00 cards_ms=0.00 "
                "fallback_ms=%.2f collision_ms=0.00 thread=%u game_thread_build=%d | nanite_bytes=0 distance_field_bytes=0 fallback_bytes=%lld | "
                "install_ms=%.3f place_ms=%.3f | describe_ms=%.2f plain_ms=%.2f rt_setup_ms=%.2f",
                *Built.Name, P.Triangles, P.Triangles, P.WorkerMs(), P.BuildThread, P.bBuiltOnGameThread, P.Bytes, P.InstallMs, PlaceMs,
                Built.DescribeMs, P.BuildMs, P.RayTracingMs);
            Sum.Triangles += P.Triangles;
            Sum.FallbackMs += P.WorkerMs();
            Sum.InstallMs += P.InstallMs + PlaceMs;
            SumDescribeMs += Built.DescribeMs;
            SumPlainBuildMs += P.BuildMs;
            SumRtSetupMs += P.RayTracingMs;
            WorstInstallMs = FMath::Max(WorstInstallMs, P.InstallMs + PlaceMs);
            TotalBytes += P.Bytes;
            return;
        }
        const auto& S = Built.Data->Stats;
        Threads.Add(S.BuildThread);
        const int64 Bytes = S.NaniteBytes + S.DistanceFieldBytes + S.FallbackBytes;
        UE_LOGF(LogSCRuntimeMesh, Display,
            "RUNTIME_MESH name=%ls triangles=%d fallback_triangles=%d clusters=%d pages=%d cards=%d | nanite_ms=%.2f distance_field_ms=%.2f cards_ms=%.2f "
            "fallback_ms=%.2f collision_ms=%.2f thread=%u game_thread_build=%d | nanite_bytes=%lld distance_field_bytes=%lld fallback_bytes=%lld | "
            "install_ms=%.3f place_ms=%.3f",
            *Built.Name, S.Triangles, S.FallbackTriangles, S.Clusters, S.Pages, S.Cards, S.NaniteMs, S.DistanceFieldMs, S.CardsMs, S.FallbackMs,
            S.CollisionMs, S.BuildThread, S.bBuiltOnGameThread, S.NaniteBytes, S.DistanceFieldBytes, S.FallbackBytes, S.InstallMs, PlaceMs);
        Sum.Triangles += S.Triangles;
        Sum.Pages += S.Pages;
        Sum.NaniteMs += S.NaniteMs;
        Sum.DistanceFieldMs += S.DistanceFieldMs;
        Sum.CardsMs += S.CardsMs;
        Sum.FallbackMs += S.FallbackMs;
        Sum.CollisionMs += S.CollisionMs;
        Sum.InstallMs += S.InstallMs + PlaceMs;
        Sum.Cards += S.Cards;
        WorstInstallMs = FMath::Max(WorstInstallMs, S.InstallMs + PlaceMs);
        TotalBytes += Bytes;
    }

    // One per section, shared by the test's meshes: a tint each, where the material has a colour to set.
    UMaterialInterface* SectionMaterial(int32 Section)
    {
        while (Material && Tinted.Num() <= Section)
        {
            auto* Instance = UMaterialInstanceDynamic::Create(Material.Get(), GetTransientPackage());
            Instance->SetVectorParameterValue(TEXT("Color"), FLinearColor::MakeFromHSV8(uint8(Tinted.Num() * 43 + 24), 130, 150));
            Tinted.Emplace(Instance);
        }
        return Material ? Tinted[Section].Get() : nullptr;
    }

    void Report()
    {
        Blas.End();
        int32 NaniteProxies = 0, Proxies = 0, Hits = 0;
        for (const auto& Component : Components)
        {
            if (!Component.IsValid()) continue;
            const FPrimitiveSceneProxy* Proxy = Component->GetSceneProxy();
            Proxies += Proxy != nullptr;
            NaniteProxies += Proxy && Proxy->IsNaniteMesh();
            FHitResult Hit;
            const FVector Center = Component->Bounds.Origin + FVector(Component->Bounds.BoxExtent.X * 0.83, 0, 0);
            Hits += Component->LineTraceComponent(Hit, Center + FVector(0, 0, 1e5), Center - FVector(0, 0, 1e5), FCollisionQueryParams(NAME_None, true));
        }
        const int32 N = FMath::Max(1, Components.Num());
        // What was measured alone and what beside the camera: camera_mps=0 stands still (WP-W9 section 4).
        const double TilesPerSecond = LastPlaceSeconds > 0 ? Components.Num() / LastPlaceSeconds : 0.0;
        const FString PlainPart = bPlain
            ? FString::Printf(TEXT(" | plain: describe_ms=%.2f build_ms=%.2f rt_setup_ms=%.2f"),
                SumDescribeMs / N, SumPlainBuildMs / N, SumRtSetupMs / N)
            : FString();
        const IConsoleVariable* const RtBuildLimitVar =
            IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Geometry.MaxBuiltPrimitivesPerFrame"));
        const int32 RtBuildLimit = RtBuildLimitVar ? RtBuildLimitVar->GetInt() : -1;
        const FString BlasPart = FString::Printf(TEXT(" | %ls"),
            *SCRuntimeMeshTest::FBlasAccounting::Format(Blas.Summarize(Components.Num(), RtBuildLimit)));
        UE_LOGF(LogSCRuntimeMesh, Display,
            "RUNTIME_MESH_DONE test=%ls meshes=%d failed=%d refused=%d pages_in_use=%u triangles=%d workers=%d worker_wall_s=%.2f all_placed_s=%.2f | "
            "mean per mesh: nanite_ms=%.2f distance_field_ms=%.2f cards_ms=%.2f fallback_ms=%.2f collision_ms=%.2f cards=%.1f pages=%.1f bytes=%lld | "
            "game thread: mean_ms=%.3f worst_mesh_ms=%.3f worst_tick_ms=%.2f render_thread_ms=%.3f | rate: tiles_per_second=%.1f camera_mps=%.0f%ls%ls",
            *Title, Components.Num(), Failed, bRefused, SCRuntimeMesh::UsedPages(), Sum.Triangles, Threads.Num(), Work->WorkersDone.load(), DoneSeconds,
            Sum.NaniteMs / N, Sum.DistanceFieldMs / N, Sum.CardsMs / N, Sum.FallbackMs / N, Sum.CollisionMs / N, double(Sum.Cards) / N,
            double(Sum.Pages) / N, TotalBytes / N, Sum.InstallMs / N, WorstInstallMs, WorstTickMs, RenderTimes->Microseconds.load() / 1000.0 / N,
            TilesPerSecond, CameraMps, *PlainPart, *BlasPart);
        UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_FRAMES test=%ls before: %ls | during: %ls", *Title, *Before.Describe(), *During.Describe());
        UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_DRAWN test=%ls scene_proxies=%d nanite_proxies=%d complex_trace_hits=%d/%d", *Title, Proxies,
            NaniteProxies, Hits, Components.Num());
    }

    TWeakObjectPtr<UWorld> World;
    FString Title;
    TStrongObjectPtr<UMaterialInterface> Material;
    TArray<TStrongObjectPtr<UMaterialInterface>> Tinted;
    double BudgetMs;
    int32 Workers, FramesBefore, Sections;
    double CameraMps, CameraStartX = 0;
    bool bRings, bPlanet, bPlain;
    TSharedRef<FWork> Work = MakeShared<FWork>();
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<ACameraActor> Camera;
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<AActor> OldView;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Components;
    SCRuntimeMeshTest::FScopedClipmapLastLevel Clipmap;
    SCRuntimeMeshTest::FBlasObserver Blas;
    TSharedRef<FRenderTimes> RenderTimes = MakeShared<FRenderTimes>();
    TSet<uint32> Threads;
    FFrameTimes Before, During;

    TArray<FView> Views; // of `rings`; empty until they begin
    TWeakObjectPtr<UDirectionalLightComponent> Sun;
    SCRuntimeMeshTest::FSunTurn LevelSun;
    FString OutPath;
    FFrameTimes ViewTimes;
    double ViewStart = 0;
    int32 ViewIndex = 0, SunJumps = 0;
    bool bViewReported = false;

    FSCRuntimeMeshStats Sum;
    double SumDescribeMs = 0, SumPlainBuildMs = 0, SumRtSetupMs = 0;
    double DoneSeconds = 0, LastPlaceSeconds = 0, WorstTickMs = 0, WorstInstallMs = 0;
    int64 TotalBytes = 0;
    int32 Finished = 0, Failed = 0, FramesAfter = 0, RingsDrainFrames = 0;
    bool bLaunched = false, bRefused = false, bActive = false, bCleared = false, bCsvCapture = false;
};

TArray<TWeakPtr<FTest>> GTests; // the ones that may still run

// A movable sun already in the level: either the level's own ADirectionalLight or one AddSun spawned.
UDirectionalLightComponent* FindSun(UWorld& World)
{
    for (TActorIterator<ADirectionalLight> It(&World); It; ++It)
    {
        auto* Component = Cast<UDirectionalLightComponent>(It->GetLightComponent());
        if (Component && Component->Mobility == EComponentMobility::Movable && Component->IsVisible()) return Component;
    }
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (!It->ActorHasTag(TestTag)) continue;
        if (auto* Component = It->FindComponentByClass<UDirectionalLightComponent>()) return Component;
    }
    return nullptr;
}

// A sun, a sky and its light, for a level that has none; tagged so `clear` takes them away.
UDirectionalLightComponent* AddSun(UWorld& World, float Lux)
{
    auto* Actor = World.SpawnActor<AActor>();
    if (!Actor) return nullptr;
    Actor->Tags.Add(TestTag);
    const auto Add = [Actor](USceneComponent* Component) {
        Component->SetMobility(EComponentMobility::Movable);
        Actor->GetRootComponent() ? Component->SetupAttachment(Actor->GetRootComponent()) : (void)Actor->SetRootComponent(Component);
        Component->RegisterComponent();
    };
    auto* Sun = NewObject<UDirectionalLightComponent>(Actor);
    Sun->SetIntensity(Lux);
    Sun->SetAtmosphereSunLight(true);
    Add(Sun);
    Sun->SetWorldRotation(FRotator(-32.0, 65.0, 0.0));
    Add(NewObject<USkyAtmosphereComponent>(Actor));
    auto* Sky = NewObject<USkyLightComponent>(Actor);
    Sky->bRealTimeCapture = true;
    Add(Sky);
    return Sun;
}

bool HasActiveTest(const UWorld* World)
{
    for (const auto& Weak : GTests)
        if (const auto Test = Weak.Pin(); Test && Test->IsActiveIn(World)) return true;
    return false;
}

// Meshes or a camera of an earlier run. The sun of `sun` is not one: it is there to light the next run.
bool HasTestActors(UWorld& World)
{
    for (TActorIterator<AActor> It(&World); It; ++It)
        if (It->ActorHasTag(TestTag) && !It->FindComponentByClass<UDirectionalLightComponent>()) return true;
    return false;
}

void RunTest(const TArray<FString>& Args, UWorld* World)
{
    SCRuntimeMeshTest::FOptions Options;
    FString Refusal;
    if (World) SCRuntimeMeshTest::Parse(Args, Options, Refusal);
    else Refusal = SCRuntimeMeshTest::Usage();
    if (!Refusal.IsEmpty())
    {
        UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED %ls", *Refusal);
        return;
    }
    if (Options.Kind == SCRuntimeMeshTest::EKind::Clear)
    {
        // First the ones that still run: they would place more.
        int32 Stopped = 0, Removed = 0;
        for (const auto& Weak : GTests)
            if (const auto Test = Weak.Pin(); Test && Test->IsActiveIn(World))
            {
                Test->Cancel();
                ++Stopped;
            }
        for (TActorIterator<AActor> It(World); It; ++It)
            if (It->ActorHasTag(TestTag)) Removed += It->Destroy();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_CLEARED tests=%d stopped=%d pages_in_use=%u", Removed, Stopped, SCRuntimeMesh::UsedPages());
        return;
    }
    if (Options.Kind == SCRuntimeMeshTest::EKind::Sun)
    {
        if (HasActiveTest(World))
        {
            UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED another run is active; run clear first");
            return;
        }
        if (const UDirectionalLightComponent* Existing = FindSun(*World))
        {
            const bool bOurs = Existing->GetOwner() && Existing->GetOwner()->ActorHasTag(TestTag);
            UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED %ls",
                bOurs ? TEXT("the command's sun is already in the world; run clear first") : TEXT("the level already has a sun"));
            return;
        }
        AddSun(*World, Options.Lux);
        return;
    }
    if (HasActiveTest(World) || HasTestActors(*World))
    {
        UE_LOGF(LogSCRuntimeMesh, Warning, "RUNTIME_MESH_REFUSED another run is active or its actors remain; run clear first");
        return;
    }
    UMaterialInterface* Material = nullptr;
    if (Options.MaterialPath.IsEmpty())
    {
        Material = LoadObject<UMaterialInterface>(nullptr, TintedMaterial);
        if (Options.bPlanet || Options.Kind == SCRuntimeMeshTest::EKind::Rings)
        {
            // The ground master is a game asset (WP-W9 section 3): cooked builds contain it. When one does not, the
            // log says which material the tiles drew with instead, and the run goes on.
            if (auto* Master = LoadObject<UMaterialInterface>(nullptr, SCRuntimeMeshTest::GroundMaster)) Material = Master;
            else UE_LOGF(LogSCRuntimeMesh, Display, "RUNTIME_MESH_MATERIAL missing=%ls used=%ls", SCRuntimeMeshTest::GroundMaster, TintedMaterial);
        }
    }
    else Material = LoadObject<UMaterialInterface>(nullptr, *Options.MaterialPath);

    TArray<SCRuntimeMeshTest::FJob> Jobs;
    SCRuntimeMeshTest::MakeJobs(Options, Jobs);
    const auto Test = MakeShared<FTest>(*World, Options, Material);
    GTests.RemoveAll([](const TWeakPtr<FTest>& Weak) { return !Weak.IsValid(); });
    GTests.Add(Test);
    Test->Start(MoveTemp(Jobs));
}

FAutoConsoleCommandWithWorldAndArgs GRuntimeMeshTest(TEXT("sc.RuntimeMesh.Test"),
    TEXT("sc.RuntimeMesh.Test tile|tiles|ring|rings|sun|clear [count=] [sections=] [budget_ms=] [workers=] [before=] [lux=] [fallback=0..1] "
         "[field=0..126] [cards=0|1] [material=] [collision=0|1] [tile=bare|planet] [plain=0|1] [camera=<m/s>] [out=<folder>]: builds Nanite or plain "
         "meshes in the running game and logs their cost (WP-U7); tile=planet, rings, plain=1 and camera= measure a tile's cost, rings "
         "also what the ground costs to draw once its last tile stands (WP-W9 section 4)."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunTest));
} // namespace
#endif
