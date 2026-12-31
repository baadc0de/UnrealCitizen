// WP-W10 §3 trial: compare (a) per-block vertex-split top-3 layers vs (b) per-tile index+weight texture on a 5-layer tile.
// Editor-only trial (automation test SCBridge.TerrainTile.LayerTrial + console command sc.GroundTrial a|b|clear).
#if WITH_EDITOR
#include "SCMeshes.h"
#include "SCTerrainTile.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDDX.h"
#include "Materials/MaterialExpressionDDY.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionSubstrateEngineTypes.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Rendering/NaniteResources.h"
#include "ShaderCompiler.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include "TextureResource.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCGroundTrial, Log, All);

namespace
{
constexpr int32 TrialQuads = 64;
constexpr int32 TrialStepMm = 750; // 48 m x 48 m leaf tile
constexpr int32 TrialStride = TrialQuads + 3; // 67 (-1..65)
constexpr int32 TrialSurfaceSide = TrialQuads + 1; // 65 (0..64)
constexpr int32 TrialLayers = 5;
const FName TrialTag(TEXT("SCGroundTrial"));

enum class ETrialField : uint8 { FiveWay, Patchy };

struct FPostLayers
{
    float Raw[TrialLayers] = {};
    uint8 Id[3] = {0, 1, 2};
    uint8 W[3] = {255, 0, 0};
};

struct FMultiLayerTile
{
    TArray<int32> Heights; // TrialStride * TrialStride, mm
    TArray<FPostLayers> Posts; // TrialStride * TrialStride
};

struct FPalette3
{
    uint8 Id[3] = {0, 1, 2};
    bool operator==(const FPalette3& O) const { return Id[0] == O.Id[0] && Id[1] == O.Id[1] && Id[2] == O.Id[2]; }
};

uint32 GetTypeHash(const FPalette3& P) { return uint32(P.Id[0]) | (uint32(P.Id[1]) << 8) | (uint32(P.Id[2]) << 16); }

void QuantizeTop3(const float Raw[TrialLayers], uint8 OutId[3], uint8 OutW[3])
{
    int32 Order[TrialLayers] = {0, 1, 2, 3, 4};
    for (int32 I = 0; I < 3; ++I)
        for (int32 J = I + 1; J < TrialLayers; ++J)
            if (Raw[Order[J]] > Raw[Order[I]]) Swap(Order[I], Order[J]);
    // Sort the chosen 3 IDs ascending for a canonical tuple.
    for (int32 I = 0; I < 3; ++I)
        for (int32 J = I + 1; J < 3; ++J)
            if (Order[J] < Order[I]) Swap(Order[I], Order[J]);

    float Sum = Raw[Order[0]] + Raw[Order[1]] + Raw[Order[2]];
    if (Sum < 1e-6f)
    {
        OutId[0] = 0; OutId[1] = 1; OutId[2] = 2;
        OutW[0] = 255; OutW[1] = 0; OutW[2] = 0;
        return;
    }
    int32 Rem = 255;
    int32 MaxSlot = 0;
    for (int32 I = 0; I < 3; ++I)
    {
        OutId[I] = uint8(Order[I]);
        const int32 Q = FMath::Clamp(FMath::RoundToInt(255.0f * Raw[Order[I]] / Sum), 0, 255);
        OutW[I] = uint8(Q);
        Rem -= Q;
        if (Raw[Order[I]] > Raw[Order[MaxSlot]]) MaxSlot = I;
    }
    OutW[MaxSlot] = uint8(FMath::Clamp(int32(OutW[MaxSlot]) + Rem, 0, 255));
}

void EvalField(ETrialField Field, float Xm, float Ym, float OutRaw[TrialLayers])
{
    if (Field == ETrialField::FiveWay)
    {
        // Five curved sectors meeting at the tile centre: 1-layer interiors, 2-layer edges, 3-layer borders, 5-layer hub.
        const float Wx = Xm + 2.4f * FMath::Sin(Ym * 0.19f) + 0.9f * FMath::Cos((Xm + Ym) * 0.27f);
        const float Wy = Ym + 2.4f * FMath::Cos(Xm * 0.17f) - 0.9f * FMath::Sin((Xm - Ym) * 0.23f);
        constexpr float Radius = 11.5f;
        constexpr float InvTwoSigma2 = 1.0f / (2.0f * 7.2f * 7.2f);
        float Sum = 0.0f;
        for (int32 K = 0; K < TrialLayers; ++K)
        {
            const float Angle = K * (UE_TWO_PI / float(TrialLayers)) + 0.35f;
            const float Dx = Wx - Radius * FMath::Cos(Angle);
            const float Dy = Wy - Radius * FMath::Sin(Angle);
            OutRaw[K] = FMath::Exp(-(Dx * Dx + Dy * Dy) * InvTwoSigma2);
            Sum += OutRaw[K];
        }
        for (int32 K = 0; K < TrialLayers; ++K) OutRaw[K] /= FMath::Max(Sum, 1e-6f);
    }
    else
    {
        // Patchy biome field with 12-24 m overlapping patches of 5 layers across the tile.
        float Sum = 0.0f;
        for (int32 K = 0; K < TrialLayers; ++K)
        {
            const float P1 = FMath::PerlinNoise2D(FVector2D((Xm + 31.7f * K) / 14.0f, (Ym - 19.3f * K) / 14.0f));
            const float P2 = FMath::PerlinNoise2D(FVector2D((Xm - 13.1f * K) / 7.5f, (Ym + 41.9f * K) / 7.5f));
            OutRaw[K] = FMath::Exp(4.2f * (0.7f * P1 + 0.3f * P2));
            Sum += OutRaw[K];
        }
        for (int32 K = 0; K < TrialLayers; ++K) OutRaw[K] /= FMath::Max(Sum, 1e-6f);
    }
}

FMultiLayerTile MakeTrialTile(ETrialField Field)
{
    FMultiLayerTile Tile;
    Tile.Heights.SetNumUninitialized(TrialStride * TrialStride);
    Tile.Posts.SetNum(TrialStride * TrialStride);
    for (int32 Y = -1; Y <= TrialQuads + 1; ++Y)
    {
        for (int32 X = -1; X <= TrialQuads + 1; ++X)
        {
            const int32 Idx = (Y + 1) * TrialStride + (X + 1);
            const float Xm = (X - TrialQuads * 0.5f) * (TrialStepMm / 1000.0f);
            const float Ym = (Y - TrialQuads * 0.5f) * (TrialStepMm / 1000.0f);
            const float Hm = 1.6f * FMath::Sin(Xm / 7.5f) * FMath::Cos(Ym / 8.5f)
                           + 0.8f * FMath::Sin((Xm + Ym) / 4.2f)
                           + 0.3f * FMath::Cos((Xm - 2.0f * Ym) / 2.3f);
            Tile.Heights[Idx] = FMath::RoundToInt(Hm * 1000.0f);
            EvalField(Field, Xm, Ym, Tile.Posts[Idx].Raw);
            QuantizeTop3(Tile.Posts[Idx].Raw, Tile.Posts[Idx].Id, Tile.Posts[Idx].W);
        }
    }
    return Tile;
}

void ProjectOntoPalette(const FPostLayers& Post, const FPalette3& Pal, uint8 OutW[3], float OutFloat[3])
{
    float Raw[3] = {0.0f, 0.0f, 0.0f};
    for (int32 S = 0; S < 3; ++S)
        for (int32 P = 0; P < 3; ++P)
            if (Post.Id[P] == Pal.Id[S]) Raw[S] = Post.W[P] / 255.0f;
    const float Sum = Raw[0] + Raw[1] + Raw[2];
    if (Sum < 1e-6f)
    {
        OutW[0] = 255; OutW[1] = 0; OutW[2] = 0;
        OutFloat[0] = 1.0f; OutFloat[1] = 0.0f; OutFloat[2] = 0.0f;
        return;
    }
    int32 Rem = 255, MaxSlot = 0;
    for (int32 S = 0; S < 3; ++S)
    {
        OutFloat[S] = Raw[S] / Sum;
        const int32 Q = FMath::Clamp(FMath::RoundToInt(255.0f * OutFloat[S]), 0, 255);
        OutW[S] = uint8(Q);
        Rem -= Q;
        if (Raw[S] > Raw[MaxSlot]) MaxSlot = S;
    }
    OutW[MaxSlot] = uint8(FMath::Clamp(int32(OutW[MaxSlot]) + Rem, 0, 255));
}

struct FSplitMetrics
{
    int32 BaseVerts = 0;
    int32 SplitVerts = 0;
    int32 ExtraVerts = 0;
    int32 SplitBlockEdges = 0;
    int32 TotalBlockEdges = 0;
    float MaxBorderStep = 0.0f;
    float MeanBorderStep = 0.0f;
    float MaxPostDrop = 0.0f;
    double DescribeMs = 0.0;
};

// Option (a): pick top-3 layer IDs per BlockQuads x BlockQuads block and split vertex instances where blocks differ.
bool DescribeOptionA(const FMultiLayerTile& Tile, int32 BlockQuads, FSCDerivedMesh& Out, FSplitMetrics& Metrics)
{
    const double Start = FPlatformTime::Seconds();
    const int32 BlocksPerSide = TrialQuads / BlockQuads;
    TArray<FPalette3> BlockPalettes;
    BlockPalettes.SetNum(BlocksPerSide * BlocksPerSide);

    const auto PostAt = [&](int32 X, int32 Y) -> const FPostLayers& { return Tile.Posts[(Y + 1) * TrialStride + (X + 1)]; };
    const auto HeightAt = [&](int32 X, int32 Y) -> int32 { return Tile.Heights[(Y + 1) * TrialStride + (X + 1)]; };

    for (int32 By = 0; By < BlocksPerSide; ++By)
    {
        for (int32 Bx = 0; Bx < BlocksPerSide; ++Bx)
        {
            float Sum[TrialLayers] = {};
            for (int32 Dy = 0; Dy <= BlockQuads; ++Dy)
            {
                for (int32 Dx = 0; Dx <= BlockQuads; ++Dx)
                {
                    const FPostLayers& P = PostAt(Bx * BlockQuads + Dx, By * BlockQuads + Dy);
                    for (int32 S = 0; S < 3; ++S) Sum[P.Id[S]] += P.W[S] / 255.0f;
                }
            }
            uint8 DummyW[3];
            QuantizeTop3(Sum, BlockPalettes[By * BlocksPerSide + Bx].Id, DummyW);
        }
    }

    // Measure border discontinuities between adjacent blocks with different palettes.
    Metrics = FSplitMetrics();
    double StepSum = 0.0;
    int32 StepCount = 0;
    const auto CheckSeamPost = [&](int32 X, int32 Y, const FPalette3& A, const FPalette3& B)
    {
        const FPostLayers& P = PostAt(X, Y);
        uint8 WA[3], WB[3];
        float FA[3], FB[3];
        ProjectOntoPalette(P, A, WA, FA);
        ProjectOntoPalette(P, B, WB, FB);
        float FullA[TrialLayers] = {}, FullB[TrialLayers] = {};
        for (int32 S = 0; S < 3; ++S) { FullA[A.Id[S]] = FA[S]; FullB[B.Id[S]] = FB[S]; }
        float Diff = 0.0f;
        for (int32 L = 0; L < TrialLayers; ++L) Diff = FMath::Max(Diff, FMath::Abs(FullA[L] - FullB[L]));
        Metrics.MaxBorderStep = FMath::Max(Metrics.MaxBorderStep, Diff);
        StepSum += Diff;
        ++StepCount;
    };
    for (int32 By = 0; By < BlocksPerSide; ++By)
    {
        for (int32 Bx = 0; Bx < BlocksPerSide; ++Bx)
        {
            const FPalette3& Here = BlockPalettes[By * BlocksPerSide + Bx];
            if (Bx + 1 < BlocksPerSide)
            {
                ++Metrics.TotalBlockEdges;
                const FPalette3& East = BlockPalettes[By * BlocksPerSide + (Bx + 1)];
                if (!(Here == East))
                {
                    ++Metrics.SplitBlockEdges;
                    for (int32 Dy = 0; Dy <= BlockQuads; ++Dy)
                        CheckSeamPost((Bx + 1) * BlockQuads, By * BlockQuads + Dy, Here, East);
                }
            }
            if (By + 1 < BlocksPerSide)
            {
                ++Metrics.TotalBlockEdges;
                const FPalette3& North = BlockPalettes[(By + 1) * BlocksPerSide + Bx];
                if (!(Here == North))
                {
                    ++Metrics.SplitBlockEdges;
                    for (int32 Dx = 0; Dx <= BlockQuads; ++Dx)
                        CheckSeamPost(Bx * BlockQuads + Dx, (By + 1) * BlockQuads, Here, North);
                }
            }
        }
    }
    Metrics.MeanBorderStep = StepCount > 0 ? float(StepSum / StepCount) : 0.0f;

    // Build FMeshDescription with shared FVertexIDs and split FVertexInstanceIDs on differing block palettes.
    Out = FSCDerivedMesh();
    Out.MaterialNames.Add(TEXT("Ground"));
    Out.bHasGeometry = true;
    Out.bEnableNanite = true;

    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes Attr(Mesh);
    Attr.Register();
    Attr.GetVertexInstanceUVs().SetNumChannels(4); // UV0=metres, UV1=cover, UV2=climate, UV3=packed layer IDs

    const int32 Edge = 4 * TrialQuads;
    Metrics.BaseVerts = TrialSurfaceSide * TrialSurfaceSide + Edge;
    Mesh.ReserveNewVertices(Metrics.BaseVerts);
    Mesh.ReserveNewVertexInstances(Metrics.BaseVerts * 2);
    Mesh.ReserveNewTriangles(2 * TrialQuads * TrialQuads + 2 * Edge);

    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    Attr.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Slot_0");
    auto Positions = Attr.GetVertexPositions();
    auto Normals = Attr.GetVertexInstanceNormals();
    auto Tangents = Attr.GetVertexInstanceTangents();
    auto Signs = Attr.GetVertexInstanceBinormalSigns();
    auto Colors = Attr.GetVertexInstanceColors();
    auto UVs = Attr.GetVertexInstanceUVs();

    const auto Along = [](int32 Post) { return Post * TrialStepMm - TrialQuads * TrialStepMm / 2.0; };
    const auto Place = [&](int32 X, int32 Y) { return FVector(Along(X), Along(Y), double(HeightAt(X, Y))) / 10.0; };

    TArray<FVertexID> SurfaceVerts;
    TArray<FVector3f> SurfaceNormals, SurfaceTangents;
    SurfaceVerts.SetNumUninitialized(TrialSurfaceSide * TrialSurfaceSide);
    SurfaceNormals.SetNumUninitialized(TrialSurfaceSide * TrialSurfaceSide);
    SurfaceTangents.SetNumUninitialized(TrialSurfaceSide * TrialSurfaceSide);
    for (int32 Y = 0; Y <= TrialQuads; ++Y)
    {
        for (int32 X = 0; X <= TrialQuads; ++X)
        {
            const int32 K = Y * TrialSurfaceSide + X;
            const FVector DX = Place(X + 1, Y) - Place(X - 1, Y);
            const FVector Normal = FVector::CrossProduct(DX, Place(X, Y + 1) - Place(X, Y - 1)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
            const FVector Tangent = (DX - Normal * FVector::DotProduct(DX, Normal)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::ForwardVector);
            const FVertexID Vid = Mesh.CreateVertex();
            Positions[Vid] = FVector3f(Place(X, Y));
            SurfaceVerts[K] = Vid;
            SurfaceNormals[K] = FVector3f(Normal);
            SurfaceTangents[K] = FVector3f(Tangent);
        }
    }

    // Per-post cache of (Palette -> FVertexInstanceID) so interior posts stay 1 instance and seam posts split cleanly.
    TArray<TArray<TPair<FPalette3, FVertexInstanceID>, TInlineAllocator<4>>> PostInstances;
    PostInstances.SetNum(TrialSurfaceSide * TrialSurfaceSide);
    const auto GetCorner = [&](int32 X, int32 Y, const FPalette3& Pal) -> FVertexInstanceID
    {
        const int32 K = Y * TrialSurfaceSide + X;
        for (const auto& Entry : PostInstances[K])
            if (Entry.Key == Pal) return Entry.Value;

        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(SurfaceVerts[K]);
        Normals[Corner] = SurfaceNormals[K];
        Tangents[Corner] = SurfaceTangents[K];
        Signs[Corner] = 1.0f;
        UVs.Set(Corner, 0, FVector2f(float(Along(X) / 1000.0), float(Along(Y) / 1000.0)));
        UVs.Set(Corner, 1, FVector2f::ZeroVector);
        UVs.Set(Corner, 2, FVector2f::ZeroVector);
        UVs.Set(Corner, 3, FVector2f(float(int32(Pal.Id[0]) + int32(Pal.Id[1]) * 32), float(Pal.Id[2])));

        uint8 ProjW[3];
        float ProjF[3];
        const FPostLayers& Post = PostAt(X, Y);
        ProjectOntoPalette(Post, Pal, ProjW, ProjF);
        float Full[TrialLayers] = {};
        for (int32 S = 0; S < 3; ++S) Full[Pal.Id[S]] = ProjF[S];
        for (int32 L = 0; L < TrialLayers; ++L) Metrics.MaxPostDrop = FMath::Max(Metrics.MaxPostDrop, FMath::Abs(Full[L] - Post.Raw[L]));
        Colors[Corner] = FVector4f(FLinearColor(FColor(ProjW[0], ProjW[1], ProjW[2], 0)));
        PostInstances[K].Emplace(Pal, Corner);
        return Corner;
    };

    for (int32 Y = 0; Y < TrialQuads; ++Y)
    {
        for (int32 X = 0; X < TrialQuads; ++X)
        {
            const FPalette3& Pal = BlockPalettes[(Y / BlockQuads) * BlocksPerSide + (X / BlockQuads)];
            const FVertexInstanceID A = GetCorner(X, Y, Pal);
            const FVertexInstanceID B = GetCorner(X + 1, Y, Pal);
            const FVertexInstanceID C = GetCorner(X + 1, Y + 1, Pal);
            const FVertexInstanceID D = GetCorner(X, Y + 1, Pal);
            Mesh.CreateTriangle(Group, {A, C, B});
            Mesh.CreateTriangle(Group, {A, D, C});
        }
    }

    // Skirt inherits its parent edge block's palette.
    const double SkirtCm = 200.0;
    TArray<FIntPoint> Loop;
    Loop.Reserve(Edge);
    for (int32 I = 0; I < TrialQuads; ++I) Loop.Add({I, 0});
    for (int32 I = 0; I < TrialQuads; ++I) Loop.Add({TrialQuads, I});
    for (int32 I = 0; I < TrialQuads; ++I) Loop.Add({TrialQuads - I, TrialQuads});
    for (int32 I = 0; I < TrialQuads; ++I) Loop.Add({0, TrialQuads - I});

    const auto EdgePalette = [&](int32 EdgeIdx) -> const FPalette3&
    {
        const FIntPoint& P = Loop[EdgeIdx];
        const int32 Qx = FMath::Clamp(P.X == TrialQuads ? TrialQuads - 1 : P.X, 0, TrialQuads - 1);
        const int32 Qy = FMath::Clamp(P.Y == TrialQuads ? TrialQuads - 1 : P.Y, 0, TrialQuads - 1);
        return BlockPalettes[(Qy / BlockQuads) * BlocksPerSide + (Qx / BlockQuads)];
    };

    TArray<FVertexID> BottomVerts;
    BottomVerts.Reserve(Edge);
    for (int32 I = 0; I < Edge; ++I)
    {
        const FIntPoint& P = Loop[I];
        const int32 K = P.Y * TrialSurfaceSide + P.X;
        const FVertexID Vid = Mesh.CreateVertex();
        Positions[Vid] = Positions[SurfaceVerts[K]] - SurfaceNormals[K] * float(SkirtCm);
        BottomVerts.Add(Vid);
    }
    TArray<TArray<TPair<FPalette3, FVertexInstanceID>, TInlineAllocator<2>>> BottomInstances;
    BottomInstances.SetNum(Edge);
    const auto MakeBottomCorner = [&](int32 EdgeIdx, const FPalette3& Pal) -> FVertexInstanceID
    {
        for (const auto& Entry : BottomInstances[EdgeIdx])
            if (Entry.Key == Pal) return Entry.Value;
        const FIntPoint& P = Loop[EdgeIdx];
        const FVertexInstanceID Top = GetCorner(P.X, P.Y, Pal);
        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(BottomVerts[EdgeIdx]);
        Normals[Corner] = Normals[Top];
        Tangents[Corner] = Tangents[Top];
        Signs[Corner] = 1.0f;
        for (int32 Ch = 0; Ch < 4; ++Ch) UVs.Set(Corner, Ch, UVs.Get(Top, Ch));
        Colors[Corner] = Colors[Top];
        BottomInstances[EdgeIdx].Emplace(Pal, Corner);
        return Corner;
    };
    for (int32 I = 0; I < Edge; ++I)
    {
        const int32 Next = (I + 1) % Edge;
        const FPalette3& Pal = EdgePalette(I);
        const FVertexInstanceID T0 = GetCorner(Loop[I].X, Loop[I].Y, Pal);
        const FVertexInstanceID T1 = GetCorner(Loop[Next].X, Loop[Next].Y, Pal);
        const FVertexInstanceID B0 = MakeBottomCorner(I, Pal);
        const FVertexInstanceID B1 = MakeBottomCorner(Next, Pal);
        Mesh.CreateTriangle(Group, {T0, T1, B0});
        Mesh.CreateTriangle(Group, {T1, B1, B0});
    }

    Metrics.SplitVerts = Mesh.VertexInstances().Num();
    Metrics.ExtraVerts = Metrics.SplitVerts - Metrics.BaseVerts;
    Metrics.DescribeMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    return true;
}

// Option (b): completely unsplit standard SCTerrainTile mesh.
bool DescribeOptionB(const FMultiLayerTile& Tile, FSCDerivedMesh& Out, double& OutDescribeMs, FString& Error)
{
    const double Start = FPlatformTime::Seconds();
    FSCTerrainTile Input;
    Input.Quads = TrialQuads;
    Input.StepMm = TrialStepMm;
    Input.SkirtMm = 2000;
    Input.bUV0FromCentre = true;
    Input.Heights = Tile.Heights;
    Input.Weights.Init(FColor(255, 0, 0, 0), Tile.Heights.Num());
    Input.Cover.Init(FVector2f::ZeroVector, Tile.Heights.Num());
    Input.Climate.Init(FVector2f::ZeroVector, Tile.Heights.Num());
    const bool bOk = SCTerrainTile::Describe(Input, Out, Error);
    Out.bEnableNanite = true;
    OutDescribeMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    return bOk;
}

// Option (b) texture: 65x65 PF_R16G16B16A16_UNORM (8 bytes/texel = 33,800 B logical).
// Each uint16 channel packs (id << 8) | weight: R=(id0,w0), G=(id1,w1), B=(id2,w2), A=snow.
UTexture2D* CreatePackedTileMap(const FMultiLayerTile& Tile, int32 Side, TArray<uint16>& OutPixels, double& OutFillMs)
{
    const double Start = FPlatformTime::Seconds();
    OutPixels.SetNumUninitialized(Side * Side * 4);
    const int32 Offset = Side == TrialStride ? 0 : 1; // 67 -> -1..65, 65 -> 0..64
    for (int32 Y = 0; Y < Side; ++Y)
    {
        for (int32 X = 0; X < Side; ++X)
        {
            const FPostLayers& P = Tile.Posts[(Y + Offset) * TrialStride + (X + Offset)];
            uint16* Dst = &OutPixels[(Y * Side + X) * 4];
            Dst[0] = uint16((uint16(P.Id[0]) << 8) | P.W[0]);
            Dst[1] = uint16((uint16(P.Id[1]) << 8) | P.W[1]);
            Dst[2] = uint16((uint16(P.Id[2]) << 8) | P.W[2]);
            Dst[3] = 0;
        }
    }
    UTexture2D* Tex = UTexture2D::CreateTransient(Side, Side, PF_R16G16B16A16_UNORM);
    Tex->SRGB = false;
    Tex->Filter = TF_Nearest;
    Tex->NeverStream = true;
    Tex->AddressX = Tex->AddressY = TA_Clamp;
    FTexture2DMipMap& Mip = Tex->GetPlatformData()->Mips[0];
    void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
    FMemory::Memcpy(Data, OutPixels.GetData(), OutPixels.Num() * sizeof(uint16));
    Mip.BulkData.Unlock();
    Tex->UpdateResource();
    OutFillMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    return Tex;
}

// Measure Option (b) CPU interpolation error against the exact 5-layer field across sub-cell samples.
void MeasureOptionBError(const FMultiLayerTile& Tile, ETrialField Field, int32 MaxUnique, float& OutMaxErr, float& OutMeanErr)
{
    double SumErr = 0.0;
    int32 Samples = 0;
    OutMaxErr = 0.0f;
    const auto PostAt = [&](int32 X, int32 Y) -> const FPostLayers& { return Tile.Posts[(Y + 1) * TrialStride + (X + 1)]; };
    for (int32 Cy = 0; Cy < TrialQuads; ++Cy)
    {
        for (int32 Cx = 0; Cx < TrialQuads; ++Cx)
        {
            for (int32 Sy = 1; Sy <= 3; ++Sy)
            {
                for (int32 Sx = 1; Sx <= 3; ++Sx)
                {
                    const float Fx = Sx * 0.25f, Fy = Sy * 0.25f;
                    const float Cb[4] = {(1 - Fx) * (1 - Fy), Fx * (1 - Fy), (1 - Fx) * Fy, Fx * Fy};
                    const int32 Ox[4] = {0, 1, 0, 1}, Oy[4] = {0, 0, 1, 1};
                    float Acc[TrialLayers] = {};
                    for (int32 K = 0; K < 4; ++K)
                    {
                        const FPostLayers& P = PostAt(Cx + Ox[K], Cy + Oy[K]);
                        for (int32 S = 0; S < 3; ++S) Acc[P.Id[S]] += Cb[K] * (P.W[S] / 255.0f);
                    }
                    // Keep top MaxUnique layers, matching the shader's register table.
                    int32 Order[TrialLayers] = {0, 1, 2, 3, 4};
                    for (int32 I = 0; I < TrialLayers; ++I)
                        for (int32 J = I + 1; J < TrialLayers; ++J)
                            if (Acc[Order[J]] > Acc[Order[I]]) Swap(Order[I], Order[J]);
                    float Kept[TrialLayers] = {};
                    float Sum = 0.0f;
                    for (int32 I = 0; I < MaxUnique; ++I) { Kept[Order[I]] = Acc[Order[I]]; Sum += Kept[Order[I]]; }
                    for (int32 L = 0; L < TrialLayers; ++L) Kept[L] /= FMath::Max(Sum, 1e-6f);

                    const float Xm = (Cx + Fx - TrialQuads * 0.5f) * (TrialStepMm / 1000.0f);
                    const float Ym = (Cy + Fy - TrialQuads * 0.5f) * (TrialStepMm / 1000.0f);
                    float TrueRaw[TrialLayers];
                    EvalField(Field, Xm, Ym, TrueRaw);
                    float Err = 0.0f;
                    for (int32 L = 0; L < TrialLayers; ++L) Err = FMath::Max(Err, FMath::Abs(Kept[L] - TrueRaw[L]));
                    OutMaxErr = FMath::Max(OutMaxErr, Err);
                    SumErr += Err;
                    ++Samples;
                }
            }
        }
    }
    OutMeanErr = Samples > 0 ? float(SumErr / Samples) : 0.0f;
}

// Procedural 5-slice 256x256 sRGB Texture2DArray (distinct natural ground colours + grain, zero game data).
UTexture2DArray* CreateProceduralLayerArray()
{
    constexpr int32 Edge = 256;
    UTexture2DArray* Tex = NewObject<UTexture2DArray>(GetTransientPackage(), NAME_None, RF_Transient);
    auto* Platform = new FTexturePlatformData();
    Platform->SizeX = Edge;
    Platform->SizeY = Edge;
    Platform->SetNumSlices(TrialLayers);
    Platform->PixelFormat = PF_B8G8R8A8;

    // Distinct sRGB base colours: 0 Soil (warm brown), 1 Sand (ochre), 2 Scree (olive-grey), 3 Bedrock (slate), 4 Snow (ice white).
    const FLinearColor Base[TrialLayers] = {
        FLinearColor(0.32f, 0.20f, 0.11f),
        FLinearColor(0.76f, 0.62f, 0.34f),
        FLinearColor(0.36f, 0.44f, 0.28f),
        FLinearColor(0.18f, 0.20f, 0.25f),
        FLinearColor(0.86f, 0.90f, 0.95f),
    };

    TArray<uint8> Mip0;
    Mip0.SetNumUninitialized(Edge * Edge * TrialLayers * 4);
    for (int32 S = 0; S < TrialLayers; ++S)
    {
        for (int32 Y = 0; Y < Edge; ++Y)
        {
            for (int32 X = 0; X < Edge; ++X)
            {
                const float U = float(X) / float(Edge), V = float(Y) / float(Edge);
                const uint32 H = (uint32(X * 374761393u) ^ uint32(Y * 668265263u) ^ uint32(S * 1442695041u)) * 2246822519u;
                const float Grain = float((H >> 24) & 255u) / 255.0f - 0.5f;
                float Pattern = 0.0f;
                if (S == 0) Pattern = 0.14f * FMath::Sin(U * UE_TWO_PI * 6.0f) * FMath::Cos(V * UE_TWO_PI * 6.0f) + 0.16f * Grain; // soil loam
                else if (S == 1) Pattern = 0.16f * FMath::Sin((U * 2.0f + V * 12.0f) * UE_TWO_PI) + 0.08f * Grain; // sand ripples
                else if (S == 2) Pattern = 0.24f * Grain + 0.10f * FMath::Sin(U * UE_TWO_PI * 10.0f + V * UE_TWO_PI * 10.0f); // scree gravel
                else if (S == 3) Pattern = 0.18f * FMath::Sin((U * 8.0f - V * 4.0f) * UE_TWO_PI) + 0.12f * Grain; // bedrock strata
                else Pattern = 0.07f * FMath::Sin((U * 4.0f + V * 3.0f) * UE_TWO_PI) + 0.06f * Grain; // snow drift

                const FLinearColor C(FMath::Clamp(Base[S].R * (1.0f + Pattern), 0.02f, 0.98f),
                                     FMath::Clamp(Base[S].G * (1.0f + Pattern), 0.02f, 0.98f),
                                     FMath::Clamp(Base[S].B * (1.0f + Pattern), 0.02f, 0.98f));
                const FColor Out = C.ToFColor(/*bSRGB*/ false); // already authored in sRGB byte space
                uint8* Dst = &Mip0[((S * Edge + Y) * Edge + X) * 4];
                Dst[0] = Out.B; Dst[1] = Out.G; Dst[2] = Out.R; Dst[3] = 255;
            }
        }
    }

    // Build full box-filtered mip chain so SampleGrad works cleanly at every distance.
    TArray<uint8> Prev = MoveTemp(Mip0);
    for (int32 W = Edge; W >= 1; W >>= 1)
    {
        auto* Mip = new FTexture2DMipMap(W, W, TrialLayers);
        Mip->BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(Mip->BulkData.Realloc(Prev.Num()), Prev.GetData(), Prev.Num());
        Mip->BulkData.Unlock();
        Platform->Mips.Add(Mip);
        if (W == 1) break;
        const int32 Nw = W >> 1;
        TArray<uint8> Next;
        Next.SetNumUninitialized(Nw * Nw * TrialLayers * 4);
        for (int32 S = 0; S < TrialLayers; ++S)
            for (int32 Y = 0; Y < Nw; ++Y)
                for (int32 X = 0; X < Nw; ++X)
                    for (int32 C = 0; C < 4; ++C)
                    {
                        const int32 A = Prev[((S * W + Y * 2) * W + X * 2) * 4 + C];
                        const int32 B = Prev[((S * W + Y * 2) * W + X * 2 + 1) * 4 + C];
                        const int32 D = Prev[((S * W + Y * 2 + 1) * W + X * 2) * 4 + C];
                        const int32 E = Prev[((S * W + Y * 2 + 1) * W + X * 2 + 1) * 4 + C];
                        Next[((S * Nw + Y) * Nw + X) * 4 + C] = uint8((A + B + D + E + 2) >> 2);
                    }
        Prev = MoveTemp(Next);
    }

    Tex->SetPlatformData(Platform);
    Tex->bNotOfflineProcessed = true;
    Tex->NeverStream = true;
    Tex->SRGB = true;
    Tex->AddressX = Tex->AddressY = TA_Wrap;
    Tex->AddressZ = TA_Clamp;
    Tex->UpdateResource();
    return Tex;
}

template<typename T>
T* AddExpr(UMaterial* M)
{
    T* E = NewObject<T>(M, NAME_None, RF_Transient);
    E->Material = M;
    M->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(E);
    return E;
}

FCustomInput MakeInput(const TCHAR* Name, UMaterialExpression* Expr, int32 OutputIndex = 0)
{
    FCustomInput In;
    In.InputName = FName(Name);
    In.Input.Connect(OutputIndex, Expr);
    return In;
}

UMaterial* FinishTrialMaterial(UMaterial* M, UMaterialExpression* AlbedoExpr)
{
    auto* F0 = AddExpr<UMaterialExpressionConstant3Vector>(M);
    F0->Constant = FLinearColor(0.04f, 0.04f, 0.04f);
    auto* Rough = AddExpr<UMaterialExpressionConstant>(M);
    Rough->R = 0.85f;
    auto* Slab = AddExpr<UMaterialExpressionSubstrateSlabBSDF>(M);
    Slab->DiffuseAlbedo.Connect(0, AlbedoExpr);
    Slab->F0.Connect(0, F0);
    Slab->Roughness.Connect(0, Rough);
    M->GetEditorOnlyData()->FrontMaterial.Connect(0, Slab);
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    M->bUsedWithNanite = true;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    M->PostEditChange();
    return M;
}

UMaterial* BuildMaterialA(UTexture2DArray* Layers)
{
    UMaterial* M = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    auto* UV0 = AddExpr<UMaterialExpressionTextureCoordinate>(M); UV0->CoordinateIndex = 0;
    auto* UV3 = AddExpr<UMaterialExpressionTextureCoordinate>(M); UV3->CoordinateIndex = 3;
    auto* DDX = AddExpr<UMaterialExpressionDDX>(M); DDX->Value.Connect(0, UV0);
    auto* DDY = AddExpr<UMaterialExpressionDDY>(M); DDY->Value.Connect(0, UV0);
    auto* VC = AddExpr<UMaterialExpressionVertexColor>(M);
    auto* Arr = AddExpr<UMaterialExpressionTextureObject>(M);
    Arr->Texture = Layers;
    Arr->SamplerType = SAMPLERTYPE_Color;

    auto* Custom = AddExpr<UMaterialExpressionCustom>(M);
    Custom->OutputType = CMOT_Float3;
    Custom->Inputs = {
        MakeInput(TEXT("UV0"), UV0),
        MakeInput(TEXT("DX"), DDX),
        MakeInput(TEXT("DY"), DDY),
        MakeInput(TEXT("IDs"), UV3),
        MakeInput(TEXT("W"), VC, 0),
        MakeInput(TEXT("Layers"), Arr),
    };
    Custom->Code = TEXT(
        "uint p = (uint)round(IDs.x);\n"
        "uint ids[3] = { p & 31u, (p >> 5) & 31u, (uint)round(IDs.y) };\n"
        "float ws[3] = { W.r, W.g, W.b };\n"
        "float wsum = max(ws[0] + ws[1] + ws[2], 1e-4);\n"
        "float2 tc = UV0 * 0.25;\n"
        "float2 dx = DX * 0.25, dy = DY * 0.25;\n"
        "float3 col = 0;\n"
        "[unroll]\n"
        "for (int i = 0; i < 3; ++i) {\n"
        "    float w = ws[i] / wsum;\n"
        "    if (w > 1e-3) {\n"
        "        col += w * Layers.SampleGrad(LayersSampler, float3(tc, (float)ids[i]), dx, dy).rgb;\n"
        "    }\n"
        "}\n"
        "return col;\n");
    return FinishTrialMaterial(M, Custom);
}

UMaterial* BuildMaterialB(UTexture2DArray* Layers, UTexture2D* TileMap)
{
    UMaterial* M = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    auto* UV0 = AddExpr<UMaterialExpressionTextureCoordinate>(M); UV0->CoordinateIndex = 0;
    auto* DDX = AddExpr<UMaterialExpressionDDX>(M); DDX->Value.Connect(0, UV0);
    auto* DDY = AddExpr<UMaterialExpressionDDY>(M); DDY->Value.Connect(0, UV0);
    auto* Arr = AddExpr<UMaterialExpressionTextureObject>(M);
    Arr->Texture = Layers;
    Arr->SamplerType = SAMPLERTYPE_Color;
    auto* Map = AddExpr<UMaterialExpressionTextureObject>(M);
    Map->Texture = TileMap;
    Map->SamplerType = SAMPLERTYPE_LinearColor;

    auto* Custom = AddExpr<UMaterialExpressionCustom>(M);
    Custom->OutputType = CMOT_Float3;
    Custom->Inputs = {
        MakeInput(TEXT("UV0"), UV0),
        MakeInput(TEXT("DX"), DDX),
        MakeInput(TEXT("DY"), DDY),
        MakeInput(TEXT("Layers"), Arr),
        MakeInput(TEXT("TileMap"), Map),
    };
    Custom->Code = TEXT(
        "float2 gp = UV0 / 0.75 + 32.0;\n"
        "int2 c0 = clamp((int2)floor(gp), int2(0, 0), int2(63, 63));\n"
        "float2 f = saturate(gp - (float2)c0);\n"
        "float cb[4] = { (1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y };\n"
        "int2 off[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };\n"
        "uint uid[4] = { 255u, 255u, 255u, 255u };\n"
        "float uw[4] = { 0.0, 0.0, 0.0, 0.0 };\n"
        "int n = 0;\n"
        "[unroll]\n"
        "for (int k = 0; k < 4; ++k) {\n"
        "    uint4 raw = (uint4)round(TileMap.Load(int3(c0 + off[k], 0)) * 65535.0);\n"
        "    uint cid[3] = { raw.r >> 8, raw.g >> 8, raw.b >> 8 };\n"
        "    float cw[3] = { (raw.r & 255u) / 255.0, (raw.g & 255u) / 255.0, (raw.b & 255u) / 255.0 };\n"
        "    [unroll]\n"
        "    for (int s = 0; s < 3; ++s) {\n"
        "        float contrib = cb[k] * cw[s];\n"
        "        if (contrib > 1e-4) {\n"
        "            bool found = false;\n"
        "            [unroll]\n"
        "            for (int u = 0; u < 4; ++u) {\n"
        "                if (u < n && uid[u] == cid[s]) { uw[u] += contrib; found = true; break; }\n"
        "            }\n"
        "            if (!found) {\n"
        "                if (n < 4) { uid[n] = cid[s]; uw[n] = contrib; n++; }\n"
        "                else {\n"
        "                    int mi = 0;\n"
        "                    if (uw[1] < uw[mi]) mi = 1;\n"
        "                    if (uw[2] < uw[mi]) mi = 2;\n"
        "                    if (uw[3] < uw[mi]) mi = 3;\n"
        "                    if (contrib > uw[mi]) { uid[mi] = cid[s]; uw[mi] = contrib; }\n"
        "                }\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "}\n"
        "float wsum = max(uw[0] + uw[1] + uw[2] + uw[3], 1e-4);\n"
        "float2 tc = UV0 * 0.25;\n"
        "float2 dx = DX * 0.25, dy = DY * 0.25;\n"
        "float3 col = 0;\n"
        "[unroll]\n"
        "for (int i = 0; i < 4; ++i) {\n"
        "    float w = uw[i] / wsum;\n"
        "    if (i < n && w > 1e-3) {\n"
        "        col += w * Layers.SampleGrad(LayersSampler, float3(tc, (float)uid[i]), dx, dy).rgb;\n"
        "    }\n"
        "}\n"
        "return col;\n");
    return FinishTrialMaterial(M, Custom);
}

struct FTrialHold
{
    TStrongObjectPtr<UTexture2DArray> Layers;
    TStrongObjectPtr<UTexture2D> TileMap;
    TStrongObjectPtr<UMaterial> MatA;
    TStrongObjectPtr<UMaterial> MatB;
    TStrongObjectPtr<UStaticMesh> MeshA;
    TStrongObjectPtr<UStaticMesh> MeshB;
};
FTrialHold GHold;

void ClearTrialActors(UWorld& World)
{
    TArray<AActor*> ToDestroy;
    for (TActorIterator<AActor> It(&World); It; ++It)
        if (It->ActorHasTag(TrialTag)) ToDestroy.Add(*It);
    for (AActor* A : ToDestroy) A->Destroy();
}

void SpawnTrialSun(UWorld& World)
{
    auto* Actor = World.SpawnActor<AActor>();
    if (!Actor) return;
    Actor->Tags.Add(TrialTag);
    const auto Add = [Actor](USceneComponent* C) {
        C->SetMobility(EComponentMobility::Movable);
        if (Actor->GetRootComponent()) C->SetupAttachment(Actor->GetRootComponent());
        else Actor->SetRootComponent(C);
        C->RegisterComponent();
    };
    auto* Sun = NewObject<UDirectionalLightComponent>(Actor);
    Sun->SetIntensity(2500.0f);
    Sun->SetAtmosphereSunLight(true);
    Add(Sun);
    Sun->SetWorldRotation(FRotator(-55.0, 35.0, 0.0));
    Add(NewObject<USkyAtmosphereComponent>(Actor));
    auto* Sky = NewObject<USkyLightComponent>(Actor);
    Sky->bRealTimeCapture = true;
    Add(Sky);
}

FAutoConsoleCommandWithWorldAndArgs GGroundTrialCmd(
    TEXT("sc.GroundTrial"),
    TEXT("WP-W10 §3 trial: sc.GroundTrial a|b|clear"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World) {
        if (!World) return;
        const FString Mode = Args.IsEmpty() ? TEXT("a") : Args[0].ToLower();
        ClearTrialActors(*World);
        if (Mode == TEXT("clear")) return;

        const FMultiLayerTile Tile = MakeTrialTile(ETrialField::FiveWay);
        if (!GHold.Layers.IsValid()) GHold.Layers.Reset(CreateProceduralLayerArray());
        if (!GHold.TileMap.IsValid())
        {
            TArray<uint16> Pixels;
            double FillMs = 0.0;
            GHold.TileMap.Reset(CreatePackedTileMap(Tile, TrialSurfaceSide, Pixels, FillMs));
        }

        UStaticMesh* Mesh = nullptr;
        UMaterial* Mat = nullptr;
        FString Error;
        FSCMeshBuildStats Stats;
        if (Mode == TEXT("a"))
        {
            if (!GHold.MatA.IsValid()) GHold.MatA.Reset(BuildMaterialA(GHold.Layers.Get()));
            if (!GHold.MeshA.IsValid())
            {
                FSCDerivedMesh Desc;
                FSplitMetrics M;
                DescribeOptionA(Tile, 4, Desc, M);
                GHold.MeshA.Reset(FSCMeshes::Instantiate(Desc, GetTransientPackage(), NAME_None, false, GHold.MatA.Get(), Stats, Error));
            }
            Mesh = GHold.MeshA.Get();
            Mat = GHold.MatA.Get();
        }
        else
        {
            if (!GHold.MatB.IsValid()) GHold.MatB.Reset(BuildMaterialB(GHold.Layers.Get(), GHold.TileMap.Get()));
            if (!GHold.MeshB.IsValid())
            {
                FSCDerivedMesh Desc;
                double DescMs = 0.0;
                DescribeOptionB(Tile, Desc, DescMs, Error);
                GHold.MeshB.Reset(FSCMeshes::Instantiate(Desc, GetTransientPackage(), NAME_None, false, GHold.MatB.Get(), Stats, Error));
            }
            Mesh = GHold.MeshB.Get();
            Mat = GHold.MatB.Get();
        }
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();

        SpawnTrialSun(*World);
        auto* Actor = World->SpawnActor<AActor>();
        if (!Actor || !Mesh) return;
        Actor->Tags.Add(TrialTag);
        auto* Comp = NewObject<UStaticMeshComponent>(Actor);
        Comp->SetStaticMesh(Mesh);
        Comp->SetMaterial(0, Mat);
        Comp->SetMobility(EComponentMobility::Static);
        Comp->SetCollisionProfileName(TEXT("NoCollision"));
        Comp->SetWorldLocation(FVector(0.0, 0.0, 20000.0));
        Actor->SetRootComponent(Comp);
        Comp->RegisterComponent();
        UE_LOGF(LogSCGroundTrial, Display, "GROUND_TRIAL mode=%ls nanite=%d clusters=%d",
                *Mode, Mesh->HasValidNaniteData() ? 1 : 0,
                Mesh->HasValidNaniteData() ? int32(Mesh->GetRenderData()->GetNaniteResources()->NumClusters) : 0);
    }));

