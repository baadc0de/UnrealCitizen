// sc.RuntimeMesh.Test (WP-U7): builds meshes with Nanite, ray tracing and collision, on request cards and a distance
// field, in a running game, puts them into the level and logs what each cost. Development games only; nothing runs until it is typed.
#include "CoreMinimal.h"

#if SC_WITH_MESH_BUILDER
#include "Algo/Count.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/MpscQueue.h"
#include "Containers/Ticker.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "DynamicRHI.h"
#include "PrimitiveSceneProxy.h"
#include "RenderTimer.h"
#include "RenderingThread.h"
#include "SCRuntimeMesh.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCRuntimeMesh, Log, All);

namespace
{
const FName TestTag(TEXT("SCRuntimeMeshTest"));
constexpr int32 TileQuads = 64;
constexpr float QuadCm = 100.0f;
constexpr float TileCm = TileQuads * QuadCm;
constexpr double AboveTheLevel = 100000.0; // cm: clear of whatever the level has at its origin
// Has the usage flag "Nanite" (a cooked material without it is not drawn as Nanite) and a colour.
const TCHAR* const TintedMaterial = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

// Relief in cm over world position: hills with finer bumps on them.
float Height(float X, float Y)
{
    const auto Noise = [X, Y](float Period) { return FMath::PerlinNoise2D(FVector2D(X + 1234.5f, Y - 987.6f) / Period); };
    return 1500.0f * Noise(9000.0f) + 350.0f * Noise(1700.0f) + 60.0f * Noise(370.0f);
}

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

FSCRuntimeMeshSource TerrainTile(int32 TileX, int32 TileY)
{
    FSCRuntimeMeshSource Out;
    Out.Name = FString::Printf(TEXT("Tile_%d_%d"), TileX, TileY);
    Out.Vertices.Empty(FMath::Square(TileQuads + 1), 1);
    const float BaseX = TileX * TileCm, BaseY = TileY * TileCm;
    for (int32 J = 0; J <= TileQuads; ++J)
        for (int32 I = 0; I <= TileQuads; ++I)
        {
            const float X = I * QuadCm, Y = J * QuadCm, WX = BaseX + X, WY = BaseY + Y;
            // From the height function, not from the triangles: neighbouring tiles agree along their edge.
            const FVector3f AlongX(2 * QuadCm, 0, Height(WX + QuadCm, WY) - Height(WX - QuadCm, WY));
            const FVector3f AlongY(0, 2 * QuadCm, Height(WX, WY + QuadCm) - Height(WX, WY - QuadCm));
            AddVertex(Out.Vertices, {X, Y, Height(WX, WY)}, AlongX, (AlongX ^ AlongY).GetSafeNormal(), {WX / 400.0f, WY / 400.0f});
        }
    constexpr uint32 Row = TileQuads + 1;
    for (uint32 J = 0; J < TileQuads; ++J)
        for (uint32 I = 0; I < TileQuads; ++I) AddQuad(Out.Indices, J * Row + I, J * Row + I + 1, (J + 1) * Row + I, (J + 1) * Row + I + 1);
    Out.Sections.Add({0, 0, uint32(Out.Indices.Num() / 3), false});
    return Out;
}

// A ribbed ring of 320 x 160 quads (102,400 triangles) in `SectionCount` sections.
FSCRuntimeMeshSource Ring(int32 SectionCount)
{
    constexpr int32 Around = 320, Tube = 160;
    FSCRuntimeMeshSource Out;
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
        return FString::Printf(TEXT(" %s_ms=%.1f/%.1f/%.1f"), Name, Ms[Ms.Num() / 2], Ms[Ms.Num() * 99 / 100], Ms.Last());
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
    struct FJob
    {
        TFunction<FSCRuntimeMeshSource()> Make;
        FTransform Place;
        int32 Materials = 1;
    };

    FTest(UWorld& InWorld, FString InTitle, UMaterialInterface* InMaterial, double InBudgetMs, int32 InWorkers, int32 InFramesBefore, const FSCRuntimeMeshOptions& InOptions)
        : World(&InWorld), Title(MoveTemp(InTitle)), Material(InMaterial), BudgetMs(InBudgetMs), Workers(InWorkers), FramesBefore(InFramesBefore)
    {
        Work->Options = InOptions;
    }
    // Dropped by the ticker: at the end, after `clear`, when the world has gone and when the game exits.
    ~FTest() { Stop(); }

    // The workers end at their next step, and what they have finished goes with the queue.
    void Stop() { Work->Cancel.Cancel(); }
    bool IsIn(const UWorld* Other) const { return World == Other; }

    void Start(TArray<FJob>&& InJobs)
    {
        Work->Jobs = MoveTemp(InJobs);
        FTSTicker::GetCoreTicker().AddTicker(TEXT("SCRuntimeMeshTest"), 0.0f, [Self = AsShared()](float) { return Self->Tick(); });
    }

private:
    struct FBuilt
    {
        int32 Job = 0;
        FString Name, Error;
        TUniquePtr<FSCRuntimeMeshData> Data;
    };
    // What the workers share with the test, which may go before the last of them: nothing here belongs to the game thread.
    struct FWork
    {
        TArray<FJob> Jobs;
        FSCRuntimeMeshOptions Options;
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

    bool Tick()
    {
        if (!World.IsValid() || World->bIsTearingDown || (Work->Cancel.IsCancelled() && !bRefused)) return false;
        // The frame rate before the work, to hold the work's frames against.
        if (!bLaunched)
        {
            Before.Sample();
            if (Before.Frame.Num() < FramesBefore) return true;
            Launch();
            return true;
        }
        During.Sample();
        const double FrameStart = FPlatformTime::Seconds();
        TUniquePtr<FBuilt> Built;
        while ((FPlatformTime::Seconds() - FrameStart) * 1000.0 < BudgetMs && !bRefused && Work->Queue.Dequeue(Built)) Place(*Built);
        WorstTickMs = FMath::Max(WorstTickMs, (FPlatformTime::Seconds() - FrameStart) * 1000.0);
        if (Finished < Work->Jobs.Num() && !bRefused) return true;
        if (DoneSeconds == 0) DoneSeconds = FPlatformTime::Seconds() - Work->StartSeconds;
        if (++FramesAfter < 60) return true; // the scene proxies exist and the last frames' cost is in
        Report();
        return false;
    }

    void Launch()
    {
        bLaunched = true;
        Work->StartSeconds = FPlatformTime::Seconds();
        for (int32 Worker = 0; Worker < FMath::Min(Workers, Work->Jobs.Num()); ++Worker)
            SCRuntimeMesh::Launch([Work = Work] {
                while (!Work->Cancel.IsCancelled())
                {
                    const int32 I = Work->NextJob++;
                    if (I >= Work->Jobs.Num()) return;
                    auto Source = Work->Jobs[I].Make();
                    auto Built = MakeUnique<FBuilt>();
                    Built->Job = I;
                    Built->Name = Source.Name;
                    Built->Data = SCRuntimeMesh::Build(MoveTemp(Source), Work->Options, Built->Error, &Work->Cancel);
                    Work->WorkersDone = FPlatformTime::Seconds() - Work->StartSeconds;
                    Work->Queue.Enqueue(MoveTemp(Built));
                }
            });
    }

    void Place(FBuilt& Built)
    {
        ++Finished;
        if (!Built.Data)
        {
            ++Failed;
            UE_LOG(LogSCRuntimeMesh, Error, TEXT("RUNTIME_MESH name=%s failed: %s"), *Built.Name, *Built.Error);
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
        TArray<UMaterialInterface*> Materials;
        for (int32 I = 0; I < Work->Jobs[Built.Job].Materials; ++I) Materials.Add(SectionMaterial(I));
        Mark(-1);
        UStaticMesh* Mesh = SCRuntimeMesh::Install(*Built.Data, Actor.Get(), Materials, Built.Error);
        Mark(1);
        if (!Mesh)
        {
            // The log has the reason. The rest would be built for nothing.
            ++Failed;
            bRefused = true;
            Stop();
            return;
        }
        const double PlaceStart = FPlatformTime::Seconds();
        auto* Component = NewObject<UStaticMeshComponent>(Actor.Get());
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetStaticMesh(Mesh);
        Component->SetWorldTransform(Work->Jobs[Built.Job].Place);
        Component->SetCollisionProfileName(TEXT("BlockAll"));
        Component->RegisterComponent();
        const double PlaceMs = (FPlatformTime::Seconds() - PlaceStart) * 1000.0;
        Components.Add(Component);

        const auto& S = Built.Data->Stats;
        Threads.Add(S.BuildThread);
        const int64 Bytes = S.NaniteBytes + S.DistanceFieldBytes + S.FallbackBytes;
        UE_LOG(LogSCRuntimeMesh, Display,
            TEXT("RUNTIME_MESH name=%s triangles=%d fallback_triangles=%d clusters=%d pages=%d cards=%d | nanite_ms=%.2f distance_field_ms=%.2f cards_ms=%.2f ")
            TEXT("fallback_ms=%.2f collision_ms=%.2f thread=%u game_thread_build=%d | nanite_bytes=%lld distance_field_bytes=%lld fallback_bytes=%lld | ")
            TEXT("install_ms=%.3f place_ms=%.3f"),
            *Built.Name, S.Triangles, S.FallbackTriangles, S.Clusters, S.Pages, S.Cards, S.NaniteMs, S.DistanceFieldMs, S.CardsMs, S.FallbackMs,
            S.CollisionMs, S.BuildThread, S.bBuiltOnGameThread, S.NaniteBytes, S.DistanceFieldBytes, S.FallbackBytes, S.InstallMs, PlaceMs);
        Sum.Triangles += S.Triangles;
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
        UE_LOG(LogSCRuntimeMesh, Display,
            TEXT("RUNTIME_MESH_DONE test=%s meshes=%d failed=%d refused=%d pages_in_use=%u triangles=%d workers=%d worker_wall_s=%.2f all_placed_s=%.2f | mean per mesh: nanite_ms=%.2f ")
            TEXT("distance_field_ms=%.2f cards_ms=%.2f fallback_ms=%.2f collision_ms=%.2f cards=%.1f bytes=%lld | game thread: mean_ms=%.3f worst_mesh_ms=%.3f ")
            TEXT("worst_tick_ms=%.2f render_thread_ms=%.3f"),
            *Title, Components.Num(), Failed, bRefused, SCRuntimeMesh::UsedPages(), Sum.Triangles, Threads.Num(), Work->WorkersDone.load(), DoneSeconds, Sum.NaniteMs / N, Sum.DistanceFieldMs / N,
            Sum.CardsMs / N, Sum.FallbackMs / N, Sum.CollisionMs / N, double(Sum.Cards) / N, TotalBytes / N, Sum.InstallMs / N, WorstInstallMs, WorstTickMs,
            RenderTimes->Microseconds.load() / 1000.0 / N);
        UE_LOG(LogSCRuntimeMesh, Display, TEXT("RUNTIME_MESH_FRAMES test=%s before: %s | during: %s"), *Title, *Before.Describe(), *During.Describe());
        UE_LOG(LogSCRuntimeMesh, Display, TEXT("RUNTIME_MESH_DRAWN test=%s scene_proxies=%d nanite_proxies=%d complex_trace_hits=%d/%d"), *Title, Proxies, NaniteProxies,
            Hits, Components.Num());
    }

    TWeakObjectPtr<UWorld> World;
    FString Title;
    TStrongObjectPtr<UMaterialInterface> Material;
    TArray<TStrongObjectPtr<UMaterialInterface>> Tinted;
    double BudgetMs;
    int32 Workers, FramesBefore;
    TSharedRef<FWork> Work = MakeShared<FWork>();
    TWeakObjectPtr<AActor> Actor;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Components;
    TSharedRef<FRenderTimes> RenderTimes = MakeShared<FRenderTimes>();
    TSet<uint32> Threads;
    FFrameTimes Before, During;
    FSCRuntimeMeshStats Sum;
    double DoneSeconds = 0, WorstTickMs = 0, WorstInstallMs = 0;
    int64 TotalBytes = 0;
    int32 Finished = 0, Failed = 0, FramesAfter = 0;
    bool bLaunched = false, bRefused = false;
};

TArray<TWeakPtr<FTest>> GTests; // the ones that may still run

// A sun, a sky and its light, for a level that has none. `clear` leaves them.
void AddSun(UWorld& World, float Lux)
{
    auto* Actor = World.SpawnActor<AActor>();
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
}

void RunTest(const TArray<FString>& Args, UWorld* World)
{
    const FString Line = FString::Join(Args, TEXT(" "));
    const FString Kind = Args.IsEmpty() ? FString() : Args[0];
    int32 Count = Kind == TEXT("tiles") ? 500 : 1, Sections = 6, Workers = 1000, FramesBefore = 120;
    float BudgetMs = 2.0f, Lux = 2500.0f;
    FString MaterialPath = TintedMaterial;
    FSCRuntimeMeshOptions Options;
    FParse::Value(*Line, TEXT("count="), Count);
    FParse::Value(*Line, TEXT("sections="), Sections);
    FParse::Value(*Line, TEXT("budget_ms="), BudgetMs);
    FParse::Value(*Line, TEXT("workers="), Workers);
    FParse::Value(*Line, TEXT("before="), FramesBefore);
    FParse::Value(*Line, TEXT("lux="), Lux);
    FParse::Value(*Line, TEXT("fallback="), Options.FallbackPercent);
    FParse::Value(*Line, TEXT("field="), Options.DistanceFieldVoxels);
    FParse::Bool(*Line, TEXT("cards="), Options.bCards);
    FParse::Value(*Line, TEXT("material="), MaterialPath);
    if (!World || (Kind != TEXT("tile") && Kind != TEXT("tiles") && Kind != TEXT("ring") && Kind != TEXT("sun") && Kind != TEXT("clear")))
    {
        UE_LOG(LogSCRuntimeMesh, Display, TEXT("sc.RuntimeMesh.Test tile|tiles|ring|sun|clear [count=] [sections=] [budget_ms=] [workers=] [before=] [lux=] [fallback=0..1] [field=0..126] [cards=0|1] [material=]"));
        return;
    }
    if (Kind == TEXT("clear"))
    {
        // First the ones that still run: they would place more.
        int32 Stopped = 0, Removed = 0;
        for (const auto& Weak : GTests)
            if (const auto Test = Weak.Pin(); Test && Test->IsIn(World))
            {
                Test->Stop();
                ++Stopped;
            }
        for (TActorIterator<AActor> It(World); It; ++It)
            if (It->ActorHasTag(TestTag)) Removed += It->Destroy();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        UE_LOG(LogSCRuntimeMesh, Display, TEXT("RUNTIME_MESH_CLEARED tests=%d stopped=%d pages_in_use=%u"), Removed, Stopped, SCRuntimeMesh::UsedPages());
        return;
    }
    if (Kind == TEXT("sun"))
    {
        AddSun(*World, Lux);
        return;
    }
    UMaterialInterface* Material = MaterialPath.IsEmpty() ? nullptr : LoadObject<UMaterialInterface>(nullptr, *MaterialPath);

    Workers = FMath::Max(1, Workers);
    TArray<FTest::FJob> Jobs;
    if (Kind == TEXT("ring"))
        for (int32 I = 0; I < FMath::Clamp(Count, 1, 1000); ++I)
            Jobs.Add({[Sections] { return Ring(FMath::Clamp(Sections, 1, 64)); }, FTransform(FVector(0, I * 1200.0, AboveTheLevel + 2500.0)), FMath::Clamp(Sections, 1, 64)});
    else
    {
        // A square patch around the origin.
        Count = FMath::Clamp(Count, 1, 4096);
        const int32 Side = FMath::CeilToInt(FMath::Sqrt(float(Count)));
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 X = I % Side - Side / 2, Y = I / Side - Side / 2;
            Jobs.Add({[X, Y] { return TerrainTile(X, Y); }, FTransform(FVector(X * TileCm, Y * TileCm, AboveTheLevel)), 1});
        }
    }
    const auto Test = MakeShared<FTest>(*World, Kind, Material, BudgetMs, Workers, FramesBefore, Options);
    GTests.RemoveAll([](const TWeakPtr<FTest>& Weak) { return !Weak.IsValid(); });
    GTests.Add(Test);
    Test->Start(MoveTemp(Jobs));
}

FAutoConsoleCommandWithWorldAndArgs GRuntimeMeshTest(TEXT("sc.RuntimeMesh.Test"),
    TEXT("sc.RuntimeMesh.Test tile|tiles|ring|sun|clear [count=] [sections=] [budget_ms=] [workers=] [before=] [lux=] [fallback=0..1] [field=0..126] [cards=0|1] [material=]: builds Nanite meshes in the running game and logs their cost (WP-U7)."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunTest));
} // namespace
#endif
