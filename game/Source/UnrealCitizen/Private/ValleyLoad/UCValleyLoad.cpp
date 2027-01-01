#include "UCValleyLoad.h"
#include "SCFoliageWind.h"
#include "SCPlantWind.h"

#include "Animation/TransformProviderData.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "NaniteSceneProxy.h"
#include "RHIStats.h"
#include "SCRpcExtension.h"
#include "SCRpcJson.h"
#include "SCTerrainTile.h"
#include "SCViewerSubsystem.h"
#include "SceneDefinitions.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"
#include "UCFrameCapture.h"

namespace
{
TAutoConsoleVariable<int32> Enable(TEXT("uc.Valley.Enable"), 0, TEXT("Allow the generated valley load test's RPC routes."));
const FName SettingsTag(TEXT("UCValleyLoad"));

constexpr int32 FlightRows = 100, FlightColumns = 5;
constexpr double WalkCmS = 500, FlightCmS = 30000;
constexpr double SunDegreesPerSecond = 0.25;
constexpr double SunStepDegrees = 0.1;
constexpr int32 BasePlants = 300000, MillionPlants = 1000000;
const TMap<FString, double> LegSeconds{{TEXT("forest"), 20}, {TEXT("edge"), 20}, {TEXT("walk"), 30}, {TEXT("flight"), 43},
    {TEXT("far"), 20}, {TEXT("repose"), 20}};
constexpr double ReposeInterval = 5, ReposeDegrees = 2;
const FVector ReposePivot(0, 0, -100000000); // centre of a 1,000 km body under the valley

const TCHAR* Foliage = TEXT("r.Nanite.Foliage");
const TCHAR* MaterialMode = TEXT("r.MegaLights.HardwareRayTracing.EvaluateMaterialMode");
const TCHAR* RtMode = TEXT("r.RayTracing.Nanite.Mode");
const TCHAR* RtRadius = TEXT("r.RayTracing.Culling.Radius");
const TCHAR* Pool = TEXT("r.Nanite.Streaming.StreamingPoolSize");
const TCHAR* WorldCache = TEXT("r.Lumen.WorldCache.Allowed");
const TCHAR* ShadowQuality = TEXT("sg.ShadowQuality");
const TCHAR* Dlss = TEXT("r.NGX.DLSS.Enable");

class FFlightNaniteProxy final : public Nanite::FSceneProxy
{
public:
    FFlightNaniteProxy(const Nanite::FMaterialAudit& Materials, UStaticMeshComponent* Component)
        : Nanite::FSceneProxy(Materials, Component)
    {
        // The always-visible Nanite path does not update a component's on-screen render time.
        bIsAlwaysVisible = false;
    }
};

void CopyAppearance(UMeshComponent& To, const UMeshComponent& From)
{
    for (int32 I = 0; I < From.OverrideMaterials.Num(); ++I)
        if (From.OverrideMaterials[I]) To.SetMaterial(I, From.OverrideMaterials[I]);
    To.CastShadow = From.CastShadow;
    To.bAffectDistanceFieldLighting = From.bAffectDistanceFieldLighting;
    To.bAffectDynamicIndirectLighting = From.bAffectDynamicIndirectLighting;
    To.SetVisibility(From.GetVisibleFlag());
    To.SetCollisionProfileName(TEXT("NoCollision"));
}

void CopyDrawing(UStaticMeshComponent& To, const UStaticMeshComponent& From)
{
    To.SetStaticMesh(From.GetStaticMesh());
    CopyAppearance(To, From);
    const TArray<float>& Cpd = From.GetCustomPrimitiveData().Data;
    for (int32 I = 0; I < Cpd.Num(); ++I)
    {
        To.SetDefaultCustomPrimitiveDataFloat(I, Cpd[I]);
        To.SetCustomPrimitiveDataFloat(I, Cpd[I]);
    }
}

template <typename T>
void SetPlantDrawing(T& Component, int32 Distance, bool bRayTracing, int32 EndCull)
{
    Component.SetEvaluateWorldPositionOffset(Distance > 0);
    Component.SetWorldPositionOffsetDisableDistance(Distance);
    Component.SetVisibleInRayTracing(bRayTracing);
    Component.SetCullDistances(0, EndCull);
}

template <typename T>
T& NewPart(AActor& Actor, const FTransform& Transform)
{
    T& Part = *NewObject<T>(&Actor);
    Actor.AddInstanceComponent(&Part);
    Part.SetupAttachment(Actor.GetRootComponent());
    Part.SetRelativeTransform(Transform);
    return Part;
}

SCRpcJson::FObj ReplyError(const FString& Error)
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), false);
    O->SetStringField(TEXT("error"), Error);
    return O;
}

bool HasEnvironment(const UObject* Context)
{
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(Context);
    return Viewer && (Viewer->GetEnvironment() || Viewer->IsEnvironmentLoading() || Viewer->IsEnvironmentCancelling());
}
}

FPrimitiveSceneProxy* UUCValleyFlightMesh::CreateStaticMeshSceneProxy(Nanite::FMaterialAudit& Materials, bool bNanite)
{
    if (bNanite) return new FFlightNaniteProxy(Materials, this);
    return Super::CreateStaticMeshSceneProxy(Materials, bNanite);
}

void FUCValleyWarningLog::Serialize(const TCHAR* Message, ELogVerbosity::Type Level, const FName& Category)
{
    if (Level > ELogVerbosity::Warning) return;
    FScopeLock Lock(&Mutex);
    Messages.Add(Category.ToString() + TEXT(" ") + Message);
}

