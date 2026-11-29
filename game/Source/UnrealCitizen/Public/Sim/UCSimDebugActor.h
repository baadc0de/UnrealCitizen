// WP-N1b: a debug view of the toy session: its two bodies as cubes on a rail through the actor (the toy frame's X along
// the actor's X, frame-local millimetres to centimetres times Scale), placed from the latched publications at display
// time (two ticks behind the session clock, linear between the bracketing publications), with a label of each body's
// tick, position, velocity and seat occupant. Its transform is the only Unreal placement: nothing goes back to the session.
#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "UCSimDebugActor.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;

UCLASS(Transient, NotPlaceable)
class UNREALCITIZEN_API AUCSimDebugActor : public AActor
{
    GENERATED_BODY()
public:
    AUCSimDebugActor();
    virtual void Tick(float DeltaSeconds) override;

    double Scale = 1.0;
    /** How far behind the session clock the bodies are shown (ns). */
    uint64 DisplayDelayNs = 2 * 16666666ull;
    /** The last shown positions (mm) and fractional tick, for tests and /sim/state. */
    double ShownXMm[2] = {0, 0};
    double ShownTick = 0;

private:
    UPROPERTY() TObjectPtr<USceneComponent> Root;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Bodies[2];
    UPROPERTY() TObjectPtr<UTextRenderComponent> Labels[2];
};
