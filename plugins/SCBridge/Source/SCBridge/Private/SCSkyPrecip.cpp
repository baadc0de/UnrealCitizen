// FSCSkyPrecip: camera-wrapped rain field, surface splashes and flight-speed streaks (WP-Y6 PR 3a).
#include "SCSkyPrecip.h"
#include "Components.h"
#include "SCSky.h"
#include "SCVehicle.h"
#include "SCViewerSettings.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "StaticMeshResources.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCSkyPrecip, Log, All);

namespace
{
TOptional<float> GRainOverride;
TArray<FSCSkyPrecip*> GActivePrecips;

TAutoConsoleVariable<int32> CVarRainDrops(
    TEXT("sc.Weather.RainDrops"), -1,
    TEXT("Override precipitation drop count (-1 = quality setting in WeatherPrecipCounts, 0..32768 = explicit count)."),
    ECVF_Default);

int32 EffectiveEffectsQuality()
{
    const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.EffectsQuality"));
    return Var ? FMath::Clamp(Var->GetInt(), 0, 4) : 3;
}

FAutoConsoleCommand GRainCmd(
    TEXT("sc.Weather.Rain"),
    TEXT("sc.Weather.Rain [0..1|-1|auto]: show or override falling rain amount in Outdoors (-1/auto = from weather)."),
    FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) {
        if (Args.IsValidIndex(0))
        {
            const FString& Arg = Args[0];
            if (Arg.Equals(TEXT("auto"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("off"), ESearchCase::IgnoreCase) ||
                Arg.Equals(TEXT("reset"), ESearchCase::IgnoreCase) || FCString::Atof(*Arg) < 0.f)
                FSCSkyPrecip::SetRainOverride({});
            else
                FSCSkyPrecip::SetRainOverride(FMath::Clamp(FCString::Atof(*Arg), 0.f, 1.f));
        }
        const float Effective = FSCSkyPrecip::GetReportedRainAmount();
        const FString OverrideStr = GRainOverride.IsSet() ? FString::Printf(TEXT("%.3f"), *GRainOverride) : TEXT("auto");
        const int32 Drops = GActivePrecips.IsEmpty() ? 0 : GActivePrecips.Last()->GetDropCount();
        UE_LOGF(LogSCSkyPrecip, Display, "WEATHER_RAIN rain=%.3f override=%ls drops=%d effects_quality=%d",
                Effective, *OverrideStr, Drops, EffectiveEffectsQuality());
    }));

// R3 plastic-constant low-discrepancy sequence: uniform 3D distribution with no grid lines or clumps.
FVector3f QuasiSeed3(int32 Index)
{
    const double N = double(Index + 1);
    const double X = FMath::Frac(0.5 + N * 0.8191725133961644);
    const double Y = FMath::Frac(0.5 + N * 0.6710436067037893);
    const double Z = FMath::Frac(0.5 + N * 0.5497004779019703);
    return FVector3f(float(X), float(Y), float(Z));
}

