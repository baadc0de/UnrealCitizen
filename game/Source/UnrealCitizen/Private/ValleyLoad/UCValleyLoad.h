#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/OutputDevice.h"
#include "UCValleyData.h"
#include "UCValleyLoad.generated.h"

class ACameraActor;
class ADirectionalLight;
class APlayerController;
class FJsonObject;
class IConsoleVariable;
class UMaterialInterface;
class UTransformProviderData;

struct FUCValleyWarningLog : FOutputDevice
{
    FCriticalSection Mutex;
    TSet<FString> Messages;

    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
    virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Level, const FName& Category) override;
};

namespace UCValleyLoad
{
void RegisterRpc();
void UnregisterRpc();
double LegDuration(const FString& Leg);
}

UCLASS(Transient)
class UUCValleyFlightMesh : public UStaticMeshComponent
{
    GENERATED_BODY()

    virtual FPrimitiveSceneProxy* CreateStaticMeshSceneProxy(Nanite::FMaterialAudit& Materials, bool bNanite) override;
};

UCLASS(Transient, NotPlaceable)
class AUCValleyLoad : public AActor
{
    GENERATED_BODY()

public:
    AUCValleyLoad();
    static AUCValleyLoad* Find(UWorld* World);
    bool Load(const FString& Dir, int32 Plants, bool bMillionPlants, FString& Error);
    bool Run(const FString& Leg, const FString& Variant, double Seconds, const FString& Out, bool bWarmup, bool bPictures, FString& Error);
    bool Finish(const TCHAR* Reason);
    bool IsRunning() const { return bRunning; }
    TSharedRef<FJsonObject> Status() const;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(EEndPlayReason::Type Reason) override;

private:
    struct FTile
    {
        double Requested = 0;
        double BuildMs = -1;
        double DrawMs = -1;
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
    };

    FUCValleyData Data;
    TWeakObjectPtr<AActor> Source;
    TWeakObjectPtr<AActor> OldView;
    TWeakObjectPtr<APlayerController> Player;
    TWeakObjectPtr<ACameraActor> Camera;
    TWeakObjectPtr<ADirectionalLight> Sun;
    UPROPERTY() TObjectPtr<UMaterialInterface> GroundMaterial;
    FRotator OriginalSun = FRotator::ZeroRotator;
    int32 SunHeldFrames = 0, SunMovedFrames = 0;
    bool bSourceHidden = false, bSourceCollision = true;
    bool bRunning = false, bMovingSun = true, bWarmup = false, bCapturingWarnings = false;
    bool bMillionPlantLoad = false;
    int32 RequestedPlants = 0, Copies = 0, Across = 0, FullCopies = 0;
    int64 Components = 0, Primitives = 0;
    double MaxX = 0;
    double PreviousStreamUs = 0;
    int32 WindDistance = 10000;
    bool bPlantsInRayTracing = true;
    /** Distance from the camera at which every plant ends, cm; 0 = none. */
    int32 PlantEnd = 0;
    struct FPlant
    {
        TWeakObjectPtr<UMeshComponent> Component;
        int32 WindLimit = MAX_int32;
        TWeakObjectPtr<UTransformProviderData> Provider;
    };
    TArray<FPlant> Plants;

    FString Leg, Variant, OutDir, End, Frames;
    FString ReposeFrames;
    FTransform ReposeOrigin;
    int32 ReposeStep = 0, ReposeOffset = INDEX_NONE;
    bool bReposePictures = false;
    double Duration = 0, StartWall = 0, LastWall = 0, EndWall = 0, NextWarningSample = 0;
    double SettleUntil = 0;
    int32 SettleFrames = 0;
    FGuid Session = FGuid::NewGuid();
    uint32 Pass = 0;
    uint64 VideoMemory = 0;
    bool bVideoMemoryValid = false;
    FIntRect Resolution = FIntRect(0, 0, 0, 0);
    TArray<double> WallSamples;
    TSet<FString> Warnings;
    FUCValleyWarningLog WarningLog;
    TSet<IConsoleVariable*> ConsoleSettings;
    TArray<FTile> Tiles;
    int32 NextTile = 0;
    int32 FirstPending = 0;

    bool ApplyVariant(const FString& Name, FString& Error);
    void PoseCamera(double Elapsed);
    double Stream(double Now, double Elapsed);
    void CheckDraws(double Now);
    FIntRect DrawnRect() const;
    void StartWarnings();
    void StopWarnings();
    void SampleWarnings();
    void ClearFlight();
};