AUCValleyLoad::AUCValleyLoad()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Copies")));
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

AUCValleyLoad* AUCValleyLoad::Find(UWorld* World)
{
    if (World)
        for (TActorIterator<AUCValleyLoad> It(World); It; ++It)
            if (IsValid(*It)) return *It;
    return nullptr;
}

bool AUCValleyLoad::Load(const FString& Dir, int32 PlantsWanted, bool bMillion, FString& Error)
{
    if (!Data.Read(*GetWorld(), Dir, Error)) return false;
    for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
        if (It->GetLightComponent()->Mobility == EComponentMobility::Movable && It->GetLightComponent()->IsVisible())
        {
            Sun = *It;
            break;
        }
    if (!Sun.IsValid() || !GetWorld()->GetFirstPlayerController())
    {
        Error = TEXT("The valley needs a movable sun and a local player controller.");
        return false;
    }
    OriginalSun = Sun->GetActorRotation();

    RequestedPlants = PlantsWanted;
    bMillionPlantLoad = bMillion;
    Copies = int32((int64(PlantsWanted) + Data.Counts.Blocking - 1) / Data.Counts.Blocking);
    FullCopies = bMillion ? (int64(BasePlants) + Data.Counts.Blocking - 1) / Data.Counts.Blocking : Copies;
    Across = FMath::CeilToInt(FMath::Sqrt(double(Copies)));
    const double Span = Data.SpanCm();
    MaxX = (Across - 0.5) * Span;

    int64 FullInstances = Data.Ground.Num(), SparseInstances = Data.Ground.Num();
    int64 SparseParts = Data.Ground.Num();
    for (const auto& Pair : Data.Parts)
    {
        FullInstances += Pair.Value.Full.Transforms.Num();
        SparseInstances += Pair.Value.BlockersAndRocks.Transforms.Num();
        SparseParts += !Pair.Value.BlockersAndRocks.Transforms.IsEmpty();
    }
    const int32 FlightInstances = FlightRows * FlightColumns;
    const int64 Needed = FullInstances * FullCopies + SparseInstances * (Copies - FullCopies) + FlightInstances;
    if (Needed >= MAX_INSTANCE_ID)
    {
        Error = FString::Printf(TEXT("The load needs %lld GPU Scene instances including flight tiles. The engine limit is %u."),
                                Needed, MAX_INSTANCE_ID);
        return false;
    }
    const int64 NeededParts = int64(Data.Ground.Num() + Data.Parts.Num()) * FullCopies + SparseParts * (Copies - FullCopies) + FlightInstances;
    if (NeededParts >= MAX_PRIMITIVE_ID)
    {
        Error = FString::Printf(TEXT("The load needs %lld GPU Scene primitives including flight tiles. The engine limit is %u."),
                                NeededParts, MAX_PRIMITIVE_ID);
        return false;
    }
    if (MaxX * 10 + FlightRows * FUCValleyData::FlightTileMm > MAX_int32)
    {
        Error = TEXT("The copies and flight path exceed the tile coordinate range.");
        return false;
    }

    SetActorTransform(Data.Source->GetActorTransform());
    GroundMaterial = Data.Ground[0]->GetMaterial(0);
    Source = Data.Source;
    bSourceHidden = Source->IsHidden();
    bSourceCollision = Source->GetActorEnableCollision();
    StartWarnings();
    Source->SetActorHiddenInGame(true);
    Source->SetActorEnableCollision(false);
    const FLinearColor Wind = SCPlantWind::Read(*GetWorld());
    const FVector WindDirection = FVector(Wind.R, Wind.G, 0.).GetSafeNormal();
    for (int32 K = 0; K < Copies; ++K)
    {
        const int32 X = K % Across, Y = K / Across;
        const FTransform Copy(FQuat::Identity, FVector(X * Span, Y * Span, 0), FVector(X % 2 ? -1 : 1, Y % 2 ? -1 : 1, 1));
        const bool bFullCopy = FUCValleyData::IsFullCopy(K, Copies, Across, FullCopies);
        for (auto* From : Data.Ground)
        {
            auto& To = NewPart<UStaticMeshComponent>(*this, From->GetRelativeTransform() * Copy);
            CopyDrawing(To, *From);
            SCTerrainTile::SetUp(To, From->GetMaterial(0));
            To.RegisterComponent();
            ++Components;
            ++Primitives;
        }
        for (const auto& Pair : Data.Parts)
        {
            const auto& Part = Pair.Value;
            const auto& Instances = bFullCopy ? Part.Full : Part.BlockersAndRocks;
            if (Instances.Transforms.IsEmpty()) continue;
            if (const auto* From = Part.Skinned)
            {
                auto& To = NewPart<UInstancedSkinnedMeshComponent>(*this, Copy);
                To.SetSkinnedAssetAndUpdate(From->GetSkinnedAsset());
                To.SetTransformProvider(From->GetTransformProvider());
                To.SetAnimationMinScreenSize(SCPlantWind::AnimationMinScreenSize);
                To.ComponentTags = From->ComponentTags;
                CopyAppearance(To, *From);
                To.SetNumCustomDataFloats(4);
                for (int32 I = 0; I < Instances.Transforms.Num(); ++I)
                {
                    const auto Custom = MakeArrayView(Instances.Custom.GetData() + 4 * I, 4);
                    const FTransform& At = Instances.Transforms[I];
                    const auto Id = To.AddInstance(At, SCPlantWind::Track(At * Copy * GetActorTransform(), WindDirection, Custom[2]));
                    if (!To.SetCustomData(Id, Custom))
                    {
                        Error = TEXT("The renderer did not accept the copied skinned instance data.");
                        return false;
                    }
                }
                const int32 Limit = From->EvaluateWorldPositionOffset() ? From->GetWorldPositionOffsetDisableDistance() : 0;
                Plants.Add({&To, Limit, From->GetTransformProvider()});
                SetPlantDrawing(To, FMath::Min(WindDistance, Limit), From->bVisibleInRayTracing, 0);
                To.RegisterComponent();
                ++Components;
                if (To.GetVisibleFlag()) Primitives += To.GetInstanceCount();
                continue;
            }
            auto& To = NewPart<UInstancedStaticMeshComponent>(*this, Copy);
            CopyDrawing(To, *Part.Source);
            To.SetNumCustomDataFloats(4);
            To.AddInstances(Instances.Transforms, false);
            if (To.GetInstanceCount() != Instances.Transforms.Num() || !To.SetCustomData(0, To.GetInstanceCount() - 1, Instances.Custom))
            {
                Error = TEXT("The renderer did not accept all the copied instances.");
                return false;
            }
            if (Part.bPlant)
            {
                const bool bVoxel = To.GetStaticMesh() && SCFoliageWind::HasVoxels(*To.GetStaticMesh());
                const auto* From = Part.Source;
                const int32 Limit = !From->bEvaluateWorldPositionOffset ? 0
                    : bVoxel ? (From->ComponentHasTag(TEXT("SCVoxelWind")) ? From->GetWorldPositionOffsetDisableDistance() : 0) : MAX_int32;
                Plants.Add({&To, Limit});
                To.SetEvaluateWorldPositionOffset(Limit > 0);
                To.SetWorldPositionOffsetDisableDistance(FMath::Min(WindDistance, Limit));
            }
            To.RegisterComponent();
            ++Components;
            if (To.GetVisibleFlag()) Primitives += To.GetInstanceCount();
        }
    }

    Data.Source = nullptr;
    Data.Parts.Reset();
    Data.Ground.Reset();
    return true;
}