// Pure Runtime single-draw-call procedural quad mesh (mirrors SCMeshBuild's FStaticMeshRenderData setup; no WITH_EDITOR required).
UStaticMesh* BuildPrecipQuadMesh(UObject* Outer, int32 QuadCount, const FVector& BoundsHalfExtentCm, UMaterialInterface* Material)
{
    if (!Outer || QuadCount <= 0) return nullptr;
    auto* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
    Mesh->bAllowCPUAccess = false;
    Mesh->SetStaticMaterials({FStaticMaterial(Material)});
    Mesh->GetStaticMaterials()[0].UVChannelData = FMeshUVChannelInfo(1.f);

    const int32 NumVerts = QuadCount * 4;
    const int32 NumIndices = QuadCount * 6;
    FMeshBuildVertexData Data;
    Data.Position.SetNumUninitialized(NumVerts);
    Data.TangentX.SetNumUninitialized(NumVerts);
    Data.TangentY.SetNumUninitialized(NumVerts);
    Data.TangentZ.SetNumUninitialized(NumVerts);
    Data.UVs.SetNum(3);
    for (int32 Ch = 0; Ch < 3; ++Ch) Data.UVs[Ch].SetNumUninitialized(NumVerts);

    TArray<uint32> Indices;
    Indices.SetNumUninitialized(NumIndices);

    static const FVector2f Corners[4] = {
        FVector2f(0.f, 0.f), FVector2f(1.f, 0.f), FVector2f(1.f, 1.f), FVector2f(0.f, 1.f),
    };
    for (int32 Q = 0; Q < QuadCount; ++Q)
    {
        const FVector3f Seed = QuasiSeed3(Q);
        const float Layer = float(FMath::Frac(0.37 + double(Q + 1) * 0.6180339887498949));
        const int32 VBase = Q * 4;
        for (int32 C = 0; C < 4; ++C)
        {
            const int32 V = VBase + C;
            Data.Position[V] = FVector3f::ZeroVector;
            Data.TangentX[V] = FVector3f(1.f, 0.f, 0.f);
            Data.TangentY[V] = FVector3f(0.f, 1.f, 0.f);
            Data.TangentZ[V] = FVector3f(0.f, 0.f, 1.f);
            Data.UVs[0][V] = Corners[C];
            Data.UVs[1][V] = FVector2f(Seed.X, Seed.Y);
            Data.UVs[2][V] = FVector2f(Seed.Z, Layer);
        }
        const int32 IBase = Q * 6;
        Indices[IBase + 0] = uint32(VBase + 0);
        Indices[IBase + 1] = uint32(VBase + 1);
        Indices[IBase + 2] = uint32(VBase + 2);
        Indices[IBase + 3] = uint32(VBase + 0);
        Indices[IBase + 4] = uint32(VBase + 2);
        Indices[IBase + 5] = uint32(VBase + 3);
    }

    auto Render = MakeUnique<FStaticMeshRenderData>();
    Render->AllocateLODResources(1);
    Render->ScreenSize[0].Default = 1.0f;
    FStaticMeshLODResources& LOD = Render->LODResources[0];
    LOD.bBuffersInlined = true;

    const FBox LocalBox(-BoundsHalfExtentCm, BoundsHalfExtentCm);
    Render->Bounds = FBoxSphereBounds(LocalBox);
    LOD.SourceMeshBounds = Render->Bounds;

    const FConstMeshBuildVertexView View = MakeConstMeshBuildVertexView(Data);
    LOD.VertexBuffers.PositionVertexBuffer.Init(View, false);
    FStaticMeshVertexBufferFlags Flags;
    Flags.bNeedsCPUAccess = false;
    LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
    LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis(false);
    LOD.VertexBuffers.StaticMeshVertexBuffer.Init(View, Flags);
    LOD.bHasColorVertexData = false;
    LOD.IndexBuffer.SetIndices(Indices, NumVerts > 65535 ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit);

    FStaticMeshSection& Section = LOD.Sections.AddDefaulted_GetRef();
    Section.MaterialIndex = 0;
    Section.FirstIndex = 0;
    Section.NumTriangles = uint32(QuadCount * 2);
    Section.MinVertexIndex = 0;
    Section.MaxVertexIndex = uint32(NumVerts - 1);
    Section.bEnableCollision = false;
    Section.bCastShadow = false;
    Section.bVisibleInRayTracing = false;
    Section.bAffectDistanceFieldLighting = false;
    Section.bForceOpaque = false;

#if WITH_EDITOR
    FMeshSectionInfo Info(0);
    Info.bEnableCollision = false;
    Info.bCastShadow = false;
    Info.bVisibleInRayTracing = false;
    Info.bAffectDistanceFieldLighting = false;
    Info.bForceOpaque = false;
    Mesh->GetSectionInfoMap().Set(0, 0, Info);
#endif

    Mesh->SetPositiveBoundsExtension(BoundsHalfExtentCm);
    Mesh->SetNegativeBoundsExtension(BoundsHalfExtentCm);
    Mesh->SetRenderData(MoveTemp(Render));
    Mesh->InitResources();
    Mesh->CalculateExtendedBounds();
    return Mesh;
}

