// FSCSkyPrecip: camera-wrapped rain field, surface splashes and flight-speed streaks (WP-Y6 PR 3a).
#include "SCSkyPrecip.h"
#include "Components.h"
#include "SCSky.h"
#include "SCViewerSettings.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "StaticMeshResources.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionSubstrateEngineTypes.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCSkyPrecip, Log, All);

namespace
{
TOptional<float> GRainOverride;
TArray<FSCSkyPrecip*> GActivePrecips;

TAutoConsoleVariable<int32> CVarRainDrops(
    TEXT("sc.Weather.RainDrops"), -1,
    TEXT("Override precipitation drop count (-1 = quality setting in WeatherPrecipCounts, 0..16384 = explicit count)."),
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
    // Roots of x^4 = x + 1 -> phi3 ~= 1.2207440846057595; reciprocals a1, a2, a3.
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
    if (!bSkyOn || WeatherState.bLow) return 0.f;
    return FMath::Clamp(GRainOverride.IsSet() ? *GRainOverride : WeatherState.RainIntensity, 0.f, 1.f);
}

int32 FSCSkyPrecip::ResolveDropCount(int32 EffectsQuality, bool bLow)
{
    if (bLow) return 0;
    const int32 CVarCount = CVarRainDrops.GetValueOnGameThread();
    if (CVarCount >= 0) return FMath::Clamp(CVarCount, 0, 16384);
    const int32 Q = FMath::Clamp(EffectsQuality, 0, 4);
    const USCViewerSettings* Settings = USCViewerSettings::Get();
    if (Settings && Settings->WeatherPrecipCounts.IsValidIndex(Q))
        return FMath::Clamp(Settings->WeatherPrecipCounts[Q], 0, 16384);
    static constexpr int32 Fallback[5] = {0, 1500, 2500, 4000, 6000};
    return Fallback[Q];
}

int32 FSCSkyPrecip::ResolveSplashCount(int32 DropCount)
{
    return DropCount > 0 ? FMath::Clamp(DropCount / 3, 120, 2400) : 0;
}

FVector FSCSkyPrecip::MaxFieldHalfExtentCm()
{
    // Largest shell half-extent (2048, 2048, 1024) + max flight streak half-length (190 cm) + margin -> (2600, 2600, 1600) cm.
    return FVector(2600.0, 2600.0, 1600.0);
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

void FSCSkyPrecip::ComputeFlightStreak(float SpeedMS, float BaseLengthCm, float& OutFlightBlend, float& OutStreakLengthCm)
{
    const float S = FMath::Max(0.f, SpeedMS);
    OutFlightBlend = FMath::SmoothStep(FlightFadeStartMS, FlightFadeEndMS, S);
    const float LenFlight = FMath::Clamp(S * 2.2f, FMath::Max(BaseLengthCm, 55.f), MaxFlightStreakCm);
    OutStreakLengthCm = FMath::Lerp(BaseLengthCm, LenFlight, OutFlightBlend);
}

void FSCSkyPrecip::Apply(UWorld& World, const FSCSkyState& State)
{
    if (Installed.Get() != &World) Remove();
    Installed = &World;
    GActivePrecips.AddUnique(this);
    bSkyOn = State.bOn;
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
    const int32 WantedDrops = Rain > 0.001f ? ResolveDropCount(EffectiveEffectsQuality(), WeatherState.bLow) : 0;
    const int32 WantedSplashes = ResolveSplashCount(WantedDrops);
    if (WantedDrops <= 0)
    {
        DestroyActors();
        return;
    }
    Style = FSCSkyPrecipStyle::Rain();
    EnsureActors(World, WantedDrops, WantedSplashes);
    ApplyStyleToMaterials(Rain);
    if (bHasView && PrecipActor.IsValid()) PrecipActor->SetActorLocation(LastCameraPos);
    PushCameraVelocity(World);
}

void FSCSkyPrecip::EnsureActors(UWorld& World, int32 DropCount, int32 SplashCount)
{
    if (PrecipActor.IsValid() && ActiveDropCount == DropCount && ActiveSplashCount == SplashCount) return;
    DestroyActors();

    UMaterialInterface* PrecipMat = LoadObject<UMaterialInterface>(nullptr, PrecipMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    UMaterialInterface* SplashMat = LoadObject<UMaterialInterface>(nullptr, SplashMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);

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
    UE_LOGF(LogSCSkyPrecip, Display, "PRECIP_CREATED drops=%d splashes=%d", ActiveDropCount, ActiveSplashCount);
}

void FSCSkyPrecip::DestroyActors()
{
    if (AActor* Actor = PrecipActor.Get())
    {
        if (Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown) Actor->Destroy();
    }
    PrecipActor.Reset();
    RainComp.Reset();
    SplashComp.Reset();
    RainMesh.Reset();
    SplashMesh.Reset();
    RainMid.Reset();
    SplashMid.Reset();
    ActiveDropCount = 0;
    ActiveSplashCount = 0;
    SmoothedCamVelCmS = FVector::ZeroVector;
    if (UWorld* World = Installed.Get(); World && !World->bIsTearingDown) PushCameraVelocity(*World);
}

void FSCSkyPrecip::ApplyStyleToMaterials(float RainAmount)
{
    if (UMaterialInstanceDynamic* Mid = RainMid.Get())
    {
        Mid->SetScalarParameterValue(TEXT("PrecipAmount"), RainAmount);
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
        Mid->SetScalarParameterValue(TEXT("PrecipAmount"), RainAmount);
    }
}

void FSCSkyPrecip::PushCameraVelocity(UWorld& World) const
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    auto* Inst = Mpc ? World.GetParameterCollectionInstance(Mpc) : nullptr;
    if (!Inst) return;
    Inst->SetVectorParameterValue(TEXT("WeatherCamVel"),
                                  FLinearColor(float(SmoothedCamVelCmS.X), float(SmoothedCamVelCmS.Y),
                                               float(SmoothedCamVelCmS.Z), float(SmoothedCamVelCmS.Length())));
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
        PrecipActor->SetActorLocation(CameraPosition);
        // Re-check quality / CVar count changes without per-frame allocations.
        const int32 WantedDrops = GetEffectiveRainAmount() > 0.001f ? ResolveDropCount(EffectiveEffectsQuality(), WeatherState.bLow) : 0;
        if (WantedDrops != ActiveDropCount) SyncState(*World);
        else PushCameraVelocity(*World);
    }
}

void FSCSkyPrecip::Remove()
{
    GActivePrecips.Remove(this);
    DestroyActors();
    Installed.Reset();
    WeatherState = {};
    bSkyOn = false;
    bHasView = false;
    LastViewTimeSec = -1.0;
}

#if WITH_EDITOR
namespace
{
const TCHAR* PrecipVsHlsl = TEXT(R"(
if (PrecipAmount <= 0.001 || ShelterActive < 0.5)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float sx = UV1.x;
float sy = UV1.y;
float sz = UV2.x;
float layer = UV2.y;

float fadeSeed = frac(layer * 7.31 + sz * 3.17);
float dropActive = smoothstep(fadeSeed * 0.85, fadeSeed * 0.85 + 0.15, PrecipAmount);
if (dropActive <= 0.001)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}

float3 B = (layer < 0.22) ? float3(1024.0, 1024.0, 1024.0)
         : ((layer < 0.60) ? float3(2048.0, 2048.0, 1638.4)
                           : float3(4096.0, 4096.0, 2048.0));

float sizeSeed = frac(layer * 17.31 + sx * 7.13);
float dropFall = FallSpeed * lerp(0.80, 1.25, sizeSeed);
float3 windB = float3(dot(WeatherWind.xyz, ShelterRight.xyz), dot(WeatherWind.xyz, ShelterForward.xyz), 0.0) * WindDriftScale;
float3 velB = windB + float3(0.0, 0.0, -dropFall);

float3 camTile = CamRelPos + ShelterOriginLo.xyz;
float3 camB = float3(dot(camTile, ShelterRight.xyz), dot(camTile, ShelterForward.xyz), dot(camTile, ShelterUp.xyz));
float3 flutter = FlutterAmp > 0.01
    ? float3(sin(WeatherTime * FlutterFreq + layer * 62.8318), cos(WeatherTime * FlutterFreq * 0.83 + sx * 62.8318), 0.0) * FlutterAmp
    : float3(0.0, 0.0, 0.0);
float3 baseB = float3(sx, sy, sz) * B + velB * WeatherTime + flutter;
float3 localB = frac((baseB - camB) / B + 0.5) * B - 0.5 * B;
float3 centerOffset = ShelterRight.xyz * localB.x + ShelterForward.xyz * localB.y + ShelterUp.xyz * localB.z;

float3 camVel = WeatherCamVel.xyz;
float speedMS = length(camVel) * 0.01;
float flightBlend = smoothstep(40.0, 80.0, speedMS);
float3 velWorld = ShelterRight.xyz * velB.x + ShelterForward.xyz * velB.y + ShelterUp.xyz * velB.z;
float3 relVel = velWorld - camVel;
float relLen = length(relVel);
float3 axis = relLen > 1.0 ? (relVel / relLen) : -ShelterUp.xyz;

float lenStanding = SpriteLength * lerp(0.65, 1.45, sizeSeed);
float lenFlight = clamp(speedMS * 2.2, max(lenStanding, 55.0), 380.0);
float streakLen = lerp(lenStanding, lenFlight, flightBlend);
float halfLen = 0.5 * streakLen;

float3 centerRel = CamRelPos + centerOffset;
float2 uvS = float2(dot(centerRel, ShelterRight.xyz), dot(centerRel, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvS.x < 0.0 || uvS.x > 1.0 || uvS.y < 0.0 || uvS.y > 1.0)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float d = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvS, 0).r;
if (d <= 0.0)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float sh = ShelterTopOffset - d;

float3 pA = centerOffset - axis * halfLen;
float3 pB = centerOffset + axis * halfLen;
float hA = dot(CamRelPos + pA, ShelterUp.xyz);
float hB = dot(CamRelPos + pB, ShelterUp.xyz);
if (hA < hB)
{
    float th = hA; hA = hB; hB = th;
    float3 tp = pA; pA = pB; pB = tp;
}
if (hA <= sh + 2.0)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
if (hB < sh + 2.0)
{
    float tClip = saturate((hA - (sh + 2.0)) / max(hA - hB, 1e-3));
    pB = lerp(pA, pB, tClip);
}

float3 midOff = 0.5 * (pA + pB);
float dist = length(midOff);
float nearFade = smoothstep(100.0, 260.0, dist);
if (nearFade <= 0.001)
{
    OutAlpha = 0.0;
    return float3(0.0, 0.0, 0.0);
}
float maxFrac = max(abs(localB.x) / (0.5 * B.x), max(abs(localB.y) / (0.5 * B.y), abs(localB.z) / (0.5 * B.z)));
float edgeFade = 1.0 - smoothstep(0.68, 0.98, maxFrac);

float3 viewDir = midOff / max(dist, 1.0);
float3 segVec = pB - pA;
float segLen = length(segVec);
float3 segDir = segLen > 1e-3 ? (segVec / segLen) : axis;
float3 sideRaw = cross(segDir, viewDir);
float sideLen = length(sideRaw);
float3 fallback = abs(dot(viewDir, ShelterUp.xyz)) < 0.95 ? cross(ShelterUp.xyz, viewDir) : cross(ShelterRight.xyz, viewDir);
float3 side = sideLen > 0.05 ? (sideRaw / sideLen) : normalize(fallback);
float3 upFallback = normalize(cross(viewDir, side));

float nearThin = lerp(0.55, 1.0, smoothstep(100.0, 450.0, dist));
float baseHalfW = 0.5 * SpriteWidth * nearThin * lerp(0.70, 1.35, sizeSeed) * lerp(1.0, 1.25, flightBlend);
float minHalfW = dist * 0.00115;
float halfW = max(baseHalfW, minHalfW);
float thinAtten = saturate(baseHalfW / max(halfW, 1e-4));

float vAlong = UV0.y;
float uSide = UV0.x * 2.0 - 1.0;
float headOnPad = (1.0 - smoothstep(0.05, 0.35, sideLen)) * halfW * 3.2;
float3 quadPos = lerp(pA, pB, vAlong) + side * (uSide * halfW) + upFallback * ((vAlong * 2.0 - 1.0) * headOnPad);

OutAlpha = SpriteOpacity * dropActive * nearFade * edgeFade * lerp(0.60, 1.20, sizeSeed)
         * pow(thinAtten, 0.35) * lerp(1.0, 1.25, flightBlend);
return quadPos;
)");

const TCHAR* PrecipPsHlsl = TEXT(R"(
if (VertexAlpha <= 0.001 || ShelterActive < 0.5) return 0.0;
float2 uvP = float2(dot(PixRelPos, ShelterRight.xyz), dot(PixRelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvP.x < 0.0 || uvP.x > 1.0 || uvP.y < 0.0 || uvP.y > 1.0) return 0.0;
float dP = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvP, 0).r;
if (dP <= 0.0) return 0.0;
float hP = dot(PixRelPos, ShelterUp.xyz);
float pixOpen = smoothstep(-2.0, 6.0, hP - (ShelterTopOffset - dP));

float u = abs(UV0.x * 2.0 - 1.0);
float v = UV0.y;
float rainShape = exp(-u * u * 3.0) * (1.0 - u * u) * smoothstep(0.0, 0.28, v) * smoothstep(1.0, 0.82, v) * lerp(0.50, 1.0, v);
float2 c = UV0 * 2.0 - 1.0;
float snowShape = smoothstep(1.0, 0.15, dot(c, c));
float shape = lerp(rainShape, snowShape, saturate(SpriteShape));
return saturate(VertexAlpha * pixOpen * shape);
)");

const TCHAR* SplashVsHlsl = TEXT(R"(
if (PrecipAmount <= 0.001 || ShelterActive < 0.5)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}
float speedMS = length(WeatherCamVel.xyz) * 0.01;
float groundFade = 1.0 - smoothstep(25.0, 55.0, speedMS);
if (groundFade <= 0.001)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float sx = UV1.x;
float sy = UV1.y;
float phase = UV2.x;
float layer = UV2.y;

float lifeRate = lerp(3.6, 6.8, layer);
float cycle = floor(WeatherTime * lifeRate + phase);
float age = frac(WeatherTime * lifeRate + phase);
float jx = frac(sin(cycle * 127.1 + layer * 311.7) * 43758.5453);
float jy = frac(sin(cycle * 269.5 + sx * 183.3) * 43758.5453);

float2 B = float2(3276.8, 3276.8);
float3 camTile = CamRelPos + ShelterOriginLo.xyz;
float2 camB = float2(dot(camTile, ShelterRight.xyz), dot(camTile, ShelterForward.xyz));
float2 baseB = float2(frac(sx + jx), frac(sy + jy)) * B;
float2 localB = frac((baseB - camB) / B + 0.5) * B - 0.5 * B;
float3 horizOff = ShelterRight.xyz * localB.x + ShelterForward.xyz * localB.y;

float2 uvS = float2(dot(CamRelPos + horizOff, ShelterRight.xyz), dot(CamRelPos + horizOff, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvS.x < 0.0 || uvS.x > 1.0 || uvS.y < 0.0 || uvS.y > 1.0)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}
float d = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvS, 0).r;
if (d <= 0.0)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float stepUV = 350.0 * ShelterInvWidth;
float dN1 = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, saturate(uvS + float2(stepUV, 0.0)), 0).r;
float dN2 = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, saturate(uvS + float2(0.0, stepUV)), 0).r;
float isHardElevated = step(35.0, max(dN1, dN2) - d);
float duty = lerp(0.50, 0.95, isHardElevated);
if (frac(cycle * 0.381966 + layer) > duty * PrecipAmount)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float surfaceH = ShelterTopOffset - d;
float camH = dot(CamRelPos, ShelterUp.xyz);
float3 baseOff = horizOff + ShelterUp.xyz * ((surfaceH + 1.5) - camH);
float dist = length(baseOff);
float distFade = smoothstep(35.0, 95.0, dist) * (1.0 - smoothstep(1100.0, 1600.0, dist));
if (distFade <= 0.001)
{
    OutSplash = float2(0.0, 0.0);
    return float3(0.0, 0.0, 0.0);
}

