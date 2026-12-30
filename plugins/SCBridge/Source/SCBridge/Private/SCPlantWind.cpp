#include "SCPlantWind.h"
#include "SCVehicle.h"
#include "SCViewerPawn.h"
#include "SCViewerSubsystem.h"

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Scalability.h"

namespace
{
const FName PlantShadowTag(TEXT("SCPlantShadows"));
TSet<const UObject*> PlantShadowOwners;
FDelegateHandle ShadowQualityChanged;

void SetPlantShadows(bool bActive)
{
    static constexpr struct { const TCHAR* Name; float Bias; } Settings[] = {
        {TEXT("r.Shadow.NaniteLODBias"), 3.5f},
        {TEXT("r.Shadow.Virtual.ResolutionLodBiasDirectional"), -.5f},
    };
    for (const auto& Setting : Settings)
        if (auto* CVar = IConsoleManager::Get().FindConsoleVariable(Setting.Name))
        {
            // Removing our tag reveals the current engine or user setting, including changes made while here.
            CVar->Unset(ECVF_SetByTemp, PlantShadowTag);
            if (bActive && CVar->GetFloat() < Setting.Bias)
                CVar->Set(Setting.Bias, ECVF_SetByTemp, PlantShadowTag);
        }
}

UMaterialParameterCollectionInstance* Collection(UWorld& World)
{
    auto* MPC = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/SCBridge/Materials/MPC_SCWind.MPC_SCWind"));
    return MPC ? World.GetParameterCollectionInstance(MPC) : nullptr;
}

void ForPlants(UWorld& World, TFunctionRef<void(UInstancedSkinnedMeshComponent&, UAnimSequenceTransformProviderDataInstance&)> Visit)
{
    for (TActorIterator<AActor> Actor(&World); Actor; ++Actor)
    {
        TInlineComponentArray<UInstancedSkinnedMeshComponent*> Components(*Actor);
        for (auto* Component : Components)
            if (Component->ComponentHasTag(SCPlantWind::Tag))
                if (auto* Provider = Cast<UAnimSequenceTransformProviderDataInstance>(Component->GetTransformProvider()))
                    Visit(*Component, *Provider);
    }
}

void SetWind(const TArray<FString>& Args, UWorld* World)
{
    float Speed;
    if (!World || Args.IsEmpty() || Args.Num() > 2 || !LexTryParseString(Speed, *Args[0]) || !FMath::IsFinite(Speed)) return;
    FLinearColor Wind = SCPlantWind::Read(*World);
    const FVector Previous(Wind.R, Wind.G, 0.);
    Wind.A = FMath::Clamp(Speed, 0.f, SCPlantWind::MaxSpeed);
    if (Args.Num() == 2)
    {
        float Degrees;
        if (!LexTryParseString(Degrees, *Args[1]) || !FMath::IsFinite(Degrees)) return;
        const double Angle = FMath::DegreesToRadians(double(Degrees));
        Wind.R = float(FMath::Cos(Angle));
        Wind.G = float(FMath::Sin(Angle));
        Wind.B = 0.f;
    }
    SCPlantWind::Set(*World, Wind);
    const FVector Direction = FVector(Wind.R, Wind.G, 0.).GetSafeNormal();
    const bool bTurned = !Previous.GetSafeNormal().Equals(Direction);
    TSet<UAnimSequenceTransformProviderDataInstance*> Updated;
    ForPlants(*World, [&](UInstancedSkinnedMeshComponent& Component, UAnimSequenceTransformProviderDataInstance& Provider) {
        if (!Updated.Contains(&Provider))
        {
            Updated.Add(&Provider);
            for (int32 Index = 0; Index < SCPlantWind::Directions * SCPlantWind::Phases; ++Index)
                Provider.SetBlendSpacePosition(Index, 0, FVector2f(Wind.A * (100.f / SCPlantWind::MaxSpeed), 0.f));
        }
        if (!bTurned) return;
        const auto& Data = Component.GetInstanceCustomData();
        for (int32 Index = 0; Index < Component.GetInstanceCount(); ++Index)
        {
            const auto Id = Component.GetInstanceId(Index);
            FTransform Transform;
            if (Data.IsValidIndex(Index * 4 + 2) && Component.GetInstanceTransform(Id, Transform, true))
                Component.SetInstanceAnimationIndex(Id, SCPlantWind::Track(Transform, Direction, Data[Index * 4 + 2]));
        }
    });
    UE_LOGF(LogTemp, Display, "SC_PLANT_WIND speed_mps=%.2f direction=(%.3f,%.3f) providers=%d",
        Wind.A, Direction.X, Direction.Y, Updated.Num());
}

void FreezeWind(const TArray<FString>& Args, UWorld* World)
{
    if (!World || Args.Num() != 1) return;
    const float Rate = Args[0] == TEXT("1") ? 0.f : 1.f;
    TSet<UAnimSequenceTransformProviderDataInstance*> Updated;
    ForPlants(*World, [&](UInstancedSkinnedMeshComponent&, UAnimSequenceTransformProviderDataInstance& Provider) {
        if (Updated.Contains(&Provider)) return;
        Updated.Add(&Provider);
        for (int32 Index = 0; Index < SCPlantWind::Directions * SCPlantWind::Phases; ++Index)
            Provider.SetPlayRate(Index, 0, Rate);
    });
}

void SetEndDistance(const TArray<FString>& Args, UWorld* World)
{
    double Metres;
    if (!World || Args.Num() != 1 || !LexTryParseString(Metres, *Args[0]) ||
        !FMath::IsFinite(Metres) || Metres < 0. || Metres > MAX_int32 / 100.) return;
    const int32 Centimetres = FMath::RoundToInt32(Metres * 100.);
    int32 Count = 0;
    ForPlants(*World, [&](UInstancedSkinnedMeshComponent& Component, UAnimSequenceTransformProviderDataInstance&) {
        Component.SetCullDistances(0, Centimetres);
        ++Count;
    });
    UE_LOGF(LogTemp, Display, "SC_PLANT_END_DISTANCE end_cm=%d components=%d", Centimetres, Count);
}

void AuditWind(const TArray<FString>&, UWorld* World)
{
    if (!World) return;
    int32 Woody = 0, Cover = 0, Contact = 0, UnexpectedCollision = 0, MissingTracks = 0;
    for (TActorIterator<AActor> Actor(World); Actor; ++Actor)
    {
        if (!Actor->ActorHasTag(SCPlantWind::Tag)) continue;
        TInlineComponentArray<UPrimitiveComponent*> Components(*Actor);
        for (const auto* Component : Components)
        {
            if (Component->ComponentHasTag(TEXT("SCGameCollision")))
            {
                ++Contact;
                UnexpectedCollision += Component->GetCollisionProfileName() != TEXT("BlockAll");
                continue;
            }
            UnexpectedCollision += Component->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
            if (const auto* Skinned = Cast<UInstancedSkinnedMeshComponent>(Component))
            {
                if (Skinned->ComponentHasTag(SCPlantWind::CoverTag)) Cover += Skinned->GetInstanceCount();
                else Woody += Skinned->GetInstanceCount();
                if (!Skinned->GetTransformProvider() || !Skinned->GetSkinnedAsset()) ++MissingTracks;
            }
        }
    }
    UE_LOGF(LogTemp, Display, "SC_PLANT_AUDIT woody=%d skinned_cover=%d contact=%d collision_errors=%d missing_tracks=%d",
        Woody, Cover, Contact, UnexpectedCollision, MissingTracks);
}

void Sun(const TArray<FString>& Args, UWorld* World)
{
    double Elevation, Heading;
    if (!World || Args.Num() != 2 || !LexTryParseString(Elevation, *Args[0]) || !LexTryParseString(Heading, *Args[1])
        || !FMath::IsFinite(Elevation) || !FMath::IsFinite(Heading)) return;
    for (TActorIterator<ADirectionalLight> Light(World); Light; ++Light)
        if (!Light->IsHidden())
        {
            Light->SetActorRotation(FRotator(-Elevation, Heading, 0.));
            break;
        }
}

void Lens(const TArray<FString>& Args, UWorld* World)
{
    float Fov;
    if (!World || Args.Num() != 1 || !LexTryParseString(Fov, *Args[0]) || Fov < 15.f || Fov > 120.f) return;
    if (auto* Viewer = USCViewerSubsystem::Get(World))
        if (auto* Pawn = Viewer->GetViewerPawn()) Pawn->Camera->SetFieldOfView(Fov);
}

void ShowShip(const TArray<FString>& Args, UWorld* World)
{
    if (!World || Args.Num() != 1) return;
    if (auto* Viewer = USCViewerSubsystem::Get(World))
        if (auto* Ship = Viewer->GetVehicle()) Ship->SetActorHiddenInGame(Args[0] == TEXT("0"));
}

FAutoConsoleCommandWithWorldAndArgs WindCommand(TEXT("sc.PlantWind"), TEXT("Set plant wind in m/s, optionally with a heading in degrees."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetWind));
FAutoConsoleCommandWithWorldAndArgs FreezeCommand(TEXT("sc.PlantWind.Freeze"), TEXT("Freeze (1) or resume (0) plant bones."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FreezeWind));
FAutoConsoleCommandWithWorldAndArgs EndDistanceCommand(TEXT("sc.PlantWind.EndDistance"), TEXT("Set the skinned plant cull end in metres (0 for unlimited)."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetEndDistance));
FAutoConsoleCommandWithWorldAndArgs AuditCommand(TEXT("sc.PlantWind.Audit"), TEXT("Count prepared plant instances and contact holders."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&AuditWind));
FAutoConsoleCommandWithWorldAndArgs SunCommand(TEXT("sc.PlantWind.Sun"), TEXT("Aim the scene sun for a wind shot, using elevation and heading."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Sun));
FAutoConsoleCommandWithWorldAndArgs LensCommand(TEXT("sc.PlantWind.Lens"), TEXT("Set the viewer field of view for a wind shot."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Lens));
FAutoConsoleCommandWithWorldAndArgs ShowShipCommand(TEXT("sc.PlantWind.ShowShip"), TEXT("Set the parked ship's visibility for a wind shot."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ShowShip));
}