void ConfigurePrecipComponent(UStaticMeshComponent* Comp, UStaticMesh* Mesh, UMaterialInterface* Material)
{
    Comp->SetStaticMesh(Mesh);
    Comp->SetMaterial(0, Material);
    Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Comp->SetCanEverAffectNavigation(false);
    Comp->SetCastShadow(false);
    Comp->bCastDynamicShadow = false;
    Comp->bCastStaticShadow = false;
    Comp->bCastContactShadow = false;
    Comp->bAffectDynamicIndirectLighting = false;
    Comp->bAffectIndirectLightingWhileHidden = false;
    Comp->bAffectDistanceFieldLighting = false;
    Comp->bVisibleInRayTracing = false;
    Comp->bVisibleInReflectionCaptures = false;
    Comp->bVisibleInRealTimeSkyCaptures = false;
    Comp->bReceivesDecals = false;
    Comp->bRenderInDepthPass = false;
    Comp->SetMobility(EComponentMobility::Movable);
}

// A doorway contributes only an interior connection. Exterior openings leave rain beyond the room to shelter.
TSet<FString> OpenRooms(const ASCVehicle& Ship, const FString& Occupied)
{
    TArray<TPair<FString, FString>, TInlineAllocator<8>> Links;
    for (int32 Index = 0; Index < Ship.ShipDoors.Num(); ++Index)
    {
        const FBox& Aperture = Ship.ShipDoors[Index].Aperture;
        if (!Aperture.IsValid || !Ship.IsDoorOpen(Index)) continue;
        const FVector Extent = Aperture.GetExtent();
        int32 Axis = Extent.Y < Extent.X ? 1 : 0;
        if (Extent.Z < Extent[Axis]) Axis = 2;
        const FVector Centre = Aperture.GetCenter();
        for (double Gap : {10.0, 25.0, 50.0})
        {
            FVector Offset = FVector::ZeroVector;
            Offset[Axis] = Extent[Axis] + Gap;
            FString A = Ship.LightRoomAt(Ship.GetActorTransform().TransformPosition(Centre + Offset));
            FString B = Ship.LightRoomAt(Ship.GetActorTransform().TransformPosition(Centre - Offset));
            if (A.IsEmpty() || B.IsEmpty() || A == B) continue;
            Links.Emplace(MoveTemp(A), MoveTemp(B));
            break;
        }
    }
    TSet<FString> Rooms{Occupied};
    int32 PreviousCount;
    do
    {
        PreviousCount = Rooms.Num();
        for (const auto& Link : Links)
        {
            if (Rooms.Contains(Link.Key)) Rooms.Add(Link.Value);
            else if (Rooms.Contains(Link.Value)) Rooms.Add(Link.Key);
        }
    } while (Rooms.Num() != PreviousCount);
    return Rooms;
}

FLinearColor AffineRow(const FMatrix& Transform, int32 Axis, const FVector& Origin)
{
    const FVector Normal = Transform.GetColumn(Axis);
    return FLinearColor(Normal.X, Normal.Y, Normal.Z, Origin[Axis]);
}

// A segment has three affine rows, its bounds, then its native polygon or triangle vertices in metres.
int32 RoomGeometry(const ASCVehicle& Ship, const TSet<FString>& Rooms, TArray<FLinearColor>& Geometry)
{
    int32 Segments = 0;
    const FMatrix ShipMetresToWorld = FScaleMatrix(100.0) * Ship.GetActorTransform().ToMatrixWithScale();
    for (const FSCLightArea& Area : Ship.LightAreas)
    {
        const USceneComponent* Anchor = Area.Anchor.Get();
        if (!Anchor) continue;
        const FMatrix ToContainer = ShipMetresToWorld * Anchor->GetComponentTransform().ToInverseMatrixWithScale() * Area.AnchorToContainer;
        for (const FSCRoomVolume& Room : Area.Volumes)
        {
            if (!Rooms.Contains(Room.Room)) continue;
            const FBox Bounds = Room.SegmentBounds();
            if (!Bounds.IsValid) continue;
            const FMatrix ToSegment = ToContainer * Room.FromContainer;
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                FLinearColor Row = AffineRow(ToSegment, Axis, ToSegment.GetOrigin());
                // Remove numerical pose noise without moving a room edge by a visible distance.
                for (int32 I = 0; I < 4; ++I) Row.Component(I) = FMath::RoundToFloat(Row.Component(I) * 100000.f) * 0.00001f;
                Geometry.Add(Row);
            }
            Geometry.Emplace(Bounds.Min.X, Bounds.Min.Y, Bounds.Min.Z, int32(Room.Shape));
            Geometry.Emplace(Bounds.Max.X, Bounds.Max.Y, Bounds.Max.Z, Room.Points.Num());
            for (const FVector& Point : Room.Points) Geometry.Emplace(Point.X, Point.Y, Point.Z, 0.f);
            ++Segments;
        }
    }
    return Segments;
}

