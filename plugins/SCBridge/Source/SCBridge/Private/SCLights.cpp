// WP-O1-4c-3a: the runtime half of the lights (SCLights.h), split from SCLightImporter.cpp.
#include "SCLights.h"
#include "UObject/UObjectIterator.h"
#include "SCLightJson.h"
#include "SCVolumetricFog.h"
#include "SCLightAreas.h"
#include "SCMaterialBuilder.h"
#include "Dom/JsonObject.h"
#include "EngineUtils.h"
#include "SCViewerSettings.h"
#include "SCStarEngine.h"
#include "SCVehicle.h"
#include "SCMeshes.h"
#include "SCPlayerKit.h"
#include "Serialization/JsonSerializer.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "SceneManagement.h"
using namespace SCLightJson;
FString SCLightJson::LightString(const FLightJson& J, const TCHAR* K)
{
    FString S;
    J->TryGetStringField(K, S);
    return S;
}
double SCLightJson::LightNumber(const FLightJson& J, const TCHAR* K, double Default)
{
    double V;
    return J->TryGetNumberField(K, V) && FMath::IsFinite(V) ? V : Default;
}
FVector SCLightJson::LightVector(const FLightJson& J, const TCHAR* K, FVector Default)
{
    const TArray<TSharedPtr<FJsonValue>>* A;
    if (!J->TryGetArrayField(K, A) || A->Num() != 3) return Default;
    return FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
}
FQuat SCLightJson::LightRotation(const FLightJson& J, const TCHAR* K)
{
    const TArray<TSharedPtr<FJsonValue>>* A;
    if (!J->TryGetArrayField(K, A) || A->Num() != 4) return FQuat::Identity;
    return FQuat((*A)[1]->AsNumber(), (*A)[2]->AsNumber(), (*A)[3]->AsNumber(), (*A)[0]->AsNumber()).GetNormalized();
}
FVector SCLightJson::LightBasis(FVector V)
{
    return FVector(V.Y, V.X, V.Z);
}
bool SCLightJson::ConsoleEnabled(const TCHAR* Name)
{
    const auto* CVar = IConsoleManager::Get().FindConsoleVariable(Name);
    return CVar && CVar->GetInt() != 0;
}
namespace
{
// A console variable found once and read live (the tick asks every frame: the console manager warns at 500 lookups by
// name, PR #117 round 3). Looked up again while the renderer has not registered it yet.
struct FCachedConsoleVariable
{
    const TCHAR* Name;
    IConsoleVariable* Var = nullptr;
    bool Enabled()
    {
        if (!Var) Var = IConsoleManager::Get().FindConsoleVariable(Name);
        return Var && Var->GetInt() != 0;
    }
};
}
SCLightJson::FMegaLightsGate SCLightJson::FMegaLightsGate::Live()
{
    static FCachedConsoleVariable EnableForProject{TEXT("r.MegaLights.EnableForProject")}, Allowed{TEXT("r.MegaLights.Allowed")},
        HardwareRayTracing{TEXT("r.MegaLights.HardwareRayTracing")};
    FMegaLightsGate G;
    G.bRHI = !GUsingNullRHI;
    G.bEnableForProject = EnableForProject.Enabled();
    G.bAllowed = Allowed.Enabled();
    G.bShaders = ShouldCompileMegaLightsShaders(GMaxRHIShaderPlatform);
    G.bRayTracing = IsRayTracingEnabled(GMaxRHIShaderPlatform);
    G.bHardwareRayTracing = HardwareRayTracing.Enabled();
    G.bInlineRayTracing = CanUseInlineRayTracing(GMaxRHIShaderPlatform);
    return G;
}
bool SCLightJson::MegaLightsActive()
{
    // The machine's MegaLights as the fork decides it (PR #117 round 2: it once asked for ray-generation shaders or a
    // variable the fork does not register, so an inline-only run lost the look's shadows).
    return FMegaLightsGate::Live().Active();
}
bool SCLightJson::HasAuthoredModel(const FLightJson& J)
{
    return J->HasField(TEXT("bulb_radius_m"));
}
namespace
{
// One light-function MID per gobo texture: the light function atlas (deferred lighting, MegaLights, Lumen)
// de-duplicates slots by material and holds r.LightFunctionAtlas.Size^2 materials; a MID per light exhausts it.
UMaterialInstanceDynamic* GoboMaterial(ASCVehicle* Vehicle, UMaterialInterface* Master, UTexture2D* Texture)
{
    for (UMaterialInstanceDynamic* Existing : Vehicle->Materials)
    {
        UTexture* Bound = nullptr;
        if (Existing && Existing->Parent == Master &&
            Existing->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Gobo")), Bound, true) && Bound == Texture)
            return Existing;
    }
    auto* MID = UMaterialInstanceDynamic::Create(Master, Vehicle);
    MID->SetTextureParameterValue(TEXT("Gobo"), Texture);
    Vehicle->Materials.Add(MID);
    return MID;
}
} // namespace
bool FSCLights::LightsSurfaces(const TSharedPtr<FJsonObject>& Light)
{
    bool bAffectsObjects = true;
    if (Light->TryGetBoolField(TEXT("affects_objects"), bAffectsObjects) && !bAffectsObjects) return false;
    return LightString(Light, TEXT("light_type")) != TEXT("Projector") || !LightString(Light, TEXT("projector_texture")).IsEmpty();
}

bool FSCLights::LightsFog(const TSharedPtr<FJsonObject>& Light)
{
    bool bAffectsFog = false;
    return Light->TryGetBoolField(TEXT("affects_fog"), bAffectsFog) && bAffectsFog &&
        (LightString(Light, TEXT("light_type")) != TEXT("Projector") || !LightString(Light, TEXT("projector_texture")).IsEmpty());
}

void FSCLights::ApplyFog(ULightComponent& Light, const FSCImportedLightState& State, bool bMegaLightsActive)
{
    const UWorld* World = Light.GetWorld();
    const USCVolumetricFog* Host = World ? World->GetSubsystem<USCVolumetricFog>() : nullptr;
    const float Scattering = !Host || Host->IsHazeEnabled() ? State.FogScattering : 0.f;
    Light.SetVolumetricScatteringIntensity(Scattering);
    Light.SetCastVolumetricShadow(Scattering > 0 && (bMegaLightsActive || State.bFogShadowInBasic));
}

static double FogOnlyBulbFloorM(const TSharedPtr<FJsonObject>& Light)
{
    // StarEngine's fog attenuation bulb floor, WP-L3 part 4.
    return !FSCLights::LightsSurfaces(Light) && FSCLights::LightsFog(Light) ? 0.4 : 0.0;
}

static FVector2D PlanarSizeM(const TSharedPtr<FJsonObject>& Light)
{
    return FVector2D(LightNumber(Light, TEXT("plane_width_m")), LightNumber(Light, TEXT("plane_height_m")));
}

static double EffectiveBulbM(const TSharedPtr<FJsonObject>& Light)
{
    if (LightString(Light, TEXT("semantic_light_kind")) == TEXT("area"))
    {
        // Rect lights integrate over the panel and ignore bulb offsets.
        const FVector2D Size = PlanarSizeM(Light);
        return FSCStarEngine::PlanarBulbM(Size.X, Size.Y);
    }
    const double Bulb = LightNumber(Light, TEXT("bulb_radius_m"));
    return FMath::Max3(Bulb, FSCStarEngine::MinBulbM, FogOnlyBulbFloorM(Light));
}

double FSCLights::BeamLengthM(const TSharedPtr<FJsonObject>& Light)
{
    bool bFocused = false;
    const double HalfFov = LightNumber(Light, TEXT("outer_angle"), 0.5 * LightNumber(Light, TEXT("fov_deg"), -1)); // null for FOV 0
    if (!Light->TryGetBoolField(TEXT("focused_beam"), bFocused) || !bFocused || HalfFov < 0 ||
        LightString(Light, TEXT("semantic_light_kind")) != TEXT("spot"))
        return 0;
    return FSCStarEngine::BeamLength(EffectiveBulbM(Light), HalfFov);
}
FSCLights::FDistanceLaw FSCLights::DistanceLaw(const TSharedPtr<FJsonObject>& Light)
{
    const bool bPlanar = LightString(Light, TEXT("semantic_light_kind")) == TEXT("area");
    const double Tweak = bPlanar ? 1.0 : LightNumber(Light, TEXT("attenuation_tweak"), 1.0);
    const double Bulb = EffectiveBulbM(Light);
    if (const double Beam = BeamLengthM(Light); Beam > 0 && Tweak > 0)
        return {FogOnlyBulbFloorM(Light) > 0 ? Bulb : 0.0, FMath::Max(Beam, FSCStarEngine::MinBulbM) / Tweak};
    return {Bulb, FSCStarEngine::Get().AttenuationOffset(Bulb, Tweak)};
}
UClass* FSCLights::ComponentClass(const TSharedPtr<FJsonObject>& Light)
{
    if (LightString(Light, TEXT("transform_basis")) != TEXT("cryengine_z_up") || (!LightsSurfaces(Light) && !LightsFog(Light))) return nullptr;
    const FString Kind = LightString(Light, TEXT("semantic_light_kind"));
    if (Kind == TEXT("point")) return UPointLightComponent::StaticClass();
    if (Kind == TEXT("spot")) return USpotLightComponent::StaticClass();
    if (Kind == TEXT("area")) return URectLightComponent::StaticClass();
    if (Kind == TEXT("sun")) return UDirectionalLightComponent::StaticClass();
    return nullptr; // the ambient proxy and kinds without a UE light
}
// Fallback rule: within one scene instance (root entity or interior container) only the local lights whose authored
// attenuation radius is in the upper quartile cast shadows; small-radius fixtures only light their housing.
double FSCLights::ShadowRadiusThreshold(const TArray<FString>& LightJson)
{
    TArray<double> Radii;
    for (const auto& Text : LightJson)
    {
        FLightJson J;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), J) || !J) continue;
        const UClass* Class = ComponentClass(J);
        if (Class && Class->IsChildOf(ULocalLightComponent::StaticClass())) Radii.Add(FMath::Max(0., LightNumber(J, TEXT("radius_m"))));
    }
    if (Radii.IsEmpty()) return 0;
    Radii.Sort();
    return Radii[(3 * Radii.Num()) / 4];
}
double FSCLights::StateCandela(const TSharedPtr<FJsonObject>& Light, const TSharedPtr<FJsonObject>& State)
{
    if (!HasAuthoredModel(Light))
        return FMath::Max(0., LightNumber(State, TEXT("intensity_candela_proxy"), LightNumber(Light, TEXT("intensity_candela_proxy"))));
    // The game renderer's light model (FSCStarEngine; docs/work-packages/WP-L3-light-range-fade.md): the authored intensity
    // (scene units, Lambert pi folded in) scaled by the client for the bulb, falling off as GetPhysicalLightAttenuation; for
    // planar lights the same scale for the panel's size gives its luminance.
    const FSCStarEngine& Game = FSCStarEngine::Get();
    const double Raw = FMath::Max(0., LightNumber(State, TEXT("intensity_raw"), LightNumber(Light, TEXT("intensity_raw"))));
    if (LightString(Light, TEXT("semantic_light_kind")) == TEXT("area"))
    {
        const FVector2D Size = PlanarSizeM(Light);
        return Game.PlanarCandela(Raw, Size.X, Size.Y);
    }
    const double Beam = BeamLengthM(Light);
    return Game.PointCandela(Raw, Beam > 0 ? Beam : EffectiveBulbM(Light), LightNumber(Light, TEXT("attenuation_tweak"), 1.0));
}
void FSCLights::MakeProjector(USpotLightComponent* Spot, double HalfFovDeg)
{
    Spot->SetShape(ESpotLightShape::SquareFrustum);
    const float Angle = float(FMath::Clamp(HalfFovDeg, FSCStarEngine::MinHalfFovDeg, FSCStarEngine::MaxHalfFovDeg));
    Spot->SetOuterConeAngle(Angle);
    Spot->SetInnerConeAngle(Angle); // unused by the square frustum; no cone falloff in the game either
    Spot->SetLightFunctionAddress(ELightFunctionAddress::Border);
}
UMaterialInterface* FSCLights::GoboLightFunction(ASCVehicle* Vehicle, UTexture2D* Texture)
{
    UMaterialInterface* Master = FSCMaterialBuilder::LoadMaster(TEXT("/SCBridge/Materials/M_SC_LightFunction.M_SC_LightFunction"));
    return Vehicle && Texture && Master ? GoboMaterial(Vehicle, Master, Texture) : nullptr;
}
FSCLights::FFlashlightSettings FSCLights::FlashlightSettings(const FSCFlashlight& Light)
{
    // SCItemFlashlightParams carries no attenuation tweak: CryEngine's neutral 1 (the importer's default for lights without one).
    constexpr double NoTweak = 1.0;
    const FSCStarEngine& Game = FSCStarEngine::Get();
    const double Bulb = FMath::Max(0.0, double(Light.BulbRadiusM));
    FFlashlightSettings S;
    S.Candela = Game.PointCandela(FMath::Max(0.0, double(Light.DiffuseMult)), Bulb, NoTweak);
    S.RadiusCm = FMath::Max(0.0, double(Light.DistanceM)) * 100;
    S.BulbCm = Bulb * 100;
    S.OffsetCm = Game.AttenuationOffset(Bulb, NoTweak) * 100;
    S.bBulbOffset = ULocalLightComponent::IsValidBulbOffsetAttenuation(float(S.BulbCm), float(S.OffsetCm));
    S.HalfFovDeg = FMath::Max(0.0, double(Light.FovDeg)) / 2;
    S.RangeFadeFraction = Game.ForcedFadeFraction;
    S.Color = FLinearColor::FromSRGBColor(Light.Color); // SRGB8: an sRGB-encoded colour (as the exporter decodes palette SRGB8)
    return S;
}
void FSCLights::ApplyFlashlight(USpotLightComponent* Spot, const FSCFlashlight& Light, UMaterialInterface* LightFunction)
{
    const FFlashlightSettings S = FlashlightSettings(Light);
    Spot->SetIntensityUnits(ELightUnits::Candelas);
    Spot->SetIntensity(float(S.Candela));
    Spot->SetLightColor(S.Color);
    Spot->SetAttenuationRadius(float(S.RadiusCm));
    Spot->SetSourceRadius(float(S.BulbCm));
    Spot->SetDistanceAttenuation(S.bBulbOffset ? ELightDistanceAttenuation::BulbOffset : ELightDistanceAttenuation::Default,
                                 S.bBulbOffset ? float(S.BulbCm) : 0.f, S.bBulbOffset ? float(S.OffsetCm) : 0.f);
    Spot->SetRangeFade(ELightRangeFade::SquaredLinearTail, float(S.RangeFadeFraction));
    MakeProjector(Spot, S.HalfFovDeg);
    Spot->SetLightFunctionMaterial(LightFunction);
}