bool AUCValleyLoad::ApplyVariant(const FString& Name, FString& Error)
{
    const IConsoleVariable* FoliageVar = IConsoleManager::Get().FindConsoleVariable(Foliage);
    if (!FoliageVar || FoliageVar->GetInt() != int32(Name != TEXT("foliage-off")))
    {
        Error = TEXT("Launch with the variant's r.Nanite.Foliage value and its prepared map.");
        return false;
    }
    if ((Name == TEXT("plants-100k") && RequestedPlants != 100000) || (Name == TEXT("plants-1m")) != bMillionPlantLoad)
    {
        Error = TEXT("Load the variant's plant count first.");
        return false;
    }
    const int32 WantedWind = Name == TEXT("wpo-50") ? 5000 : Name == TEXT("wpo-200") ? 20000 : Name == TEXT("no-wind") ? 0 : 10000;
    const bool bWantedRayTracing = Name != TEXT("plants-no-rt");
    const int32 WantedEnd = Name == TEXT("plants-2km") ? 200000 : Name == TEXT("plants-1km") ? 100000 : Name == TEXT("plants-500m") ? 50000 : 0;
    const TPair<const TCHAR*, int32> Settings[] = {
        {TEXT("t.MaxFPS"), 0}, {TEXT("r.VSync"), 0}, {WorldCache, 1}, {MaterialMode, Name == TEXT("masked") ? 1 : 0},
        {RtMode, Name == TEXT("rt-mode-2") ? 2 : 0}, {RtRadius, Name == TEXT("rt-radius-600") ? 60000 : 30000},
        {Pool, Name == TEXT("pool-512") ? 512 : Name == TEXT("pool-2048") ? 2048 : 1024}, {ShadowQuality, 2}, {Dlss, 0}
    };
    auto& Manager = IConsoleManager::Get();
    for (const auto& Pair : Settings)
    {
        IConsoleVariable* CVar = Manager.FindConsoleVariable(Pair.Key);
        if ((Pair.Key == ShadowQuality && Name != TEXT("shadows-high")) || (Pair.Key == Dlss && Name != TEXT("tsr")))
        {
            if (CVar && ConsoleSettings.Remove(CVar)) CVar->Unset(ECVF_SetByTemp, SettingsTag);
            continue;
        }
        if (CVar && CVar->GetInt() != Pair.Value)
        {
            CVar->Set(Pair.Value, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_ReplaceExistingTag), SettingsTag);
            ConsoleSettings.Add(CVar);
        }
        if (!CVar || CVar->GetInt() != Pair.Value)
        {
            Error = FString::Printf(TEXT("Cannot set %s to %d for the valley run."), Pair.Key, Pair.Value);
            return false;
        }
    }

    // Apply the component switches even on the first leg. A copied mesh can have different prepared defaults.
    if (Variant.IsEmpty() || WantedWind != WindDistance || bWantedRayTracing != bPlantsInRayTracing || WantedEnd != PlantEnd)
        for (const auto& Plant : Plants)
        {
            const int32 Distance = FMath::Min(WantedWind, Plant.WindLimit);
            if (auto* Component = Cast<UInstancedStaticMeshComponent>(Plant.Component.Get()))
                SetPlantDrawing(*Component, Distance, bWantedRayTracing, WantedEnd);
            else if (auto* Skin = Cast<UInstancedSkinnedMeshComponent>(Plant.Component.Get()))
            {
                Skin->SetTransformProvider(WantedWind > 0 ? Plant.Provider.Get() : nullptr);
                SetPlantDrawing(*Skin, Distance, bWantedRayTracing, WantedEnd);
            }
        }
    WindDistance = WantedWind;
    bPlantsInRayTracing = bWantedRayTracing;
    PlantEnd = WantedEnd;
    bMovingSun = Name != TEXT("sun-rest");
    Sun->SetActorRotation(OriginalSun);
    return true;
}