UTexture2D* UploadRoomGeometry(TArray<FLinearColor> Geometry)
{
    constexpr int32 Width = 256; // The material uses the same row stride.
    const int32 Rows = FMath::DivideAndRoundUp(Geometry.Num(), Width);
    Geometry.SetNumZeroed(Rows * Width);
    UTexture2D* Texture = UTexture2D::CreateTransient(Width, Rows, PF_A32B32G32R32F);
    if (!Texture) return nullptr;
    auto& Bulk = Texture->GetPlatformData()->Mips[0].BulkData;
    FMemory::Memcpy(Bulk.Lock(LOCK_READ_WRITE), Geometry.GetData(), Geometry.Num() * sizeof(FLinearColor));
    Bulk.Unlock();
    Texture->SRGB = false;
    Texture->UpdateResource();
    return Texture;
}
} // namespace

void FSCSkyPrecip::SetRainOverride(TOptional<float> Value)
{
    GRainOverride = Value.IsSet() ? TOptional<float>(FMath::Clamp(*Value, 0.f, 1.f)) : TOptional<float>();
    for (FSCSkyPrecip* P : GActivePrecips)
        if (P && P->Installed.IsValid()) P->SyncState(*P->Installed);
    // Refresh active sky shelters so sc.Weather.Rain 1 in Clear weather captures the shelter height map too.
    FSCSkyShelter::RefreshAll();
}

TOptional<float> FSCSkyPrecip::GetRainOverride()
{
    return GRainOverride;
}

float FSCSkyPrecip::GetReportedRainAmount()
{
    return GActivePrecips.IsEmpty() ? 0.f : GActivePrecips.Last()->GetEffectiveRainAmount();
}

float FSCSkyPrecip::GetEffectiveRainAmount() const
{
    if (!bSkyOn || WeatherState.bLow || GetEffectiveSnowIntensity() > 0.001f) return 0.f;
    return FMath::Clamp(GRainOverride.IsSet() ? *GRainOverride : WeatherState.RainIntensity, 0.f, 1.f);
}

float FSCSkyPrecip::GetEffectiveSnowIntensity() const
{
    return bSkyOn && !WeatherState.bLow ? FMath::Clamp(WeatherState.SnowIntensity, 0.f, 1.f) : 0.f;
}

int32 FSCSkyPrecip::ResolveDropCount(int32 EffectsQuality, bool bLow)
{
    if (bLow) return 0;
    const int32 CVarCount = CVarRainDrops.GetValueOnGameThread();
    if (CVarCount >= 0) return FMath::Clamp(CVarCount, 0, 32768);
    const int32 Q = FMath::Clamp(EffectsQuality, 0, 4);
    const USCViewerSettings* Settings = USCViewerSettings::Get();
    if (Settings && Settings->WeatherPrecipCounts.IsValidIndex(Q))
        return FMath::Clamp(Settings->WeatherPrecipCounts[Q], 0, 32768);
    static constexpr int32 Fallback[5] = {0, 5000, 9000, 16000, 20000};
    return Fallback[Q];
}

int32 FSCSkyPrecip::ResolveSplashCount(int32 DropCount)
{
    return DropCount > 0 ? FMath::Clamp(DropCount / 6, 150, 3200) : 0;
}

FVector FSCSkyPrecip::MaxFieldHalfExtentCm()
{
    // Outer shell half-extent (1638.4, 1638.4, 1024) plus flight streak and culling margin.
    return FVector(2200.0, 2200.0, 1500.0);
}