FVector FSCLights::ContainerBasis(const FVector& Cry, bool bHelperFrame)
{
    return bHelperFrame ? FSCMeshes::Position(Cry) / 100. : LightBasis(Cry);
}

void FSCLights::AuthorStates(FSCImportedLightState& State)
{
    State.AuthoredStates.Reset();
    const TSharedPtr<FJsonObject>& J = State.Json;
    const FLightJson* States = nullptr;
    if (!J || !J->TryGetObjectField(TEXT("states"), States)) return;
    for (const auto& [Key, Value] : (*States)->Values)
        if (const TSharedPtr<FJsonObject> Selected = Value.IsValid() ? Value->AsObject() : nullptr)
        {
            FSCLightStateValues& V = State.AuthoredStates.Add(FName(*Key));
            V.Candela = StateCandela(J, Selected);
            const FVector Color = LightVector(Selected, TEXT("color"), LightVector(J, TEXT("color"), FVector(1)));
            V.Color = FLinearColor(Color.X, Color.Y, Color.Z);
            V.LightStyleId = int32(FMath::Clamp(LightNumber(Selected, TEXT("light_style")), 0., double(MAX_int32)));
        }
}
bool FSCLights::ApplyState(ASCVehicle* Vehicle, int32 Index, FName StateKey)
{
    // Another of the light's authored states (`states.<key>`): its intensity by the same model as at import (StateCandela)
    // and its colour and style. A state the light does not author leaves it as it is.
    if (!Vehicle || !Vehicle->LightStates.IsValidIndex(Index)) return false;
    FSCImportedLightState& S = Vehicle->LightStates[Index];
    ULightComponent* Light = S.Component;
    const FSCLightStateValues* Selected = S.AuthoredStates.Find(StateKey); // computed at import (saved with a prepared level)
    if (!Light || !Selected) return false;
    S.BaseCandela = Selected->Candela;
    S.ActiveState = StateKey;
    S.bEnabled = StateKey != FName(TEXT("offState")) && S.BaseCandela > 0;
    S.BaseColor = Selected->Color;
    S.LightStyleId = Selected->LightStyleId;
    ApplyStyle(Vehicle, Index);
    return true;
}
static FSCLights::FPolicyOverride GPolicyOverride; // the console's, for this session
FSCLights::FPolicyOverride& FSCLights::PolicyOverride()
{
    return GPolicyOverride;
}
bool FSCLights::EveryLightCastsNow(bool bMegaLightsActive)
{
    return GPolicyOverride.EveryLightCasts.IsSet() ? GPolicyOverride.EveryLightCasts.GetValue()
                                                   : EveryLightCasts(USCViewerSettings::Get()->bShadowAllLights, bMegaLightsActive);
}
bool FSCLights::ConfinesLightsNow()
{
    return GPolicyOverride.Confine.IsSet() ? GPolicyOverride.Confine.GetValue() : USCViewerSettings::Get()->bConfineLightsToRooms;
}
void FSCLights::RefreshShadows(ASCVehicle* Vehicle)
{
    RefreshShadows(Vehicle, MegaLightsActive());
}
// Vehicles whose policy was applied since their world's last reconciliation (FollowMegaLights).
static TSet<TWeakObjectPtr<ASCVehicle>> GMegaLightsPending;
static void ApplyShadowPolicy(ASCVehicle* Vehicle, bool bMegaLightsActive);
void FSCLights::RefreshShadows(ASCVehicle* Vehicle, bool bMegaLightsActive)
{
    if (!Vehicle) return;
    NoteMegaLightsPolicy(Vehicle);
    ApplyShadowPolicy(Vehicle, bMegaLightsActive);
}
void FSCLights::NoteMegaLightsPolicy(ASCVehicle* Vehicle)
{
    if (Vehicle) GMegaLightsPending.Add(Vehicle);
}
static void ApplyShadowPolicy(ASCVehicle* Vehicle, bool bMegaLightsActive)
{
    Vehicle->bMegaLightsActive = bMegaLightsActive;
    const bool bEvery = FSCLights::EveryLightCastsNow(Vehicle->bMegaLightsActive);
    for (const auto& State : Vehicle->LightStates)
        if (ULightComponent* Light = State.Component)
        {
            if (auto* Local = Cast<ULocalLightComponent>(Light))
                Local->SetCastShadows(FSCLights::CastsShadow(State.bFallbackShadow, bEvery));
            FSCLights::ApplyFog(*Light, State, bMegaLightsActive);
        }
    FSCLightAreas::ConfineLights(Vehicle);
}