float3 viewDir = baseOff / max(dist, 1.0);
float3 sideRaw = cross(ShelterUp.xyz, viewDir);
float sideLen = length(sideRaw);
float3 side = sideLen > 0.05 ? (sideRaw / sideLen) : ShelterRight.xyz;

float sizeSeed = frac(layer * 29.7 + sy * 13.1);
float halfW = lerp(3.5, 8.0, sizeSeed) * lerp(0.65, 1.30, age);
float height = lerp(6.0, 14.0, sizeSeed);
float uSide = UV0.x * 2.0 - 1.0;
float vUp = 1.0 - UV0.y;
float3 quadPos = baseOff + side * (uSide * halfW) + ShelterUp.xyz * (vUp * height);

OutSplash = float2(0.95 * distFade * groundFade * lerp(0.85, 1.25, isHardElevated), age);
return quadPos;
)");

const TCHAR* SplashPsHlsl = TEXT(R"(
float alpha = SplashData.x;
float age = SplashData.y;
if (alpha <= 0.001 || ShelterActive < 0.5) return 0.0;
float2 uvP = float2(dot(PixRelPos, ShelterRight.xyz), dot(PixRelPos, ShelterForward.xyz)) * ShelterInvWidth + 0.5;
if (uvP.x < 0.0 || uvP.x > 1.0 || uvP.y < 0.0 || uvP.y > 1.0) return 0.0;
float dP = Texture2DSampleLevel(ShelterTex, ShelterTexSampler, uvP, 0).r;
if (dP <= 0.0) return 0.0;
float hP = dot(PixRelPos, ShelterUp.xyz);
float pixOpen = smoothstep(-2.0, 4.0, hP - (ShelterTopOffset - dP));

float x = UV0.x * 2.0 - 1.0;
float y = 1.0 - UV0.y;
float env = sin(age * 3.14159265) * (1.0 - 0.25 * age);
float arcY = 3.2 * age * (1.0 - age) + 0.10;
float d1 = exp(-(dot(float2(x - 0.46 * age, y - arcY * 0.85), float2(x - 0.46 * age, y - arcY * 0.85))) * 20.0);
float d2 = exp(-(dot(float2(x + 0.46 * age, y - arcY * 0.85), float2(x + 0.46 * age, y - arcY * 0.85))) * 20.0);
float d3 = exp(-(dot(float2(x, y - arcY * 1.08), float2(x, y - arcY * 1.08))) * 22.0);
float baseRing = exp(-((abs(x) - 0.36 * age) * (abs(x) - 0.36 * age) * 14.0 + y * y * 20.0)) * 0.70;
float crown = saturate(max(max(d1, d2), max(d3, baseRing)));
return saturate(alpha * env * crown * pixOpen);
)");