double UCValleyLoad::LegDuration(const FString& Leg)
{
    return LegSeconds.FindRef(Leg);
}

bool AUCValleyLoad::Run(const FString& Name, const FString& Setting, double Seconds, const FString& Out, bool bDiscard, bool bPictures, FString& Error)
{
    static const TSet<FString> Variants{TEXT("base"), TEXT("plants-100k"), TEXT("plants-1m"), TEXT("sun-rest"), TEXT("foliage-off"),
        TEXT("plants-no-rt"), TEXT("masked"), TEXT("wpo-50"), TEXT("wpo-200"), TEXT("no-wind"), TEXT("rt-mode-2"),
        TEXT("rt-radius-600"), TEXT("pool-512"), TEXT("pool-2048"), TEXT("shadows-high"), TEXT("tsr"),
        TEXT("plants-2km"), TEXT("plants-1km"), TEXT("plants-500m"), TEXT("sun-steps")};
    const double DefaultSeconds = UCValleyLoad::LegDuration(Name);
    if (bRunning || DefaultSeconds == 0 || !Variants.Contains(Setting) || !FMath::IsFinite(Seconds) || Seconds < 0 || Seconds > DefaultSeconds)
    {
        Error = TEXT("Use an idle valley, a known leg and variant, and seconds between zero and the leg's full duration.");
        return false;
    }
    const bool bRepose = Name == TEXT("repose");
    if ((bRepose && Setting != TEXT("plants-1m")) || (bPictures && (!bRepose || bDiscard)))
    {
        Error = TEXT("Re-pose needs plants-1m. Pictures need a dedicated re-pose pass.");
        return false;
    }
    if (!Source.IsValid() || !Sun.IsValid() || !GEngine || !GEngine->GameViewport || !GEngine->GameViewport->Viewport || !GDynamicRHI)
    {
        Error = TEXT("The prepared valley and a rendered game viewport must be present.");
        return false;
    }
    if (HasEnvironment(this))
    {
        Error = TEXT("A viewer environment is present or pending. Launch with -SCEnvironment=none -SCNoArchive.");
        return false;
    }
    if (!Camera.IsValid())
    {
        Player = GetWorld()->GetFirstPlayerController();
        if (!Player.IsValid() || !(Camera = GetWorld()->SpawnActor<ACameraActor>()).IsValid())
        {
            Error = TEXT("Cannot start the load test camera.");
            return false;
        }
        Camera->GetCameraComponent()->bConstrainAspectRatio = false;
        OldView = Player->GetViewTarget();
    }
    StartWarnings();
    if (!ApplyVariant(Setting, Error)) return false;

    ClearFlight();
    if (Name == TEXT("flight")) CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
    ++Pass;
    Leg = Name;
    Variant = Setting;
    bWarmup = bDiscard;
    Duration = Seconds > 0 ? Seconds : DefaultSeconds;
    OutDir = Out.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("ValleyLoad") / Variant / Leg : Out;
    End.Reset();
    Frames = FUCFrameTimes::CsvHeader;
    ReposeFrames = TEXT("tick,step,offset,wall_ms,game_ms,render_ms,gpu_ms\n");
    ReposeOrigin = GetActorTransform();
    ReposeStep = 0;
    ReposeOffset = INDEX_NONE;
    bReposePictures = bPictures;
    if (bReposePictures && !IFileManager::Get().MakeDirectory(*OutDir, true))
    {
        Error = TEXT("Cannot create the re-pose picture directory.");
        return false;
    }
    WallSamples.Reset();
    VideoMemory = 0;
    bVideoMemoryValid = false;
    Resolution = FIntRect(0, 0, 0, 0);
    PreviousStreamUs = LastWall = EndWall = NextWarningSample = StartWall = 0;
    SunHeldFrames = SunMovedFrames = 0;
    PoseCamera(0);
    Player->SetViewTarget(Camera.Get());
    SettleFrames = 0;
    SettleUntil = FPlatformTime::Seconds() + 2;
    bRunning = true;
    return true;
}

void AUCValleyLoad::PoseCamera(double Elapsed)
{
    FVector At = Data.ForestPoint;
    const FVector Inward = -At.GetSafeNormal2D();
    At += Inward * 300;
    FRotator Rotation = (-Inward).Rotation();
    double EyeCm = 170;
    if (Leg == TEXT("walk"))
    {
        const double Span = Data.SpanCm();
        const FVector2D Middle((Across - 1) * Span / 2, (Copies / Across - 1) * Span / 2);
        const FVector2D Point = Data.WalkPoint(FVector2D(At), Middle, WalkCmS * Elapsed);
        Rotation = FVector(Middle.X - At.X, Middle.Y - At.Y, 0).Rotation();
        At.X = Point.X;
        At.Y = Point.Y;
    }
    else if (Leg == TEXT("flight"))
    {
        At = FVector(MaxX - 2 * FUCValleyData::FlightTileCm + FlightCmS * Elapsed, 0, 0);
        EyeCm = 5000;
        Rotation.Pitch = -8;
    }
    else if (Leg == TEXT("edge") || Leg == TEXT("far"))
    {
        At = FVector(-Data.SpanCm() / 2 + 100, Data.MiddleRowY(Copies, Across, Data.SpanCm()), 0);
        Rotation = FRotator::ZeroRotator;
        if (Leg == TEXT("far"))
        {
            At.X -= 100000;
            EyeCm = 5000;
            Rotation.Pitch = -3;
        }
    }
    At.Z = Data.HeightCm(At.X, At.Y) + EyeCm;
    const FTransform Terrain = GetActorTransform();
    Camera->SetActorLocationAndRotation(Terrain.TransformPosition(At), Terrain.TransformRotation(Rotation.Quaternion()));
}

