// WP-N1b: the frame's two integration points for an application's simulation session (docs/04-persistent-universe.md
// section 3, "Clock and frame"; docs/pu/studies/astra-ffi-review.md section 4.2). UnrealCitizen registers its ucsim
// session here from its module's StartupModule; the shared plugin knows nothing of the session or its library.
//   Latch   TG_PrePhysics, ahead of every vehicle (its lifts, seats and doors move in its tick) and every pawn and its
//           movement component: one simulation publication is latched for the frame's movement.
//   Sample  TG_PostPhysics, after those (a character movement's deferred post-physics update included) and before the
//           camera manager updates: the final frame-relative poses of the frame are sampled.
// Without a registered hook nothing is created (the viewer registers none).
#pragma once
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "SCSimTickHooks.generated.h"

class AActor;
class ULevel;

/** What an application runs at the two points, for one game or PIE world (each PIE client has its own). */
class ISCSimTickHook
{
public:
    virtual ~ISCSimTickHook() = default;
    virtual void Latch(UWorld& World, float DeltaSeconds) = 0;
    virtual void Sample(UWorld& World, float DeltaSeconds) = 0;
};

namespace SCSimTickHooks
{
/** Register before worlds are created (module startup); called in registration order. */
SCBRIDGE_API void Add(FName Name, TSharedRef<ISCSimTickHook> Hook);
SCBRIDGE_API void Remove(FName Name);
SCBRIDGE_API TArray<TSharedRef<ISCSimTickHook>> All();
} // namespace SCSimTickHooks

class USCSimTickSubsystem;

/** One of the two tick functions (game thread, ticks while paused). */
struct FSCSimTickFunction : public FTickFunction
{
    TWeakObjectPtr<USCSimTickSubsystem> Owner;
    bool bLatch = true;
    virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread,
                             const FGraphEventRef& MyCompletionGraphEvent) override;
    virtual FString DiagnosticMessage() override;
    virtual FName DiagnosticContext(bool bDetailed) override;
};

/** The two tick functions of a game or PIE world and their prerequisites on the world's movers (vehicles, pawns and
 *  their movement components, bound as they spawn or stream in). */
UCLASS()
class SCBRIDGE_API USCSimTickSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;

    const FTickFunction& LatchTick() const { return Latch; }
    const FTickFunction& SampleTick() const { return Sample; }
    /** Movers bound so far (still alive). */
    int32 BoundCount() const;
    /** Whether the latch runs ahead of and the sample after this actor (and its movement component). */
    bool IsBound(const AActor* Actor) const;
    /** The kinds of actor whose movement the two points bracket. */
    static bool IsMover(const AActor* Actor);

    void Run(bool bLatch, float DeltaSeconds);

protected:
    virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
    void Bind(AActor* Actor);
    void Unbind(AActor* Actor);
    void LevelAdded(ULevel* Level, UWorld* World);
    UFUNCTION()
    void ActorEnded(AActor* Actor, EEndPlayReason::Type Reason);

    FSCSimTickFunction Latch;
    FSCSimTickFunction Sample;
    TArray<TWeakObjectPtr<AActor>> Bound;
    FDelegateHandle SpawnHandle, LevelHandle;
};
