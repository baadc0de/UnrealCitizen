// WP-N1b: the toy session's debug view (UCSimDebugActor.h).
#include "Sim/UCSimDebugActor.h"
#include "Sim/UCSimSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AUCSimDebugActor::AUCSimDebugActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork; // after the latch and the movers: shows this frame's latched state
    Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    Root->SetMobility(EComponentMobility::Movable);
    RootComponent = Root;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    for (int32 I = 0; I < 2; ++I)
    {
        Bodies[I] = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Body%d"), I + 1));
        Bodies[I]->SetupAttachment(Root);
        Bodies[I]->SetMobility(EComponentMobility::Movable);
        Bodies[I]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Bodies[I]->SetRelativeScale3D(FVector(0.2));
        if (Cube.Succeeded()) Bodies[I]->SetStaticMesh(Cube.Object);
        Labels[I] = CreateDefaultSubobject<UTextRenderComponent>(*FString::Printf(TEXT("Label%d"), I + 1));
        Labels[I]->SetupAttachment(Root);
        Labels[I]->SetRelativeLocation(FVector(0, I == 0 ? -60.0 : 60.0, 30));
        Labels[I]->SetHorizontalAlignment(EHTA_Center);
        Labels[I]->SetWorldSize(8.f);
        Labels[I]->SetTextRenderColor(I == 0 ? FColor(120, 200, 255) : FColor(255, 190, 90));
    }
}

void AUCSimDebugActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UUCSimSubsystem* Sim = UUCSimSubsystem::Get(this);
    if (!Sim || !Sim->GetSession()) return;
    const uint64 Now = Sim->GetSession()->NowNs();
    double X[2];
    if (!UCSimInterp::At(Sim->History(), Now > DisplayDelayNs ? Now - DisplayDelayNs : 0, X, ShownTick)) return;
    const FUCSimView& V = Sim->View();
    for (int32 I = 0; I < 2; ++I)
    {
        ShownXMm[I] = X[I];
        // Body 1 on the left rail, body 2 on the right; frame-local X (mm) to centimetres.
        const FVector At(X[I] * 0.1 * Scale, I == 0 ? -60.0 : 60.0, 0);
        Bodies[I]->SetRelativeLocation(At);
        Labels[I]->SetRelativeLocation(At + FVector(0, 0, 30));
        const FUCSimBodyView* B = V.Bodies.IsValidIndex(I) ? &V.Bodies[I] : nullptr;
        Labels[I]->SetText(FText::FromString(B ? FString::Printf(TEXT("body %lld  tick %lld\nx %.0f mm  v %lld mm/s\nseat %lld"), B->Entity, V.Tick, X[I], B->VxMmS,
                                                                 B->SeatOwner)
                                              : FString()));
    }
}