#if WITH_DEV_AUTOMATION_TESTS
FString TranslateMaterial(UMaterial* Material)
{
    FMaterialResource* Res = Material->AllocateResource();
    Res->SetMaterial(Material, nullptr, GMaxRHIShaderPlatform);
    FString Src;
    if (!Res->GetMaterialExpressionSource(Src)) Src.Reset();
    delete Res;
    return Src;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainLayerTrialTest, "SCBridge.TerrainTile.LayerTrial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCTerrainLayerTrialTest::RunTest(const FString&)
{
    UTexture2DArray* Layers = CreateProceduralLayerArray();
    const auto RunField = [&](ETrialField Field, const TCHAR* Label) {
        const FMultiLayerTile Tile = MakeTrialTile(Field);
        FString Error;

        // Baseline / Option (b): unsplit mesh + 65x65 (and 67x67) packed RGBA16_UNORM texture.
        FSCDerivedMesh DescB;
        double DescBMs = 0.0;
        TestTrue(TEXT("describe B"), DescribeOptionB(Tile, DescB, DescBMs, Error));

        double PlainBMsSum = 0.0;
        int64 PlainBBytes = 0;
        int32 PlainBVerts = 0;
        for (int32 R = 0; R < 5; ++R)
        {
            auto Built = FSCMeshes::BuildPlain(DescB, Error);
            if (!TestNotNull(TEXT("plain B"), Built.Get())) return;
            PlainBMsSum += Built->Stats.WorkerMs();
            PlainBBytes = Built->Stats.Bytes;
            PlainBVerts = int32(Built->Render->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices());
        }
        const double PlainBMs = PlainBMsSum / 5.0;

        FSCMeshBuildStats NaniteBStats;
        const double NaniteBStart = FPlatformTime::Seconds();
        UStaticMesh* MeshB = FSCMeshes::Instantiate(DescB, GetTransientPackage(), NAME_None, false, nullptr, NaniteBStats, Error);
        const double NaniteBMs = (FPlatformTime::Seconds() - NaniteBStart) * 1000.0;
        if (!TestNotNull(TEXT("nanite B"), MeshB) || !TestTrue(TEXT("B has Nanite"), MeshB->HasValidNaniteData())) return;
        const auto* NB = MeshB->GetRenderData()->GetNaniteResources();
        const int64 NaniteBBytes = int64(NB->RootData.Num()) + NB->StreamablePages.GetBulkDataSize();
        const uint32 NBClusters = NB->NumClusters, NBRootPages = NB->NumRootPages;
        const int32 NBTotalPages = NB->PageStreamingStates.Num();

        // Measure Option (b) texture fill (65x65 and 67x67 packed RGBA16_UNORM, plus 2x RGBA8 and atlas UpdateTextureRegions).
        TArray<uint16> Pixels65, Pixels67;
        double Tex65Sum = 0.0, Tex67Sum = 0.0;
        UTexture2D* Map65 = nullptr;
        for (int32 R = 0; R < 10; ++R)
        {
            double Ms = 0.0;
            Map65 = CreatePackedTileMap(Tile, TrialSurfaceSide, Pixels65, Ms);
            Tex65Sum += Ms;
            CreatePackedTileMap(Tile, TrialStride, Pixels67, Ms);
            Tex67Sum += Ms;
        }
        // Measure shared 2048x2048 atlas sub-rect upload (UpdateTextureRegions).
        UTexture2D* Atlas = UTexture2D::CreateTransient(2048, 2048, PF_R16G16B16A16_UNORM);
        Atlas->SRGB = false;
        Atlas->Filter = TF_Nearest;
        Atlas->NeverStream = true;
        Atlas->UpdateResource();
        double AtlasSum = 0.0;
        for (int32 R = 0; R < 10; ++R)
        {
            const double T0 = FPlatformTime::Seconds();
            for (int32 Y = 0; Y < TrialSurfaceSide; ++Y)
                for (int32 X = 0; X < TrialSurfaceSide; ++X)
                {
                    const FPostLayers& P = Tile.Posts[(Y + 1) * TrialStride + (X + 1)];
                    uint16* Dst = &Pixels65[(Y * TrialSurfaceSide + X) * 4];
                    Dst[0] = uint16((uint16(P.Id[0]) << 8) | P.W[0]);
                    Dst[1] = uint16((uint16(P.Id[1]) << 8) | P.W[1]);
                    Dst[2] = uint16((uint16(P.Id[2]) << 8) | P.W[2]);
                    Dst[3] = 0;
                }
            FUpdateTextureRegion2D Region(0, 0, 0, 0, TrialSurfaceSide, TrialSurfaceSide);
            Atlas->UpdateTextureRegions(0, 1, &Region, TrialSurfaceSide * 8, 8, reinterpret_cast<uint8*>(Pixels65.GetData()));
            AtlasSum += (FPlatformTime::Seconds() - T0) * 1000.0;
        }

        const double Start2x8 = FPlatformTime::Seconds();
        TArray<uint8> Id8, Wt8;
        Id8.SetNumUninitialized(TrialSurfaceSide * TrialSurfaceSide * 4);
        Wt8.SetNumUninitialized(TrialSurfaceSide * TrialSurfaceSide * 4);
        for (int32 R = 0; R < 10; ++R)
        {
            for (int32 Y = 0; Y < TrialSurfaceSide; ++Y)
                for (int32 X = 0; X < TrialSurfaceSide; ++X)
                {
                    const FPostLayers& P = Tile.Posts[(Y + 1) * TrialStride + (X + 1)];
                    const int32 K = (Y * TrialSurfaceSide + X) * 4;
                    Id8[K] = P.Id[0]; Id8[K + 1] = P.Id[1]; Id8[K + 2] = P.Id[2]; Id8[K + 3] = 0;
                    Wt8[K] = P.W[0]; Wt8[K + 1] = P.W[1]; Wt8[K + 2] = P.W[2]; Wt8[K + 3] = 0;
                }
            for (const TArray<uint8>* Src : {&Id8, &Wt8})
            {
                UTexture2D* T = UTexture2D::CreateTransient(TrialSurfaceSide, TrialSurfaceSide, PF_R8G8B8A8);
                T->SRGB = false; T->Filter = TF_Nearest; T->NeverStream = true;
                FTexture2DMipMap& Mip = T->GetPlatformData()->Mips[0];
                FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Src->GetData(), Src->Num());
                Mip.BulkData.Unlock();
                T->UpdateResource();
            }
        }
        const double Tex2x8Ms = (FPlatformTime::Seconds() - Start2x8) * 100.0; // /10 runs * 1000

        float ErrB3Max = 0.0f, ErrB3Mean = 0.0f, ErrB4Max = 0.0f, ErrB4Mean = 0.0f;
        MeasureOptionBError(Tile, Field, 3, ErrB3Max, ErrB3Mean);
        MeasureOptionBError(Tile, Field, 4, ErrB4Max, ErrB4Mean);

        // Also measure Nanite's coarsest root-page triangle/cluster reduction vs reduced fallback (25% target).
        auto CountCoarseFallback = [&](UStaticMesh* Mesh, int32& OutTris, int32& OutVerts)
        {
            FMeshNaniteSettings& NS = Mesh->GetNaniteSettings();
            NS.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
            NS.FallbackPercentTriangles = 0.25f;
            Mesh->Build(true);
            const auto& LOD0 = Mesh->GetRenderData()->LODResources[0];
            OutTris = LOD0.GetNumTriangles();
            OutVerts = int32(LOD0.VertexBuffers.PositionVertexBuffer.GetNumVertices());
        };
        int32 RedBTris = 0, RedBVerts = 0;
        CountCoarseFallback(MeshB, RedBTris, RedBVerts);

        UE_LOGF(LogSCGroundTrial, Display,
                "TRIAL_B[%ls] verts=%d plain_bytes=%lld nanite_bytes=%lld tex65_bytes=%d tex67_bytes=%d "
                "clusters=%u root_pages=%u total_pages=%d red25_tris=%d red25_verts=%d "
                "desc_ms=%.2f plain_ms=%.2f nanite_ms=%.1f tex65_ms=%.3f tex67_ms=%.3f tex2x8_ms=%.3f atlas_ms=%.3f "
                "err3_max=%.4f err3_mean=%.4f err4_max=%.4f err4_mean=%.4f",
                Label, PlainBVerts, PlainBBytes, NaniteBBytes, TrialSurfaceSide * TrialSurfaceSide * 8, TrialStride * TrialStride * 8,
                NBClusters, NBRootPages, NBTotalPages, RedBTris, RedBVerts,
                DescBMs, PlainBMs, NaniteBMs, Tex65Sum / 10.0, Tex67Sum / 10.0, Tex2x8Ms, AtlasSum / 10.0,
                ErrB3Max, ErrB3Mean, ErrB4Max, ErrB4Mean);

        // Option (a): test block sizes 4x4, 2x2, and 1x1.
        for (const int32 Bq : {4, 2, 1})
        {
            FSCDerivedMesh DescA;
            FSplitMetrics M;
            TestTrue(TEXT("describe A"), DescribeOptionA(Tile, Bq, DescA, M));

            double PlainAMsSum = 0.0;
            int64 PlainABytes = 0;
            int32 PlainAVerts = 0;
            for (int32 R = 0; R < 5; ++R)
            {
                auto Built = FSCMeshes::BuildPlain(DescA, Error);
                if (!TestNotNull(TEXT("plain A"), Built.Get())) return;
                PlainAMsSum += Built->Stats.WorkerMs();
                PlainABytes = Built->Stats.Bytes;
                PlainAVerts = int32(Built->Render->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices());
            }
            const double PlainAMs = PlainAMsSum / 5.0;

            FSCMeshBuildStats NaniteAStats;
            const double NaniteAStart = FPlatformTime::Seconds();
            UStaticMesh* MeshA = FSCMeshes::Instantiate(DescA, GetTransientPackage(), NAME_None, false, nullptr, NaniteAStats, Error);
            const double NaniteAMs = (FPlatformTime::Seconds() - NaniteAStart) * 1000.0;
            if (!TestNotNull(TEXT("nanite A"), MeshA) || !TestTrue(TEXT("A has Nanite"), MeshA->HasValidNaniteData())) return;
            const auto* NA = MeshA->GetRenderData()->GetNaniteResources();
            const int64 NaniteABytes = int64(NA->RootData.Num()) + NA->StreamablePages.GetBulkDataSize();
            const uint32 NAClusters = NA->NumClusters, NARootPages = NA->NumRootPages;
            const int32 NATotalPages = NA->PageStreamingStates.Num();
            int32 RedATris = 0, RedAVerts = 0;
            CountCoarseFallback(MeshA, RedATris, RedAVerts);

            UE_LOGF(LogSCGroundTrial, Display,
                    "TRIAL_A[%ls,B=%d] verts=%d (+%d, +%.1f%%) plain_bytes=%lld (+%lld) nanite_bytes=%lld (+%lld) "
                    "clusters=%u (%+d) root_pages=%u total_pages=%d red25_tris=%d red25_verts=%d "
                    "split_edges=%d/%d max_step=%.4f mean_step=%.4f max_drop=%.4f "
                    "desc_ms=%.2f plain_ms=%.2f nanite_ms=%.1f",
                    Label, Bq, PlainAVerts, PlainAVerts - PlainBVerts, 100.0 * (PlainAVerts - PlainBVerts) / double(PlainBVerts),
                    PlainABytes, PlainABytes - PlainBBytes, NaniteABytes, NaniteABytes - NaniteBBytes,
                    NAClusters, int32(NAClusters) - int32(NBClusters), NARootPages, NATotalPages,
                    RedATris, RedAVerts,
                    M.SplitBlockEdges, M.TotalBlockEdges, M.MaxBorderStep, M.MeanBorderStep, M.MaxPostDrop,
                    M.DescribeMs, PlainAMs, NaniteAMs);
        }

        if (Field == ETrialField::FiveWay)
        {
            UMaterial* MatA = BuildMaterialA(Layers);
            UMaterial* MatB = BuildMaterialB(Layers, Map65);
            const FString SrcA = TranslateMaterial(MatA);
            const FString SrcB = TranslateMaterial(MatB);
            TestTrue(TEXT("MaterialA translates"), SrcA.Contains(TEXT("SampleGrad")));
            TestTrue(TEXT("MaterialB translates"), SrcB.Contains(TEXT("TileMap.Load")) && SrcB.Contains(TEXT("SampleGrad")));
        }
    };

    RunField(ETrialField::FiveWay, TEXT("FiveWay"));
    RunField(ETrialField::Patchy, TEXT("Patchy"));
    return !HasAnyErrors();
}
#endif
} // namespace
#endif