FVector FSCSkyPrecip::WrapDropWorldPosition(const FVector& Seed01, const FVector& BoxSizeCm, const FVector& VelBasisCmS,
                                            double WeatherTime, const FVector& CameraPosCm, const FVector& Right,
                                            const FVector& Forward, const FVector& Up)
{
    const FVector CamB(CameraPosCm | Right, CameraPosCm | Forward, CameraPosCm | Up);
    const FVector BaseB = Seed01 * BoxSizeCm + VelBasisCmS * WeatherTime;
    auto WrapAxis = [](double Base, double Cam, double B) {
        const double U = (Base - Cam) / B + 0.5;
        return (U - FMath::FloorToDouble(U)) * B - 0.5 * B;
    };
    const FVector LocalB(WrapAxis(BaseB.X, CamB.X, BoxSizeCm.X),
                         WrapAxis(BaseB.Y, CamB.Y, BoxSizeCm.Y),
                         WrapAxis(BaseB.Z, CamB.Z, BoxSizeCm.Z));
    return CameraPosCm + Right * LocalB.X + Forward * LocalB.Y + Up * LocalB.Z;
}

void FSCSkyPrecip::ComputeFlightStreak(float SpeedMS, float BaseLengthCm, float& OutFlightBlend, float& OutStreakLengthCm, bool bSnow)
{
    const float S = FMath::Max(0.f, SpeedMS);
    OutFlightBlend = FMath::SmoothStep(FlightFadeStartMS, FlightFadeEndMS, S);
    const float LenFlight = bSnow ? FMath::Clamp(S * 0.52f, BaseLengthCm, 115.f)
                                  : FMath::Clamp(S * 1.05f, BaseLengthCm, FMath::Max(BaseLengthCm, MaxFlightStreakCm));
    OutStreakLengthCm = FMath::Lerp(BaseLengthCm, LenFlight, OutFlightBlend);
}

void FSCSkyPrecip::Apply(UWorld& World, const FSCSkyState& State, const FSCSkyShelter* InShelter)
{
    if (Installed.Get() != &World) Remove();
    Installed = &World;
    Shelter = InShelter;
    GActivePrecips.AddUnique(this);
    bSkyOn = State.bOn;
    SnowGroundZ = -100.0 * State.AltitudeM;
    WeatherState = State.Weather;
    SyncState(World);
}

void FSCSkyPrecip::UpdateWeather(UWorld& World, const FSCSkyWeatherState& Weather)
{
    if (Installed.Get() != &World) return;
    WeatherState = Weather;
    SyncState(World);
}

void FSCSkyPrecip::SyncState(UWorld& World)
{
    const float Rain = GetEffectiveRainAmount();
    const float Snow = GetEffectiveSnowIntensity();
    const bool bSnow = Snow > 0.001f;
    const float Amount = bSnow ? Snow : Rain;
    const int32 WantedDrops = Amount > 0.001f ? ResolveDropCount(EffectiveEffectsQuality(), WeatherState.bLow) : 0;
    const int32 WantedSplashes = bSnow ? 0 : ResolveSplashCount(WantedDrops);
    if (WantedDrops <= 0)
    {
        DestroyActors();
        return;
    }
    Style = bSnow ? FSCSkyPrecipStyle::Snow() : FSCSkyPrecipStyle::Rain();
    EnsureActors(World, WantedDrops, WantedSplashes);
    ApplyStyleToMaterials(Amount);
    SyncSnowVeil(Snow > 0.95f);
    if (bHasView) PlaceField(LastCameraPos);
    PushCameraVelocity(World);
}