bool SavePrecipAsset(UObject* Asset)
{
    if (!Asset) return false;
    UPackage* Package = Asset->GetOutermost();
    const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (UPackage::SavePackage(Package, Asset, *File, Args))
    {
        UE_LOGF(LogSCSkyPrecip, Display, "PRECIP_ASSET saved=%ls", *File);
        return true;
    }
    UE_LOGF(LogSCSkyPrecip, Error, "PRECIP_ASSET failed=%ls", *File);
    return false;
}

template <typename T> T* FindOrCreatePrecipAsset(const TCHAR* Name)
{
    const FString PkgPath = FString(TEXT("/SCBridge/Materials/")) + Name;
    const FString ObjPath = PkgPath + TEXT(".") + Name;
    if (T* Existing = LoadObject<T>(nullptr, *ObjPath, nullptr, LOAD_NoWarn | LOAD_Quiet)) return Existing;
    T* Created = NewObject<T>(CreatePackage(*PkgPath), Name, RF_Public | RF_Standalone);
    FAssetRegistryModule::AssetCreated(Created);
    return Created;
}

void BakePrecipMaterial(const TCHAR* Name, UMaterialParameterCollection* Mpc, UTextureRenderTarget2D* RT, bool bSplash)
{
    UMaterial* Mat = FindOrCreatePrecipAsset<UMaterial>(Name);
    Mat->PreEditChange(nullptr);
    Mat->BlendMode = BLEND_Translucent;
    Mat->TranslucencyLightingMode = TLM_VolumetricNonDirectional;
    Mat->TranslucencyPass = MTP_AfterDOF;
    Mat->TwoSided = true;

    UMaterialEditorOnlyData* Ed = Mat->GetEditorOnlyData();
    Ed->ExpressionCollection.Expressions.Reset();

    auto AddExpr = [Mat, Ed]<typename T>() -> T* {
        T* E = NewObject<T>(Mat);
        Ed->ExpressionCollection.Expressions.Add(E);
        return E;
    };
    auto AddMpc = [&](const TCHAR* ParamName) -> UMaterialExpressionCollectionParameter* {
        auto* E = AddExpr.template operator()<UMaterialExpressionCollectionParameter>();
        E->Collection = Mpc;
        E->ParameterName = ParamName;
        for (const FCollectionScalarParameter& P : Mpc->ScalarParameters)
            if (P.ParameterName == E->ParameterName) E->ParameterId = P.Id;
        for (const FCollectionVectorParameter& P : Mpc->VectorParameters)
            if (P.ParameterName == E->ParameterName) E->ParameterId = P.Id;
        return E;
    };
    auto MaskRgb = [&](UMaterialExpression* Src) -> UMaterialExpressionComponentMask* {
        auto* M = AddExpr.template operator()<UMaterialExpressionComponentMask>();
        M->R = 1; M->G = 1; M->B = 1; M->A = 0;
        M->Input.Expression = Src;
        return M;
    };
    auto AddScalar = [&](const TCHAR* ParamName, float DefaultVal) -> UMaterialExpressionScalarParameter* {
        auto* S = AddExpr.template operator()<UMaterialExpressionScalarParameter>();
        S->ParameterName = ParamName;
        S->DefaultValue = DefaultVal;
        S->Group = TEXT("Weather");
        return S;
    };
    auto MakeRelPos = [&](EWorldPositionIncludedOffsets OffsetMode, UMaterialExpressionCollectionParameter*& OutOriginLo) {
        auto* Wp = AddExpr.template operator()<UMaterialExpressionWorldPosition>();
        Wp->WorldPositionShaderOffset = OffsetMode;
        auto* SubHi = AddExpr.template operator()<UMaterialExpressionSubtract>();
        SubHi->A.Expression = Wp;
        SubHi->B.Expression = MaskRgb(AddMpc(TEXT("ShelterOriginHi")));
        OutOriginLo = AddMpc(TEXT("ShelterOriginLo"));
        auto* Rel = AddExpr.template operator()<UMaterialExpressionSubtract>();
        Rel->A.Expression = SubHi;
        Rel->B.Expression = MaskRgb(OutOriginLo);
        return Rel;
    };
    auto AddUv = [&](int32 Idx) {
        auto* Uv = AddExpr.template operator()<UMaterialExpressionTextureCoordinate>();
        Uv->CoordinateIndex = Idx;
        return Uv;
    };

    UMaterialExpressionCollectionParameter* OriginLo = nullptr;
    UMaterialExpressionCollectionParameter* UnusedLo = nullptr;
    auto* CamRel = MakeRelPos(WPT_ExcludeAllShaderOffsets, OriginLo);
    auto* PixRel = MakeRelPos(WPT_Default, UnusedLo);

    auto* Tex = AddExpr.template operator()<UMaterialExpressionTextureObject>();
    Tex->Texture = RT;
    Tex->SamplerType = SAMPLERTYPE_LinearColor;

    auto* Uv0 = AddUv(0);
    auto* Uv1 = AddUv(1);
    auto* Uv2 = AddUv(2);

    auto Wire = [](UMaterialExpressionCustom* C, const TCHAR* PinName, UMaterialExpression* Expr) {
        FCustomInput In;
        In.InputName = PinName;
        In.Input.Expression = Expr;
        C->Inputs.Add(MoveTemp(In));
    };

    auto* Vs = AddExpr.template operator()<UMaterialExpressionCustom>();
    Vs->Description = bSplash ? TEXT("SCSplashVS") : TEXT("SCPrecipVS");
    Vs->OutputType = CMOT_Float3;
    Vs->Code = bSplash ? SplashVsHlsl : PrecipVsHlsl;
    Vs->Inputs.Reset();
    Wire(Vs, TEXT("UV0"), Uv0);
    Wire(Vs, TEXT("UV1"), Uv1);
    Wire(Vs, TEXT("UV2"), Uv2);
    Wire(Vs, TEXT("CamRelPos"), CamRel);
    Wire(Vs, TEXT("ShelterOriginLo"), OriginLo);
    Wire(Vs, TEXT("ShelterTex"), Tex);
    Wire(Vs, TEXT("PrecipAmount"), AddScalar(TEXT("PrecipAmount"), 0.f));
    if (!bSplash)
    {
        Wire(Vs, TEXT("FallSpeed"), AddScalar(TEXT("FallSpeed"), 1350.f));
        Wire(Vs, TEXT("WindDriftScale"), AddScalar(TEXT("WindDriftScale"), 1.f));
        Wire(Vs, TEXT("FlutterAmp"), AddScalar(TEXT("FlutterAmp"), 0.f));
        Wire(Vs, TEXT("FlutterFreq"), AddScalar(TEXT("FlutterFreq"), 0.f));
        Wire(Vs, TEXT("SpriteWidth"), AddScalar(TEXT("SpriteWidth"), 1.8f));
        Wire(Vs, TEXT("SpriteLength"), AddScalar(TEXT("SpriteLength"), 68.f));
        Wire(Vs, TEXT("SpriteOpacity"), AddScalar(TEXT("SpriteOpacity"), 0.85f));
        Wire(Vs, TEXT("WeatherWind"), AddMpc(TEXT("WeatherWind")));
    }
    for (const TCHAR* P : {TEXT("ShelterActive"), TEXT("ShelterInvWidth"), TEXT("ShelterTopOffset"), TEXT("WeatherTime"),
                           TEXT("ShelterRight"), TEXT("ShelterForward"), TEXT("ShelterUp"), TEXT("WeatherCamVel")})
        Wire(Vs, P, AddMpc(P));

    Vs->AdditionalOutputs.Reset();
    FCustomOutput VsExtra;
    VsExtra.OutputName = bSplash ? TEXT("OutSplash") : TEXT("OutAlpha");
    VsExtra.OutputType = bSplash ? CMOT_Float2 : CMOT_Float1;
    Vs->AdditionalOutputs.Add(MoveTemp(VsExtra));
    Vs->RebuildOutputs();

    Ed->WorldPositionOffset.Connect(0, Vs);

    auto* Vi = AddExpr.template operator()<UMaterialExpressionVertexInterpolator>();
    Vi->Input.Connect(1, Vs);

    auto* Ps = AddExpr.template operator()<UMaterialExpressionCustom>();
    Ps->Description = bSplash ? TEXT("SCSplashPS") : TEXT("SCPrecipPS");
    Ps->OutputType = CMOT_Float1;
    Ps->Code = bSplash ? SplashPsHlsl : PrecipPsHlsl;
    Ps->Inputs.Reset();
    Wire(Ps, TEXT("UV0"), Uv0);
    Wire(Ps, bSplash ? TEXT("SplashData") : TEXT("VertexAlpha"), Vi);
    Wire(Ps, TEXT("PixRelPos"), PixRel);
    Wire(Ps, TEXT("ShelterTex"), Tex);
    if (!bSplash) Wire(Ps, TEXT("SpriteShape"), AddScalar(TEXT("SpriteShape"), 0.f));
    for (const TCHAR* P : {TEXT("ShelterActive"), TEXT("ShelterInvWidth"), TEXT("ShelterTopOffset"),
                           TEXT("ShelterRight"), TEXT("ShelterForward"), TEXT("ShelterUp")})
        Wire(Ps, P, AddMpc(P));

    auto* Albedo = AddExpr.template operator()<UMaterialExpressionConstant3Vector>();
    Albedo->Constant = bSplash ? FLinearColor(0.76f, 0.80f, 0.86f, 1.f) : FLinearColor(0.52f, 0.57f, 0.64f, 1.f);
    auto* F0 = AddExpr.template operator()<UMaterialExpressionConstant3Vector>();
    F0->Constant = FLinearColor(0.04f, 0.04f, 0.04f, 1.f);
    auto* Rough = AddExpr.template operator()<UMaterialExpressionConstant>();
    Rough->R = 0.85f;

    auto* Slab = AddExpr.template operator()<UMaterialExpressionSubstrateSlabBSDF>();
    Slab->DiffuseAlbedo.Expression = Albedo;
    Slab->F0.Expression = F0;
    Slab->Roughness.Expression = Rough;

    auto* Weight = AddExpr.template operator()<UMaterialExpressionSubstrateWeight>();
    Weight->A.Expression = Slab;
    Weight->Weight.Expression = Ps;
    Ed->FrontMaterial.Expression = Weight;

    Mat->PostEditChange();
    SavePrecipAsset(Mat);
}