double AUCValleyLoad::Stream(double Now, double Elapsed)
{
    using FData = FUCValleyData;
    // Requests follow distance, even if a game-thread hitch makes several rows due together.
    const int32 Rows = FMath::Min(FlightRows, 2 + FMath::FloorToInt(Elapsed * FlightCmS / FData::FlightTileCm));
    while (Tiles.Num() < Rows * FlightColumns)
    {
        const int32 Row = Tiles.Num() / FlightColumns;
        FTile& Tile = Tiles.AddDefaulted_GetRef();
        Tile.Requested = StartWall + FMath::Max(0, Row - 1) * FData::FlightTileCm / FlightCmS;
    }
    if (NextTile == Tiles.Num()) return 0;

    const int32 Index = NextTile++;
    const int32 X = FMath::RoundToInt(MaxX * 10) + (Index / FlightColumns) * FData::FlightTileMm;
    const int32 Y = (Index % FlightColumns - FlightColumns / 2) * FData::FlightTileMm - FData::FlightTileMm / 2;
    const double Start = FPlatformTime::Seconds();
    FSCTerrainTile Posts = Data.FlightTile(X, Y);
    FData::SaltFlightBorder(Posts, Session, Pass);
    UStaticMesh* Mesh = SCTerrainTile::Build(Posts, this, MakeUniqueObjectName(this, UStaticMesh::StaticClass(), TEXT("ValleyFlight")));
    FTile& Record = Tiles[Index];
    Record.BuildMs = (FPlatformTime::Seconds() - Start) * 1000;
    if (Mesh)
    {
        auto& Component = NewPart<UUCValleyFlightMesh>(*this, FTransform(FVector(Posts.CentreMm) / 10));
        Component.SetStaticMesh(Mesh);
        SCTerrainTile::SetUp(Component, GroundMaterial);
        Component.RegisterComponent();
        Record.Mesh = &Component;
    }
    else
    {
        Warnings.Add(FString::Printf(TEXT("Flight tile %d could not be built."), Index));
    }
    return (FPlatformTime::Seconds() - Now) * 1000000;
}

void AUCValleyLoad::CheckDraws(double Now)
{
    for (int32 I = FirstPending; I < NextTile; ++I)
    {
        FTile& Tile = Tiles[I];
        if (Tile.DrawMs < 0 && Tile.Mesh.IsValid() && Tile.Mesh->GetLastRenderTimeOnScreen() > 0)
            Tile.DrawMs = (Now - Tile.Requested) * 1000;
        if (I == FirstPending && (Tile.DrawMs >= 0 || !Tile.Mesh.IsValid() || Now - Tile.Requested > 1)) ++FirstPending;
    }
}

FIntRect AUCValleyLoad::DrawnRect() const
{
    const ULocalPlayer* Local = Player.IsValid() ? Player->GetLocalPlayer() : nullptr;
    FSceneViewProjectionData Projection;
    if (Local && GEngine && GEngine->GameViewport && Local->GetProjectionData(GEngine->GameViewport->Viewport, Projection))
        return Projection.GetConstrainedViewRect();
    return FIntRect(0, 0, 0, 0);
}

void AUCValleyLoad::StartWarnings()
{
    if (bCapturingWarnings) return;
    Warnings.Reset();
    WarningLog.Messages.Reset();
    if (GLog) GLog->AddOutputDevice(&WarningLog);
    bCapturingWarnings = true;
}

void AUCValleyLoad::StopWarnings()
{
    if (!bCapturingWarnings) return;
    if (GLog) GLog->RemoveOutputDevice(&WarningLog);
    Warnings.Append(WarningLog.Messages);
    bCapturingWarnings = false;
}

void AUCValleyLoad::SampleWarnings()
{
    FCoreDelegates::FSeverityMessageMap Screen;
    FCoreDelegates::OnGetOnScreenMessages.Broadcast(Screen);
    for (const auto& [Severity, Message] : Screen)
        if (Severity != FCoreDelegates::EOnScreenMessageSeverity::Info) Warnings.Add(Message.ToString());
}

