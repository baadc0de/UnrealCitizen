// WP-N1b: the registry of simulation tick hooks and the per-world latch / sample tick functions (SCSimTickHooks.h).
#include "SCSimTickHooks.h"
#include "SCVehicle.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCSimTick, Log, All);

namespace
{
struct FNamedHook
{
    FName Name;
    TSharedRef<ISCSimTickHook> Hook;
};
TArray<FNamedHook>& Hooks()
{
    static TArray<FNamedHook> Registered;
    return Registered;
}

/** The tick functions a mover's movement runs in: its own and its movement component's (with a character movement's
 *  deferred post-physics update, which only the sample needs to follow). */
void MoverTicks(AActor* Actor, TArray<FTickFunction*>& Out, bool bWithPostPhysics)
{
    Out.Add(&Actor->PrimaryActorTick);
    if (const APawn* Pawn = Cast<APawn>(Actor))
        if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
        {
            Out.Add(&Movement->PrimaryComponentTick);
            if (bWithPostPhysics)
                if (UCharacterMovementComponent* Character = Cast<UCharacterMovementComponent>(Movement)) Out.Add(&Character->PostPhysicsTickFunction);
        }
}
} // namespace

namespace SCSimTickHooks
{
void Add(FName Name, TSharedRef<ISCSimTickHook> Hook)
{
    Remove(Name);
    Hooks().Add({Name, Hook});
}
void Remove(FName Name) { Hooks().RemoveAll([Name](const FNamedHook& H) { return H.Name == Name; }); }
TArray<TSharedRef<ISCSimTickHook>> All()
{
    TArray<TSharedRef<ISCSimTickHook>> Out;
    for (const FNamedHook& H : Hooks()) Out.Add(H.Hook);
    return Out;
}
} // namespace SCSimTickHooks

void FSCSimTickFunction::ExecuteTick(float DeltaTime, ELevelTick, ENamedThreads::Type, const FGraphEventRef&)
{
    if (USCSimTickSubsystem* S = Owner.Get()) S->Run(bLatch, DeltaTime);
}
FString FSCSimTickFunction::DiagnosticMessage() { return bLatch ? TEXT("SCSim latch (TG_PrePhysics)") : TEXT("SCSim sample (TG_PostPhysics)"); }
FName FSCSimTickFunction::DiagnosticContext(bool) { return bLatch ? FName(TEXT("SCSimLatch")) : FName(TEXT("SCSimSample")); }

bool USCSimTickSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    return !Hooks().IsEmpty() && Super::ShouldCreateSubsystem(Outer);
}
bool USCSimTickSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}
bool USCSimTickSubsystem::IsMover(const AActor* Actor)
{
    return Actor && (Actor->IsA<ASCVehicle>() || Actor->IsA<APawn>());
}

void USCSimTickSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    for (FSCSimTickFunction* F : {&Latch, &Sample})
    {
        F->Owner = this;
        F->bCanEverTick = true;
        F->bStartWithTickEnabled = true;
        F->bTickEvenWhenPaused = true; // publications keep arriving while the game is paused
        F->bRunOnAnyThread = false;
    }
    Latch.bLatch = true;
    Latch.TickGroup = Latch.EndTickGroup = TG_PrePhysics;
    Latch.bHighPriority = true;
    Sample.bLatch = false;
    Sample.TickGroup = Sample.EndTickGroup = TG_PostPhysics;
    Latch.RegisterTickFunction(InWorld.PersistentLevel);
    Sample.RegisterTickFunction(InWorld.PersistentLevel);
    for (TActorIterator<AActor> It(&InWorld); It; ++It) Bind(*It);
    SpawnHandle = InWorld.AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateUObject(this, &USCSimTickSubsystem::Bind));
    LevelHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &USCSimTickSubsystem::LevelAdded);
    UE_LOG(LogSCSimTick, Log, TEXT("SCSIM_TICK world=%s hooks=%d movers=%d"), *InWorld.GetName(), Hooks().Num(), BoundCount());
}

void USCSimTickSubsystem::Deinitialize()
{
    if (UWorld* W = GetWorld(); W && SpawnHandle.IsValid()) W->RemoveOnActorSpawnedHandler(SpawnHandle);
    SpawnHandle.Reset();
    FWorldDelegates::LevelAddedToWorld.Remove(LevelHandle);
    LevelHandle.Reset();
    for (const TWeakObjectPtr<AActor>& A : TArray<TWeakObjectPtr<AActor>>(Bound))
        if (AActor* Actor = A.Get()) Unbind(Actor);
    Bound.Reset();
    if (Latch.IsTickFunctionRegistered()) Latch.UnRegisterTickFunction();
    if (Sample.IsTickFunctionRegistered()) Sample.UnRegisterTickFunction();
    Latch.Owner = Sample.Owner = nullptr;
    Super::Deinitialize();
}

void USCSimTickSubsystem::LevelAdded(ULevel* Level, UWorld* World)
{
    if (!Level || World != GetWorld()) return;
    for (AActor* Actor : Level->Actors) Bind(Actor);
}

void USCSimTickSubsystem::Bind(AActor* Actor)
{
    if (!IsMover(Actor) || IsBound(Actor)) return;
    TArray<FTickFunction*> Before, After;
    MoverTicks(Actor, Before, false);
    MoverTicks(Actor, After, true);
    for (FTickFunction* T : Before) T->AddPrerequisite(this, Latch);
    for (FTickFunction* T : After) Sample.AddPrerequisite(T == &Actor->PrimaryActorTick ? static_cast<UObject*>(Actor) : Cast<APawn>(Actor)->GetMovementComponent(), *T);
    Actor->OnEndPlay.AddUniqueDynamic(this, &USCSimTickSubsystem::ActorEnded);
    Bound.Add(Actor);
}

void USCSimTickSubsystem::Unbind(AActor* Actor)
{
    TArray<FTickFunction*> Before, After;
    MoverTicks(Actor, Before, false);
    MoverTicks(Actor, After, true);
    for (FTickFunction* T : Before) T->RemovePrerequisite(this, Latch);
    for (FTickFunction* T : After) Sample.RemovePrerequisite(T == &Actor->PrimaryActorTick ? static_cast<UObject*>(Actor) : Cast<APawn>(Actor)->GetMovementComponent(), *T);
    Actor->OnEndPlay.RemoveDynamic(this, &USCSimTickSubsystem::ActorEnded);
    Bound.RemoveAll([Actor](const TWeakObjectPtr<AActor>& A) { return !A.IsValid() || A.Get() == Actor; });
}

void USCSimTickSubsystem::ActorEnded(AActor* Actor, EEndPlayReason::Type) { if (Actor) Unbind(Actor); }

int32 USCSimTickSubsystem::BoundCount() const
{
    int32 N = 0;
    for (const TWeakObjectPtr<AActor>& A : Bound) N += A.IsValid();
    return N;
}
bool USCSimTickSubsystem::IsBound(const AActor* Actor) const
{
    return Actor && Bound.ContainsByPredicate([Actor](const TWeakObjectPtr<AActor>& A) { return A.Get() == Actor; });
}

void USCSimTickSubsystem::Run(bool bLatch, float DeltaSeconds)
{
    UWorld* W = GetWorld();
    if (!W) return;
    for (const FNamedHook& H : TArray<FNamedHook>(Hooks()))
    {
        if (bLatch) H.Hook->Latch(*W, DeltaSeconds);
        else H.Hook->Sample(*W, DeltaSeconds);
    }
}