void FSCSkyPrecip::EnsureActors(UWorld& World, int32 DropCount, int32 SplashCount)
{
    if (PrecipActor.IsValid() && ActiveDropCount == DropCount && ActiveSplashCount == SplashCount) return;
    DestroyActors();

    UMaterialInterface* PrecipMat = LoadObject<UMaterialInterface>(nullptr, PrecipMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UMaterialInterface* SplashMat = SplashCount > 0
        ? LoadObject<UMaterialInterface>(nullptr, SplashMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;

    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.OverrideLevel = World.PersistentLevel;
    AActor* Actor = World.SpawnActor<AActor>(Params);
    if (!Actor) return;
    PrecipActor = Actor;

    auto* Root = NewObject<USceneComponent>(Actor, TEXT("PrecipRoot"), RF_Transient);
    Root->SetMobility(EComponentMobility::Movable);
    Actor->SetRootComponent(Root);
    Root->RegisterComponent();
    Actor->AddInstanceComponent(Root);
    if (bHasView) Actor->SetActorLocation(LastCameraPos);

    if (PrecipMat && DropCount > 0)
    {
        UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(PrecipMat, Actor);
        UStaticMesh* Mesh = BuildPrecipQuadMesh(Actor, DropCount, MaxFieldHalfExtentCm(), Mid);
        auto* Comp = NewObject<UStaticMeshComponent>(Actor, TEXT("RainField"), RF_Transient);
        ConfigurePrecipComponent(Comp, Mesh, Mid);
        Comp->SetupAttachment(Root);
        Comp->RegisterComponent();
        Actor->AddInstanceComponent(Comp);
        RainComp = Comp;
        RainMesh = Mesh;
        RainMid = Mid;
    }

    if (SplashMat && SplashCount > 0)
    {
        UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(SplashMat, Actor);
        UStaticMesh* Mesh = BuildPrecipQuadMesh(Actor, SplashCount, MaxFieldHalfExtentCm(), Mid);
        auto* Comp = NewObject<UStaticMeshComponent>(Actor, TEXT("RainSplashes"), RF_Transient);
        ConfigurePrecipComponent(Comp, Mesh, Mid);
        Comp->SetupAttachment(Root);
        Comp->RegisterComponent();
        Actor->AddInstanceComponent(Comp);
        SplashComp = Comp;
        SplashMesh = Mesh;
        SplashMid = Mid;
    }

    ActiveDropCount = DropCount;
    ActiveSplashCount = SplashCount;
    UE_LOGF(LogSCSkyPrecip, Display, "PRECIP_CREATED drops=%d splashes=%d", RainComp.IsValid() ? DropCount : 0, SplashComp.IsValid() ? SplashCount : 0);
}

void FSCSkyPrecip::SyncSnowVeil(bool bBlizzard)
{
    if (bBlizzard == SnowVeilComp.IsValid()) return;
    if (!bBlizzard)
    {
        if (UStaticMeshComponent* Veil = SnowVeilComp.Get()) Veil->DestroyComponent();
        SnowVeilComp.Reset();
        return;
    }
    AActor* Actor = PrecipActor.Get();
    if (!Actor) return;
    auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* Fog = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_FogVolume.M_SC_FogVolume"));
    if (!Cube || !Fog) return;

    auto* Veil = NewObject<UStaticMeshComponent>(Actor, NAME_None, RF_Transient);
    auto* Mid = UMaterialInstanceDynamic::Create(Fog, Veil);
    Mid->SetScalarParameterValue(TEXT("SnowVeil"), 1.f);
    ConfigurePrecipComponent(Veil, Cube, Mid);
    Veil->SetupAttachment(Actor->GetRootComponent());
    Veil->SetRelativeScale3D(FVector(340.0, 340.0, 56.0));
    Actor->AddInstanceComponent(Veil);
    Veil->RegisterComponent();
    SnowVeilComp = Veil;
}

void FSCSkyPrecip::PlaceField(const FVector& Position)
{
    if (AActor* Actor = PrecipActor.Get()) Actor->SetActorLocation(Position);
    if (auto* Veil = SnowVeilComp.Get())
        Veil->SetRelativeLocation(FVector(0, 0, SnowGroundZ + 2800.0 - Position.Z));

    UWorld* World = Installed.Get();
    if (!World) return;
    const ASCVehicle* Cabin = nullptr;
    FString Occupied;
    for (TActorIterator<ASCVehicle> It(World); It; ++It)
    {
        if (It->IsHidden()) continue;
        Occupied = It->LightRoomAt(Position);
        if (!Occupied.IsEmpty())
        {
            Cabin = *It;
            break;
        }
    }

    int32 Segments = 0;
    FLinearColor Axes[3] = {};
    if (Cabin)
    {
        TArray<FLinearColor> Geometry;
        Segments = RoomGeometry(*Cabin, OpenRooms(*Cabin, Occupied), Geometry);
        if (Segments && (!CabinTexture.IsValid() || Geometry != CachedRoomGeometry))
        {
            CabinTexture = UploadRoomGeometry(Geometry);
            CachedRoomGeometry = MoveTemp(Geometry);
        }
        const FMatrix ToShip = Cabin->GetActorTransform().ToInverseMatrixWithScale() * FScaleMatrix(0.01);
        const FVector Eye = ToShip.TransformPosition(Position);
        for (int32 Axis = 0; Axis < 3; ++Axis) Axes[Axis] = AffineRow(ToShip, Axis, Eye);
    }
    FLinearColor ShelterAxes[3] = {};
    FLinearColor CapturedUp(0, 0, 0, 0);
    if (const FTransform* CapturedPose = Cabin && Shelter ? Shelter->GetCapturedShipPose(Cabin) : nullptr;
        CapturedPose && !CapturedPose->Equals(Cabin->GetActorTransform(), 0.0001))
    {
        if (RoofShip != Cabin)
        {
            RoofShip = Cabin;
            RoofBounds = Cabin->CalculateComponentsBoundingBoxInLocalSpace(true);
        }
        if (RoofBounds.IsValid)
        {
            const FMatrix ToCapture = FScaleMatrix(100.0) * CapturedPose->ToMatrixWithScale();
            const auto& Basis = Shelter->GetBasis();
            const FVector Offset = ToCapture.GetOrigin() - Basis.Origin;
            const FVector Up = CapturedPose->InverseTransformVector(Basis.Up) * 0.01;
            for (int32 Axis = 0; Axis < 3; ++Axis) ShelterAxes[Axis] = AffineRow(ToCapture, Axis, Offset);
            CapturedUp = FLinearColor(Up.X, Up.Y, Up.Z, 1);
        }
    }

    for (UMaterialInstanceDynamic* Mid : {RainMid.Get(), SplashMid.Get()})
    {
        if (!Mid) continue;
        Mid->SetScalarParameterValue(TEXT("CabinSegments"), CabinTexture.IsValid() ? Segments : 0);
        Mid->SetVectorParameterValue(TEXT("CabinShelterUp"), CapturedUp);
        if (Segments && CabinTexture.IsValid()) Mid->SetTextureParameterValue(TEXT("CabinGeometry"), CabinTexture.Get());
        if (!Cabin) continue;
        Mid->SetVectorParameterValue(TEXT("CabinX"), Axes[0]);
        Mid->SetVectorParameterValue(TEXT("CabinY"), Axes[1]);
        Mid->SetVectorParameterValue(TEXT("CabinZ"), Axes[2]);
        if (CapturedUp.A > 0)
        {
            Mid->SetVectorParameterValue(TEXT("CabinShelterX"), ShelterAxes[0]);
            Mid->SetVectorParameterValue(TEXT("CabinShelterY"), ShelterAxes[1]);
            Mid->SetVectorParameterValue(TEXT("CabinShelterZ"), ShelterAxes[2]);
            Mid->SetVectorParameterValue(TEXT("CabinRoofMin"), FLinearColor(FVector3f(RoofBounds.Min * 0.01)));
            Mid->SetVectorParameterValue(TEXT("CabinRoofMax"), FLinearColor(FVector3f(RoofBounds.Max * 0.01)));
        }
    }
}

void FSCSkyPrecip::DestroyActors()
{
    const bool bHasObjects = PrecipActor.IsValid() || RainComp.IsValid() || SplashComp.IsValid() || RainMesh.IsValid() ||
                             SplashMesh.IsValid() || RainMid.IsValid() || SplashMid.IsValid() || ActiveDropCount != 0 ||
                             ActiveSplashCount != 0;
    if (!bHasObjects && !bParametersPushed) return;

    if (AActor* Actor = PrecipActor.Get())
    {
        if (Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown) Actor->Destroy();
    }
    PrecipActor.Reset();
    RainComp.Reset();
    SplashComp.Reset();
    SnowVeilComp.Reset();
    RainMesh.Reset();
    SplashMesh.Reset();
    RainMid.Reset();
    SplashMid.Reset();
    CabinTexture.Reset();
    CachedRoomGeometry.Reset();
    RoofShip.Reset();
    RoofBounds.Init();
    ActiveDropCount = 0;
    ActiveSplashCount = 0;
    SmoothedCamVelCmS = FVector::ZeroVector;
    if (bParametersPushed)
    {
        if (UWorld* World = Installed.Get(); World && !World->bIsTearingDown)
        {
            auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
            if (auto* Inst = Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr)
            {
                Inst->SetVectorParameterValue(TEXT("WeatherCamVel"), FLinearColor(0.f, 0.f, 0.f, 0.f));
            }
        }
        bParametersPushed = false;
    }
}

void FSCSkyPrecip::ApplyStyleToMaterials(float Amount)
{
    if (UMaterialInstanceDynamic* Mid = RainMid.Get())
    {
        Mid->SetScalarParameterValue(TEXT("PrecipAmount"), Amount);
        Mid->SetScalarParameterValue(TEXT("FallSpeed"), Style.FallSpeedCmS);
        Mid->SetScalarParameterValue(TEXT("WindDriftScale"), Style.WindDriftScale);
        Mid->SetScalarParameterValue(TEXT("FlutterAmp"), Style.FlutterAmpCm);
        Mid->SetScalarParameterValue(TEXT("FlutterFreq"), Style.FlutterFreqRadS);
        Mid->SetScalarParameterValue(TEXT("SpriteWidth"), Style.WidthCm);
        Mid->SetScalarParameterValue(TEXT("SpriteLength"), Style.LengthCm);
        Mid->SetScalarParameterValue(TEXT("SpriteShape"), Style.SpriteShape);
        Mid->SetScalarParameterValue(TEXT("SpriteOpacity"), Style.Opacity);
    }
    if (UMaterialInstanceDynamic* Mid = SplashMid.Get())
    {
        Mid->SetScalarParameterValue(TEXT("PrecipAmount"), Amount);
    }
}

void FSCSkyPrecip::PushCameraVelocity(UWorld& World)
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = Mpc ? World.GetParameterCollectionInstance(Mpc) : nullptr;
    if (!Inst) return;
    Inst->SetVectorParameterValue(TEXT("WeatherCamVel"),
                                  FLinearColor(float(SmoothedCamVelCmS.X), float(SmoothedCamVelCmS.Y),
                                               float(SmoothedCamVelCmS.Z), float(SmoothedCamVelCmS.Length())));
    bParametersPushed = true;
}

void FSCSkyPrecip::UpdateView(const FVector& CameraPosition, double NowSec)
{
    UWorld* World = Installed.Get();
    const double TimeSec = NowSec >= 0.0 ? NowSec : (World ? World->GetTimeSeconds() : 0.0);
    if (bHasView && LastViewTimeSec >= 0.0)
    {
        const double Dt = TimeSec - LastViewTimeSec;
        if (Dt > 1e-5 && Dt < 0.5)
        {
            const FVector Delta = CameraPosition - LastCameraPos;
            // Reject abrupt camera teleports (> 500 m in a single tick) so cuts never spike flight streaks.
            if (Delta.Length() < 50000.0)
            {
                const FVector RawVel = Delta / Dt;
                const double Alpha = 1.0 - FMath::Exp(-Dt / 0.08);
                SmoothedCamVelCmS = FMath::Lerp(SmoothedCamVelCmS, RawVel, Alpha);
            }
            else
            {
                SmoothedCamVelCmS = FVector::ZeroVector;
            }
        }
        else if (Dt >= 0.5)
        {
            SmoothedCamVelCmS = FVector::ZeroVector;
        }
    }
    LastCameraPos = CameraPosition;
    LastViewTimeSec = TimeSec;
    bHasView = true;

    if (!World || World->bIsTearingDown) return;
    if (PrecipActor.IsValid())
    {
        PlaceField(CameraPosition);
        // Re-check quality / CVar count changes without per-frame allocations.
        const int32 WantedDrops = ResolveDropCount(EffectiveEffectsQuality(), WeatherState.bLow);
        if (WantedDrops != ActiveDropCount) SyncState(*World);
        else PushCameraVelocity(*World);
    }
}

void FSCSkyPrecip::Remove()
{
    GActivePrecips.Remove(this);
    Shelter = nullptr;
    DestroyActors();
    Installed.Reset();
    WeatherState = {};
    SmoothedCamVelCmS = FVector::ZeroVector;
    bSkyOn = false;
    bHasView = false;
    LastViewTimeSec = -1.0;
}