void AUCValleyLoad::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (Enable.GetValueOnGameThread() != 1)
    {
        Finish(TEXT("disabled"));
        Destroy();
        return;
    }
    if (!bRunning) return;
    if (!Camera.IsValid() || !Sun.IsValid() || !Source.IsValid())
    {
        Finish(TEXT("scene unloaded"));
        return;
    }
    if (HasEnvironment(this))
    {
        Finish(TEXT("viewer environment became present or pending"));
        return;
    }
    const double Now = FPlatformTime::Seconds();
    if (StartWall == 0)
    {
        ++SettleFrames;
        if (SettleFrames == 1) SampleWarnings();
        if (Now < SettleUntil || SettleFrames < 8) return;
        Resolution = DrawnRect();
        if (Resolution.Width() <= 0 || Resolution.Height() <= 0)
        {
            Finish(TEXT("no drawn viewport"));
            return;
        }
        StartWall = Now;
    }
    const double Elapsed = FMath::Min(Now - StartWall, Duration);
    CheckDraws(Now);
    if (EndWall > 0)
    {
        if (FirstPending == Tiles.Num() || Now - EndWall >= 1) Finish(TEXT("done"));
        return;
    }

    const double WallMs = FUCFrameTimes::WallInterval(Now, LastWall);
    const bool bRepose = Leg == TEXT("repose");
    if (WallMs > 0)
    {
        const FUCFrameTimes Times = FUCFrameTimes::Read(WallMs);
        Times.Append(Frames, WallSamples.Num(), 0, PreviousStreamUs, false, Elapsed);
        if (bRepose)
        {
            ReposeFrames += FString::Printf(TEXT("%d,%d,%d,%.3f,%.3f,%.3f,%.3f\n"), WallSamples.Num(), ReposeStep,
                ReposeOffset, Times.WallMs, Times.GameMs, Times.RenderMs, Times.GpuMs);
            if (ReposeOffset >= 0 && ++ReposeOffset > 10) ReposeOffset = INDEX_NONE;
        }
        WallSamples.Add(WallMs);
    }
    if (Elapsed >= NextWarningSample)
    {
        SampleWarnings();
        FRHIMemoryStats Memory;
        RHIGetMemoryStats(Memory);
        bVideoMemoryValid |= Memory.IsValid();
        VideoMemory = FMath::Max(VideoMemory, Memory.UsedLocal);
        NextWarningSample = Elapsed + 0.5;
    }
    if (bRepose && Elapsed < Duration && ReposeOffset == INDEX_NONE && Elapsed >= (ReposeStep + 1) * ReposeInterval)
    {
        ++ReposeStep;
        ReposeOffset = 0;
        const FQuat Turn(FVector::YAxisVector, FMath::DegreesToRadians(ReposeStep * ReposeDegrees));
        SetActorLocationAndRotation(ReposePivot + Turn.RotateVector(ReposeOrigin.GetLocation() - ReposePivot),
            Turn * ReposeOrigin.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
    }
    if (bMovingSun)
    {
        FRotator Direction = OriginalSun;
        const double Turned = Elapsed * SunDegreesPerSecond;
        Direction.Yaw += Variant == TEXT("sun-steps") ? FMath::FloorToDouble(Turned / SunStepDegrees) * SunStepDegrees : Turned;
        const FQuat Light = bRepose ? GetActorQuat() * ReposeOrigin.GetRotation().Inverse() * Direction.Quaternion() : Direction.Quaternion();
        const FRotator Before = Sun->GetActorRotation();
        Sun->SetActorRotation(Light);
        if (Elapsed > 0.0)
        {
            if (Sun->GetActorRotation().Equals(Before, 1e-8)) ++SunHeldFrames;
            else ++SunMovedFrames;
        }
    }
    PoseCamera(Elapsed);
    if (bReposePictures && (WallSamples.Num() == 1 || ReposeOffset >= 0))
    {
        const FString Name = ReposeOffset < 0 ? TEXT("baseline.png") : FString::Printf(TEXT("repose-%d-%02d.png"), ReposeStep, ReposeOffset);
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(OutDir / Name), false, false);
    }
    PreviousStreamUs = Leg == TEXT("flight") ? Stream(FPlatformTime::Seconds(), Elapsed) : 0;
    if (Elapsed >= Duration) EndWall = Now;
}

TSharedRef<FJsonObject> AUCValleyLoad::Status() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), true);
    O->SetBoolField(TEXT("running"), bRunning);
    O->SetStringField(TEXT("end"), End);
    O->SetStringField(TEXT("leg"), Leg);
    O->SetStringField(TEXT("variant"), Variant);
    O->SetNumberField(TEXT("requested_plants"), RequestedPlants);
    O->SetNumberField(TEXT("copies"), Copies);
    O->SetNumberField(TEXT("full_copies"), FullCopies);
    O->SetNumberField(TEXT("area"), FMath::Square(Data.SpanCm() / 100) * Copies);
    int32 FlightComponents = 0;
    for (const FTile& Tile : Tiles) FlightComponents += Tile.Mesh.IsValid();
    O->SetNumberField(TEXT("components"), double(Components + FlightComponents));
    O->SetNumberField(TEXT("primitives"), double(Primitives + FlightComponents));
    O->SetNumberField(TEXT("blocking"), double(Data.Counts.Blocking) * Copies);
    O->SetNumberField(TEXT("other_plants"), double(Data.Counts.OtherPlants) * FullCopies);
    O->SetNumberField(TEXT("cover"), double(Data.Counts.Cover) * FullCopies);
    O->SetNumberField(TEXT("rocks"), double(Data.Counts.Rocks) * Copies);
    return O;
}