int32 FSCLights::FollowMegaLights(UWorld* World, bool bMegaLightsActive)
{
    if (!World) return 0;
    // The state this world last saw (a PIE session's world and the editor's are apart; stale worlds dropped).
    static TMap<TWeakObjectPtr<UWorld>, bool> LastSeen;
    for (auto It = LastSeen.CreateIterator(); It; ++It)
        if (!It.Key().IsValid()) It.RemoveCurrent();
    const bool* Last = LastSeen.Find(World);
    const bool bChanged = !Last || *Last != bMegaLightsActive;
    LastSeen.Add(World, bMegaLightsActive);
    int32 Refreshed = 0;
    auto Reconcile = [&](ASCVehicle* Vehicle) {
        if (Vehicle->bMegaLightsActive == bMegaLightsActive) return;
        ApplyShadowPolicy(Vehicle, bMegaLightsActive);
        ++Refreshed;
    };
    for (auto It = GMegaLightsPending.CreateIterator(); It; ++It)
    {
        ASCVehicle* Vehicle = It->Get();
        if (!IsValid(Vehicle)) It.RemoveCurrent();
        else if (Vehicle->GetWorld() == World)
        {
            Reconcile(Vehicle); // loaded since the last tick: whatever the state did meanwhile
            It.RemoveCurrent();
        }
    }
    if (bChanged)
        for (TActorIterator<ASCVehicle> It(World); It; ++It) Reconcile(*It);
    return Refreshed;
}
void FSCLights::FollowMegaLightsLive(UWorld* World)
{
    if (!World) return;
    const bool bNow = MegaLightsActive();
    if (const int32 Refreshed = FollowMegaLights(World, bNow))
        UE_LOGF(LogTemp, Display, "LOOK megalights_followed active=%d vehicles_refreshed=%d", bNow, Refreshed);
}

