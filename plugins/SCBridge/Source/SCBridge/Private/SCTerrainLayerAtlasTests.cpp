// WP-W10 PR 1: tests for FSCTerrainLayerAtlas (exact PF_FloatRGBA half-float packing, dynamic sizing & full-refusal
// lifecycle, and border weight continuity across same-size tiles, 2:1 different-size tiles, and cube-face edges).
#if WITH_DEV_AUTOMATION_TESTS
#include "SCTerrainLayerAtlas.h"
#include "SCTerrainTile.h"
#include "Planet/SCPlanetLattice.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/Float16.h"
#include "Misc/AutomationTest.h"

namespace
{
constexpr EAutomationTestFlags AtlasFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

// Smooth deterministic 5-layer field over any 3D direction or 2D point, returning top-3 quantized posts.
FSCTerrainPostLayers Eval5Layer3D(const FVector& Dir)
{
    const FVector P = Dir.GetSafeNormal();
    const FVector Centres[5] = {
        FVector(1.0, 0.0, 0.0).GetSafeNormal(),
        FVector(0.8, 0.6, 0.2).GetSafeNormal(),
        FVector(0.6, 0.8, -0.2).GetSafeNormal(),
        FVector(0.7, 0.3, 0.6).GetSafeNormal(),
        FVector(0.7, 0.3, -0.6).GetSafeNormal(),
    };
    float Raw[5] = {};
    float Sum = 0.0f;
    for (int32 K = 0; K < 5; ++K)
    {
        const double D2 = (P - Centres[K]).SizeSquared();
        Raw[K] = float(FMath::Exp(-D2 * 4.5));
        Sum += Raw[K];
    }
    int32 Order[5] = {0, 1, 2, 3, 4};
    for (int32 I = 0; I < 3; ++I)
        for (int32 J = I + 1; J < 5; ++J)
            if (Raw[Order[J]] > Raw[Order[I]]) Swap(Order[I], Order[J]);
    for (int32 I = 0; I < 3; ++I)
        for (int32 J = I + 1; J < 3; ++J)
            if (Order[J] < Order[I]) Swap(Order[I], Order[J]);

    FSCTerrainPostLayers Out;
    const float TopSum = FMath::Max(Raw[Order[0]] + Raw[Order[1]] + Raw[Order[2]], 1e-6f);
    int32 Rem = 255, MaxS = 0;
    for (int32 I = 0; I < 3; ++I)
    {
        Out.Id[I] = uint8(Order[I] * 4 + 1); // spread across layer IDs 1, 5, 9, 13, 17 (>4 layers!)
        const int32 Q = FMath::Clamp(FMath::RoundToInt(255.0f * Raw[Order[I]] / TopSum), 0, 255);
        Out.Weight[I] = uint8(Q);
        Rem -= Q;
        if (Raw[Order[I]] > Raw[Order[MaxS]]) MaxS = I;
    }
    Out.Weight[MaxS] = uint8(FMath::Clamp(int32(Out.Weight[MaxS]) + Rem, 0, 255));
    Out.Snow = uint8(FMath::Clamp(FMath::RoundToInt(255.0 * (0.5 + 0.5 * P.Z)), 0, 255));
    return Out;
}

FSCTerrainPostLayers Eval5Layer2D(double Xm, double Ym)
{
    return Eval5Layer3D(FVector(100.0, Xm, Ym));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainAtlasHalfRoundTripTest, "SCBridge.TerrainTile.LayerAtlas.HalfRoundTrip", AtlasFlags)
bool FSCTerrainAtlasHalfRoundTripTest::RunTest(const FString&)
{
    // Every (layer_id 0..31, weight 0..255) pair must encode as a normal positive half-float and round-trip bit-exactly.
    for (int32 Id = 0; Id < FSCTerrainLayerAtlas::MaxLayers; ++Id)
    {
        for (int32 W = 0; W <= 255; ++W)
        {
            const uint16 Enc = FSCTerrainLayerAtlas::EncodeHalf(uint8(Id), uint8(W));
            FFloat16 H;
            H.Encoded = Enc;
            const float F = H.GetFloat();
            if (!FMath::IsFinite(F) || F <= 0.0f)
            {
                AddError(FString::Printf(TEXT("id=%d w=%d produced non-normal half 0x%04x (%.6g)"), Id, W, Enc, F));
                return false;
            }
            const FFloat16 Back(F);
            uint8 DecId = 255, DecW = 255;
            FSCTerrainLayerAtlas::DecodeHalf(Back.Encoded, DecId, DecW);
            if (Back.Encoded != Enc || DecId != Id || DecW != W)
            {
                AddError(FString::Printf(TEXT("id=%d w=%d round-trip mismatch: enc=0x%04x back=0x%04x dec=(%u,%u)"),
                                         Id, W, Enc, Back.Encoded, DecId, DecW));
                return false;
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainAtlasLifecycleTest, "SCBridge.TerrainTile.LayerAtlas.Lifecycle", AtlasFlags)
bool FSCTerrainAtlasLifecycleTest::RunTest(const FString&)
{
    // Sized from resident + exchange counts, not a hardcoded 900.
    FSCTerrainLayerAtlas Atlas;
    if (!TestTrue(TEXT("init atlas for 6 resident + 2 exchange"), Atlas.Init(65, 6, 2, nullptr, /*bKeepCpuMirror*/ true)))
        return false;
    TestEqual(TEXT("exact capacity"), Atlas.GetCapacity(), 8);
    TestEqual(TEXT("cols"), Atlas.GetCols(), 3);
    TestEqual(TEXT("rows"), Atlas.GetRows(), 3);
    TestNotNull(TEXT("texture allocated"), Atlas.GetTexture());

    TArray<int32> Held;
    for (int32 I = 0; I < 8; ++I)
    {
        const int32 Slot = Atlas.Acquire();
        TestTrue(TEXT("valid unique slot"), Slot >= 0 && Slot < 8 && !Held.Contains(Slot));
        Held.Add(Slot);
    }
    TestEqual(TEXT("full atlas returns INDEX_NONE (caller waits, never aliases)"), Atlas.Acquire(), INDEX_NONE);
    TestEqual(TEXT("free count is 0"), Atlas.GetFreeCount(), 0);

    // Untracked slot cannot be released with nullptr (prevents bypassing the component check).
    TestFalse(TEXT("untracked slot refuses null component release"), Atlas.Release(Held[1], nullptr));
    TestTrue(TEXT("untracked slot still allocated"), Atlas.IsAllocated(Held[1]));

    // A slot cannot be released while any bound component (e.g. Plain or Nanite sharing a slot) is still registered.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("test world"), World)) return false;
    World->InitializeActorsForPlay(FURL());
    AActor* Actor = World->SpawnActor<AActor>();
    auto* Comp = NewObject<UStaticMeshComponent>(Actor);
    Actor->SetRootComponent(Comp);
    Comp->RegisterComponent();
    TestTrue(TEXT("bind plain component"), Atlas.BindComponent(Held[0], *Comp, 0.75f, 64));
    TestEqual(TEXT("CPD slot written (1-based)"), Comp->GetCustomPrimitiveData().Data[FSCTerrainLayerAtlas::CpdSlotIndex], float(Held[0] + 1));
    TestEqual(TEXT("CPD step written"), Comp->GetCustomPrimitiveData().Data[FSCTerrainLayerAtlas::CpdStepIndex], 0.75f);
    TestEqual(TEXT("CPD quads written"), Comp->GetCustomPrimitiveData().Data[FSCTerrainLayerAtlas::CpdQuadsIndex], 64.0f);

    // Second component (Nanite form) binds to the same slot during overlap.
    auto* NaniteComp = NewObject<UStaticMeshComponent>(Actor);
    NaniteComp->SetupAttachment(Comp);
    NaniteComp->RegisterComponent();
    TestTrue(TEXT("bind shared Nanite component"), Atlas.BindComponent(Held[0], *NaniteComp, 0.75f, 64));

    TestFalse(TEXT("release refused while component is registered"), Atlas.Release(Held[0], Comp));
    TestTrue(TEXT("slot still allocated"), Atlas.IsAllocated(Held[0]));
    TestEqual(TEXT("still full"), Atlas.Acquire(), INDEX_NONE);

    // Unregistering only the plain component must STILL refuse release while NaniteComp is registered.
    Comp->UnregisterComponent();
    Atlas.UnbindComponent(Held[0], *Comp);
    TestEqual(TEXT("pooled/retired component CPD cleared to 0"), Comp->GetCustomPrimitiveData().Data[FSCTerrainLayerAtlas::CpdSlotIndex], 0.0f);
    TestFalse(TEXT("release refused while shared Nanite sibling is registered"), Atlas.Release(Held[0], Comp));
    TestTrue(TEXT("slot still allocated for Nanite sibling"), Atlas.IsAllocated(Held[0]));

    NaniteComp->UnregisterComponent();
    TestTrue(TEXT("release succeeds once every bound component is gone"), Atlas.Release(Held[0], NaniteComp));
    TestFalse(TEXT("slot now free"), Atlas.IsAllocated(Held[0]));
    TestEqual(TEXT("re-acquire returns freed slot"), Atlas.Acquire(), Held[0]);

    // Multi-layer (>4) projection picks top-3 in ascending ID order summing to 255.
    const uint8 EightLayers[8] = {10, 5, 80, 0, 120, 40, 0, 0};
    const FSCTerrainPostLayers Multi = FSCTerrainPostLayers::FromLayerWeights(MakeArrayView(EightLayers, 8), 99);
    TestEqual(TEXT("top-3 id 0"), int32(Multi.Id[0]), 2);
    TestEqual(TEXT("top-3 id 1"), int32(Multi.Id[1]), 4);
    TestEqual(TEXT("top-3 id 2"), int32(Multi.Id[2]), 5);
    TestEqual(TEXT("top-3 weights sum to 255"), int32(Multi.Weight[0]) + int32(Multi.Weight[1]) + int32(Multi.Weight[2]), 255);
    TestEqual(TEXT("snow preserved"), int32(Multi.Snow), 99);

    World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainAtlasBordersTest, "SCBridge.TerrainTile.LayerAtlas.TileBorders", AtlasFlags)
bool FSCTerrainAtlasBordersTest::RunTest(const FString&)
{
    constexpr int32 Quads = 16;
    constexpr int32 PostSide = Quads + 1;
    FSCTerrainLayerAtlas Atlas;
    if (!TestTrue(TEXT("init border test atlas"), Atlas.Init(PostSide, 6, 0, nullptr, /*bKeepCpuMirror*/ true)))
        return false;

    auto Fill2DTile = [&](double CentreXm, double CentreYm, double StepM) -> int32 {
        const int32 Slot = Atlas.Acquire();
        TArray<FSCTerrainPostLayers> Posts;
        Posts.SetNumUninitialized(PostSide * PostSide);
        for (int32 Y = 0; Y < PostSide; ++Y)
            for (int32 X = 0; X < PostSide; ++X)
                Posts[Y * PostSide + X] = Eval5Layer2D(CentreXm + (X - Quads * 0.5) * StepM,
                                                       CentreYm + (Y - Quads * 0.5) * StepM);
        TestTrue(TEXT("upload 2D tile"), Atlas.UploadPosts(Slot, Posts));
        return Slot;
    };

    // 1. Same-size neighbours (16 m tiles, 1 m step) sharing X = 0.
    const int32 LeftSlot = Fill2DTile(-8.0, 0.0, 1.0);
    const int32 RightSlot = Fill2DTile(+8.0, 0.0, 1.0);
    for (int32 S = 0; S <= 32; ++S)
    {
        const float Ym = -8.0f + 0.5f * S;
        float WL[FSCTerrainLayerAtlas::MaxLayers], WR[FSCTerrainLayerAtlas::MaxLayers];
        float SnowL = 0, SnowR = 0;
        TestTrue(TEXT("sample left"), Atlas.SampleCell(LeftSlot, +8.0f, Ym, 1.0f, Quads, WL, SnowL));
        TestTrue(TEXT("sample right"), Atlas.SampleCell(RightSlot, -8.0f, Ym, 1.0f, Quads, WR, SnowR));
        for (int32 L = 0; L < FSCTerrainLayerAtlas::MaxLayers; ++L)
            if (FMath::Abs(WL[L] - WR[L]) > 1e-5f)
                AddError(FString::Printf(TEXT("same-size edge mismatch at y=%.1f layer=%d: %.5f vs %.5f"), Ym, L, WL[L], WR[L]));
        if (FMath::Abs(SnowL - SnowR) > 1e-5f)
            AddError(FString::Printf(TEXT("same-size snow mismatch at y=%.1f"), Ym));
    }

    // 2. Different-size (2:1 LOD) neighbours: coarse tile (32 m, step 2 m) at X in [-32, 0] meeting
    //    fine child tile (16 m, step 1 m) at X in [0, 16], Y in [0, 16]. At every shared coarse post Y = 0, 2, ..., 16,
    //    both tiles must return identical weights.
    const int32 CoarseSlot = Fill2DTile(-16.0, 0.0, 2.0);
    const int32 FineSlot = Fill2DTile(+8.0, +8.0, 1.0);
    for (int32 YPost = 0; YPost <= 8; ++YPost)
    {
        const float WorldY = YPost * 2.0f; // shared posts in [0, 16]
        float WC[FSCTerrainLayerAtlas::MaxLayers], WF[FSCTerrainLayerAtlas::MaxLayers];
        float SnowC = 0, SnowF = 0;
        TestTrue(TEXT("sample coarse"), Atlas.SampleCell(CoarseSlot, +16.0f, WorldY, 2.0f, Quads, WC, SnowC));
        TestTrue(TEXT("sample fine"), Atlas.SampleCell(FineSlot, -8.0f, WorldY - 8.0f, 1.0f, Quads, WF, SnowF));
        for (int32 L = 0; L < FSCTerrainLayerAtlas::MaxLayers; ++L)
            if (FMath::Abs(WC[L] - WF[L]) > 1e-5f)
                AddError(FString::Printf(TEXT("2:1 LOD edge mismatch at post y=%.1f layer=%d: %.5f vs %.5f"), WorldY, L, WC[L], WF[L]));
        if (FMath::Abs(SnowC - SnowF) > 1e-5f)
            AddError(FString::Printf(TEXT("2:1 LOD snow mismatch at post y=%.1f"), WorldY));
    }

    // 3. Across a cube-face edge: use SCPlanetLattice::StepNode from Face 0's rightmost tile onto the neighbouring face.
    auto FillFaceTile = [&](const FSCPlanetNode& Node) -> int32 {
        const int32 Slot = Atlas.Acquire();
        double U0 = 0, U1 = 0, V0 = 0, V1 = 0;
        SCPlanetLattice::NodeUVBounds(Node, U0, U1, V0, V1);
        TArray<FSCTerrainPostLayers> Posts;
        Posts.SetNumUninitialized(PostSide * PostSide);
        for (int32 Y = 0; Y < PostSide; ++Y)
            for (int32 X = 0; X < PostSide; ++X)
            {
                const double U = U0 + (double(X) / double(Quads)) * (U1 - U0);
                const double V = V0 + (double(Y) / double(Quads)) * (V1 - V0);
                Posts[Y * PostSide + X] = Eval5Layer3D(SCPlanetLattice::DirectionUV(Node.Face, U, V));
            }
        TestTrue(TEXT("upload cube-face tile"), Atlas.UploadPosts(Slot, Posts));
        return Slot;
    };

    const FSCPlanetNode FaceNodeA{0, 2, 3, 2};
    const FSCPlanetNode FaceNodeB = SCPlanetLattice::StepNode(FaceNodeA, 1, 0);
    TestTrue(TEXT("stepped across a cube edge onto another face"), FaceNodeB.Face != FaceNodeA.Face);
    const int32 FaceASlot = FillFaceTile(FaceNodeA);
    const int32 FaceBSlot = FillFaceTile(FaceNodeB);

    double AU0, AU1, AV0, AV1, BU0, BU1, BV0, BV1;
    SCPlanetLattice::NodeUVBounds(FaceNodeA, AU0, AU1, AV0, AV1);
    SCPlanetLattice::NodeUVBounds(FaceNodeB, BU0, BU1, BV0, BV1);
    // Find which edge of B matches A's east edge (U = AU1, V = AV0 -> AV1).
    const FVector AStart = SCPlanetLattice::DirectionUV(FaceNodeA.Face, AU1, AV0);
    const FVector AEnd = SCPlanetLattice::DirectionUV(FaceNodeA.Face, AU1, AV1);
    auto BCoord = [&](const FVector& Target, float& OutLocalU, float& OutLocalV) -> bool {
        const double Corners[4][2] = {{BU0, BV0}, {BU1, BV0}, {BU1, BV1}, {BU0, BV1}};
        const float Locals[4][2] = {{-8.f, -8.f}, {+8.f, -8.f}, {+8.f, +8.f}, {-8.f, +8.f}};
        for (int32 C = 0; C < 4; ++C)
            if (SCPlanetLattice::DirectionUV(FaceNodeB.Face, Corners[C][0], Corners[C][1]).Equals(Target, 1e-6))
            {
                OutLocalU = Locals[C][0]; OutLocalV = Locals[C][1];
                return true;
            }
        return false;
    };
    float BStartU = 0, BStartV = 0, BEndU = 0, BEndV = 0;
    TestTrue(TEXT("shared cube edge start matches"), BCoord(AStart, BStartU, BStartV));
    TestTrue(TEXT("shared cube edge end matches"), BCoord(AEnd, BEndU, BEndV));

    // Compare weights at 33 points along the shared cube edge (posts and mid-cell).
    for (int32 S = 0; S <= 32; ++S)
    {
        const float T = float(S) / 32.0f;
        const float LocalVA = -8.0f + 16.0f * T;
        const float LocalUB = FMath::Lerp(BStartU, BEndU, T);
        const float LocalVB = FMath::Lerp(BStartV, BEndV, T);
        float W0[FSCTerrainLayerAtlas::MaxLayers], W2[FSCTerrainLayerAtlas::MaxLayers];
        float Snow0 = 0, Snow2 = 0;
        TestTrue(TEXT("sample face A"), Atlas.SampleCell(FaceASlot, +8.0f, LocalVA, 1.0f, Quads, W0, Snow0));
        TestTrue(TEXT("sample face B"), Atlas.SampleCell(FaceBSlot, LocalUB, LocalVB, 1.0f, Quads, W2, Snow2));
        for (int32 L = 0; L < FSCTerrainLayerAtlas::MaxLayers; ++L)
            if (FMath::Abs(W0[L] - W2[L]) > 1e-5f)
                AddError(FString::Printf(TEXT("cube-edge mismatch at t=%.3f layer=%d: %.5f vs %.5f"), T, L, W0[L], W2[L]));
        if (FMath::Abs(Snow0 - Snow2) > 1e-5f)
            AddError(FString::Printf(TEXT("cube-edge snow mismatch at t=%.3f"), T));
    }

    return !HasAnyErrors();
}
#endif