void BakePrecipAssets()
{
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath);
    auto* RT = LoadObject<UTextureRenderTarget2D>(nullptr, FSCSkyShelter::RenderTargetPath);
    if (!Mpc || !RT)
    {
        UE_LOGF(LogSCSkyPrecip, Error, "PRECIP_BAKE missing MPC_SCWeather or RT_SC_SkyShelter");
        return;
    }
    const bool bHasCamVel = Mpc->VectorParameters.ContainsByPredicate(
        [](const FCollectionVectorParameter& P) { return P.ParameterName == TEXT("WeatherCamVel"); });
    if (!bHasCamVel)
    {
        Mpc->PreEditChange(nullptr);
        FCollectionVectorParameter P;
        P.ParameterName = TEXT("WeatherCamVel");
        P.DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
        P.Id = FGuid::NewGuid();
        Mpc->VectorParameters.Add(P);
        Mpc->PostEditChange();
        if (!SavePrecipAsset(Mpc)) return;
    }
    BakePrecipMaterial(TEXT("M_SC_WeatherPrecip"), Mpc, RT, false);
    BakePrecipMaterial(TEXT("M_SC_WeatherSplash"), Mpc, RT, true);
    UE_LOGF(LogSCSkyPrecip, Display, "SC_PRECIP_ASSETS_OK");
}

FAutoConsoleCommand GBakePrecipAssetsCmd(
    TEXT("sc.Weather.BakePrecip"),
    TEXT("Update MPC_SCWeather (WeatherCamVel) and save M_SC_WeatherPrecip + M_SC_WeatherSplash under /SCBridge/Materials."),
    FConsoleCommandDelegate::CreateStatic(&BakePrecipAssets));
} // namespace
#endif // WITH_EDITOR