// Applies the policy to every vehicle of the world and logs what is in effect.
static void RefreshLightPolicy(UWorld* World)
{
    int32 Vehicles = 0, Lights = 0, Casting = 0, Confined = 0;
    if (World)
        for (TActorIterator<ASCVehicle> It(World); It; ++It, ++Vehicles)
        {
            FSCLights::RefreshShadows(*It);
            for (const auto& State : It->LightStates)
                if (const ULightComponent* Light = State.Component)
                {
                    ++Lights;
                    Casting += bool(Light->CastShadows);
                    Confined += !(Light->LightingChannels.bChannel0 && Light->LightingChannels.bChannel1 && Light->LightingChannels.bChannel2);
                }
        }
    const FSCLights::FPolicyOverride& O = GPolicyOverride;
    UE_LOGF(LogTemp, Display,
           "LOOK shadow_all=%d confine=%d override_every=%d override_confine=%d megalights_active=%d vehicles=%d lights=%d casting=%d confined=%d",
           USCViewerSettings::Get()->bShadowAllLights, USCViewerSettings::Get()->bConfineLightsToRooms,
           O.EveryLightCasts.IsSet() ? int32(O.EveryLightCasts.GetValue()) : -1, O.Confine.IsSet() ? int32(O.Confine.GetValue()) : -1,
           SCLightJson::MegaLightsActive(), Vehicles, Lights, Casting, Confined);
}