bool AUCValleyLoad::Finish(const TCHAR* Reason)
{
    if (!bRunning) return true;
    SampleWarnings();
    bRunning = false;
    End = Reason;
    if (End == TEXT("done") && DrawnRect() != Resolution) End = TEXT("drawn viewport changed during the leg");
    const double SunDegrees = Sun.IsValid() ? FRotator::NormalizeAxis(Sun->GetActorRotation().Yaw - OriginalSun.Yaw) : 0.0;
    if (Leg == TEXT("repose"))
    {
        SetActorTransform(ReposeOrigin, false, nullptr, ETeleportType::TeleportPhysics);
        if (Sun.IsValid()) Sun->SetActorRotation(OriginalSun);
    }
    if (bWarmup)
    {
        ClearFlight();
        return true;
    }
    StopWarnings();
    auto O = Status();
    WallSamples.Sort();
    const auto Percentile = [&](double P) {
        return WallSamples.IsEmpty() ? 0 : WallSamples[FMath::CeilToInt(WallSamples.Num() * P) - 1];
    };
    O->SetNumberField(TEXT("p50"), Percentile(0.50));
    O->SetNumberField(TEXT("p95"), Percentile(0.95));
    O->SetNumberField(TEXT("p99"), Percentile(0.99));
    O->SetNumberField(TEXT("max"), Percentile(1.0));
    O->SetNumberField(TEXT("frames"), WallSamples.Num());
    if (bVideoMemoryValid) O->SetNumberField(TEXT("video_memory"), double(VideoMemory));
    else O->SetField(TEXT("video_memory"), MakeShared<FJsonValueNull>());
    auto Size = MakeShared<FJsonObject>();
    Size->SetNumberField(TEXT("x"), Resolution.Width());
    Size->SetNumberField(TEXT("y"), Resolution.Height());
    Size->SetNumberField(TEXT("min_x"), Resolution.Min.X);
    Size->SetNumberField(TEXT("min_y"), Resolution.Min.Y);
    O->SetObjectField(TEXT("resolution"), Size);
    auto Settings = MakeShared<FJsonObject>();
    for (const TCHAR* Name : {Foliage, WorldCache, MaterialMode, RtMode, RtRadius, Pool, ShadowQuality, Dlss, TEXT("r.AntiAliasingMethod"), TEXT("r.Nanite.MaxNodes"),
        TEXT("r.Shadow.Virtual.MaxPhysicalPages")})
        if (const auto* CVar = IConsoleManager::Get().FindConsoleVariable(Name)) Settings->SetNumberField(Name, CVar->GetInt());
    Settings->SetNumberField(TEXT("wpo_cm"), WindDistance);
    Settings->SetBoolField(TEXT("plants_ray_traced"), bPlantsInRayTracing);
    if (Leg == TEXT("repose"))
    {
        Settings->SetNumberField(TEXT("reposes"), ReposeStep);
        Settings->SetBoolField(TEXT("sun_shadows"), Sun.IsValid() && Sun->GetLightComponent()->CastShadows);
        for (const TCHAR* Name : {TEXT("r.HDR.EnableHDROutput"), TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("r.ShadowQuality")})
            if (const auto* CVar = IConsoleManager::Get().FindConsoleVariable(Name)) Settings->SetNumberField(Name, CVar->GetInt());
    }
    // As the components have it, -1 when they differ.
    TOptional<int32> CullEnd;
    for (const auto& Plant : Plants)
    {
        int32 EndCull;
        if (const auto* Component = Cast<UInstancedStaticMeshComponent>(Plant.Component.Get())) EndCull = Component->InstanceEndCullDistance;
        else if (const auto* Skin = Cast<UInstancedSkinnedMeshComponent>(Plant.Component.Get()))
        {
            int32 StartCull;
            Skin->GetCullDistances(StartCull, EndCull);
        }
        else continue;
        CullEnd = !CullEnd || *CullEnd == EndCull ? EndCull : -1;
    }
    Settings->SetNumberField(TEXT("plants_end_cm"), CullEnd.Get(0));
    Settings->SetNumberField(TEXT("sun_degrees"), SunDegrees);
    Settings->SetNumberField(TEXT("sun_held_frames"), SunHeldFrames);
    Settings->SetNumberField(TEXT("sun_moved_frames"), SunMovedFrames);
    O->SetObjectField(TEXT("settings"), Settings);

    int32 Late = 0;
    TArray<TSharedPtr<FJsonValue>> TileReports;
    for (int32 I = 0; I < Tiles.Num(); ++I)
    {
        const FTile& Tile = Tiles[I];
        auto Report = MakeShared<FJsonObject>();
        Report->SetNumberField(TEXT("row"), I / FlightColumns);
        Report->SetNumberField(TEXT("column"), I % FlightColumns);
        if (Tile.BuildMs >= 0) Report->SetNumberField(TEXT("build_ms"), Tile.BuildMs);
        else Report->SetField(TEXT("build_ms"), MakeShared<FJsonValueNull>());
        if (Tile.DrawMs >= 0) Report->SetNumberField(TEXT("draw_ms"), Tile.DrawMs);
        else Report->SetField(TEXT("draw_ms"), MakeShared<FJsonValueNull>());
        Late += Tile.DrawMs < 0 || Tile.DrawMs > 1000;
        TileReports.Add(MakeShared<FJsonValueObject>(Report));
    }
    O->SetNumberField(TEXT("late_tiles"), Late);
    O->SetArrayField(TEXT("tiles"), TileReports);
    TArray<FString> Messages = Warnings.Array();
    Messages.Sort();
    O->SetField(TEXT("warnings"), SCRpcJson::Strings(Messages));
    const bool bSaved = IFileManager::Get().MakeDirectory(*OutDir, true) &&
        FFileHelper::SaveStringToFile(Frames, *(OutDir / TEXT("frames.csv"))) &&
        (Leg != TEXT("repose") || FFileHelper::SaveStringToFile(ReposeFrames, *(OutDir / TEXT("repose.csv")))) &&
        FFileHelper::SaveStringToFile(SCRpcJson::Print(O), *(OutDir / TEXT("result.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    if (!bSaved) End = TEXT("cannot write results");
    ClearFlight();
    return bSaved;
}

void AUCValleyLoad::ClearFlight()
{
    for (const FTile& Tile : Tiles)
        if (Tile.Mesh.IsValid()) Tile.Mesh->DestroyComponent();
    Tiles.Reset();
    FirstPending = NextTile = 0;
}

void AUCValleyLoad::EndPlay(EEndPlayReason::Type Reason)
{
    Finish(TEXT("world ended"));
    StopWarnings();
    if (Player.IsValid() && Camera.IsValid() && Player->GetViewTarget() == Camera.Get())
    {
        APawn* Pawn = Player->GetPawn();
        Player->SetViewTarget(OldView.IsValid() ? OldView.Get() : Pawn);
    }
    if (Camera.IsValid()) Camera->Destroy();
    if (Source.IsValid())
    {
        Source->SetActorHiddenInGame(bSourceHidden);
        Source->SetActorEnableCollision(bSourceCollision);
    }
    if (Source.IsValid() && Sun.IsValid()) Sun->SetActorRotation(OriginalSun);
    for (auto* CVar : ConsoleSettings) CVar->Unset(ECVF_SetByTemp, SettingsTag);
    Super::EndPlay(Reason);
}

namespace
{
class FUCValleyRpc final : public ISCRpcExtension
{
    enum class EAction { Load, Run, Stop, Status };

public:
    void Routes(TMap<FString, FRoute>& Out) override
    {
        for (const auto& [Path, Action] : {TPair<const TCHAR*, EAction>{TEXT("/valley/load"), EAction::Load},
            {TEXT("/valley/run"), EAction::Run}, {TEXT("/valley/stop"), EAction::Stop}, {TEXT("/valley/status"), EAction::Status}})
        {
            Out.Add(Path, [Action](const TSharedPtr<FJsonObject>& Body, ISCRpcHost& Host, const ISCRpcHost::FReply& Reply) {
                if (Enable.GetValueOnGameThread() != 1) return Reply(ReplyError(TEXT("Set uc.Valley.Enable 1 to use the load test.")));
                UWorld* World = Host.World();
                if (!World || !World->IsGameWorld()) return Reply(ReplyError(TEXT("The load test needs a game world.")));
                auto* Scene = AUCValleyLoad::Find(World);
                FString Error;
                if (Action == EAction::Load)
                {
                    if (Scene) return Reply(ReplyError(TEXT("Stop the loaded valley before loading another.")));
                    const double Wanted = SCRpcArgs::Num(Body, TEXT("plants"), BasePlants);
                    if (!FMath::IsFinite(Wanted) || Wanted < 1 || Wanted > MAX_int32 || FMath::FloorToDouble(Wanted) != Wanted)
                        return Reply(ReplyError(TEXT("plants must be a positive integer.")));
                    const bool bMillion = SCRpcArgs::Str(Body, TEXT("variant")) == TEXT("plants-1m");
                    if (bMillion && Wanted != MillionPlants)
                        return Reply(ReplyError(TEXT("plants-1m requires plants=1000000.")));
                    FString Dir = SCRpcArgs::Str(Body, TEXT("dir"));
                    if (Dir.IsEmpty())
                    {
                        FString Scenario;
                        if (!FParse::Value(FCommandLine::Get(), TEXT("Scenario="), Scenario))
                            return Reply(ReplyError(TEXT("Supply the valley files' directory in dir.")));
                        Dir = FPaths::ProjectDir() / TEXT("../out/valley") / Scenario;
                    }
                    Scene = World->SpawnActor<AUCValleyLoad>();
                    if (!Scene) return Reply(ReplyError(TEXT("Cannot spawn the valley load scene.")));
                    if (!Scene->Load(Dir, int32(Wanted), bMillion, Error))
                    {
                        Scene->Destroy();
                        return Reply(ReplyError(Error));
                    }
                }
                if (Action == EAction::Run)
                {
                    if (!Scene) return Reply(ReplyError(TEXT("Load the valley first.")));
                    if (!Scene->Run(SCRpcArgs::Str(Body, TEXT("leg")), SCRpcArgs::Str(Body, TEXT("variant"), TEXT("base")),
                        SCRpcArgs::Num(Body, TEXT("seconds"), 0), SCRpcArgs::Str(Body, TEXT("out")), SCRpcArgs::Flag(Body, TEXT("warmup"), false),
                        SCRpcArgs::Flag(Body, TEXT("pictures"), false), Error))
                        return Reply(ReplyError(Error));
                }
                if (Action == EAction::Stop && Scene)
                {
                    const bool bSaved = Scene->Finish(TEXT("stopped"));
                    Scene->Destroy();
                    if (!bSaved) return Reply(ReplyError(TEXT("Cannot write the results.")));
                    Scene = nullptr;
                }
                if (Scene) return Reply(Scene->Status());
                auto O = MakeShared<FJsonObject>();
                O->SetBoolField(TEXT("ok"), true);
                O->SetBoolField(TEXT("running"), false);
                return Reply(O);
            });
        }
    }
};
}

void UCValleyLoad::RegisterRpc() { SCRpcExtensions::Add(TEXT("ValleyLoad"), MakeShared<FUCValleyRpc>()); }
void UCValleyLoad::UnregisterRpc() { SCRpcExtensions::Remove(TEXT("ValleyLoad")); }