void SCPlantWind::BeginShadows(const UObject& Owner)
{
    const bool bFirst = PlantShadowOwners.IsEmpty();
    PlantShadowOwners.Add(&Owner);
    if (!bFirst) return;
    SetPlantShadows(true);
    ShadowQualityChanged = Scalability::OnScalabilitySettingsChanged.AddLambda(
        [ShadowQuality = Scalability::GetQualityLevels().ShadowQuality](const Scalability::FQualityLevels& Levels) mutable {
            if (ShadowQuality == Levels.ShadowQuality) return;
            ShadowQuality = Levels.ShadowQuality;
            SetPlantShadows(true);
        });
}

void SCPlantWind::EndShadows(const UObject& Owner)
{
    if (!PlantShadowOwners.Remove(&Owner) || !PlantShadowOwners.IsEmpty()) return;
    Scalability::OnScalabilitySettingsChanged.Remove(ShadowQualityChanged);
    SetPlantShadows(false);
}

FLinearColor SCPlantWind::Read(UWorld& World)
{
    FLinearColor Wind(1.f, 0.f, 0.f, Breeze);
    if (auto* Values = Collection(World)) Values->GetVectorParameterValue(TEXT("Wind"), Wind);
    return Wind;
}

void SCPlantWind::Set(UWorld& World, FLinearColor Wind)
{
    if (auto* Values = Collection(World)) Values->SetVectorParameterValue(TEXT("Wind"), Wind);
}

float SCPlantWind::Phase(FVector WorldPoint, FVector WindDirection, float InstancePhase)
{
    constexpr double GustSpeedCm = 800.;
    const double DelayCycles = FVector::DotProduct(WorldPoint, WindDirection) / (GustSpeedCm * PeriodSeconds);
    const double Phase = -DelayCycles + .18 * InstancePhase;
    return float(Phase - FMath::FloorToDouble(Phase));
}

int32 SCPlantWind::Track(const FTransform& WorldTransform, FVector WindDirection, float InstancePhase)
{
    const FVector LocalWind = WorldTransform.InverseTransformVectorNoScale(WindDirection);
    const int32 Heading = FMath::RoundToInt(FMath::Atan2(LocalWind.Y, LocalWind.X) * Directions / (2. * UE_DOUBLE_PI));
    const int32 PhaseIndex = FMath::RoundToInt(Phase(WorldTransform.GetLocation(), WindDirection, InstancePhase) * Phases) % Phases;
    return ((Heading + Directions) % Directions) * Phases + PhaseIndex;
}