static FAutoConsoleCommandWithWorldAndArgs GSCLookShadowAll(
    TEXT("sc.Look.ShadowAll"),
    TEXT("sc.Look.ShadowAll <0|1|2>: 1 every ship light casts shadows while MegaLights is active (the look), 0 only the authored "
         "casters, 2 every light also without MegaLights and nothing confined (a comparison for this session, the fallback before "
         "REND-7: it overrides both decisions and changes no setting)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const int32 Mode = Args.IsValidIndex(0) ? FCString::Atoi(*Args[0]) : 1;
        // 2 is a comparison, not a preference: both decisions are overridden for the session and the settings (which a
        // later load saves) are left as they are. 0 and 1 set the preference, as before, and end the comparison.
        GPolicyOverride = FSCLights::FPolicyOverride();
        if (Mode == 2)
        {
            GPolicyOverride.EveryLightCasts = true;
            GPolicyOverride.Confine = false;
        }
        else
            USCViewerSettings::Get()->bShadowAllLights = Mode != 0;
        RefreshLightPolicy(World);
    }));
static FAutoConsoleCommandWithWorldAndArgs GSCLookConfine(
    TEXT("sc.Look.Confine"),
    TEXT("sc.Look.Confine <auto|0|1>: area-only lights confined to their room's lighting channel (WP-L1) for this session; auto = the setting"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        if (Args.IsValidIndex(0))
        {
            if (Args[0] == TEXT("auto")) GPolicyOverride.Confine.Reset();
            else GPolicyOverride.Confine = FCString::Atoi(*Args[0]) != 0;
        }
        RefreshLightPolicy(World);
    }));
