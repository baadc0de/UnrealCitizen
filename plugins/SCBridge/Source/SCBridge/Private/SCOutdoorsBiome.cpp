// Optional archive-built ground and scatter over the viewer's plain outdoors.
#include "SCOutdoors.h"
#include "SCBiomePatch.h"
#include "SCImport.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"

TConstArrayView<FSCOutdoorsBiome> FSCOutdoors::Biomes()
{
    static const FSCOutdoorsBiome Choices[] = {
        {TEXT("plain"), NSLOCTEXT("SCOutdoors", "Plain", "Plain"), 0, 0},
        {TEXT("forest"), NSLOCTEXT("SCOutdoors", "Forest", "Forest"), 40, 300},
    };
    return Choices;
}

const FSCOutdoorsBiome* FSCOutdoors::FindBiome(const FString& Name)
{
    for (const auto& Choice : Biomes())
        if (Name.Equals(Choice.Id, ESearchCase::IgnoreCase)) return &Choice;
    return nullptr;
}

TOptional<FString> FSCOutdoors::ParseBiome(const FString& Name)
{
    if (const auto* Choice = FindBiome(Name)) return FString(Choice->Id);
    return {};
}

FRotator FSCOutdoors::SunAtHour(double Hour)
{
    const double Angle = (Hour - 12) * UE_DOUBLE_PI / 12;
    const double Noon = FMath::DegreesToRadians(double(NoonHeight));
    return FVector(FMath::Cos(Noon) * FMath::Cos(Angle), -FMath::Sin(Angle), FMath::Sin(Noon) * FMath::Cos(Angle)).Rotation();
}

void FSCOutdoors::StartBiome(const FString& Biome, const FString& ArchiveBuild, TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive,
    TSharedPtr<ISCProcessedCache, ESPMode::ThreadSafe> Cache)
{
    ClearBiome();
    ISCImporting* Importer = ISCImporting::Get();
    UWorld* World = Ground.IsValid() ? Ground->GetWorld() : nullptr;
    if (!Importer || !World) return;
    const FString Key = FString::Printf(TEXT("{\"biome\":\"%ls\",\"seed\":1}"), *Biome);
    BiomePatch = Importer->NewBiomePatch(*World, FloorHeight, Key, ArchiveBuild, MoveTemp(Archive), MoveTemp(Cache));
}

void FSCOutdoors::TickBiome()
{
    if (!IsBiomeLoading() || !BiomePatch->Tick()) return;
    bBiomeFinished = true;
    if (AActor* Actor = BiomePatch->GetActor(); Actor && Ground.IsValid())
    {
        TInlineComponentArray<UStaticMeshComponent*> Planes(Ground.Get());
        for (auto* Plane : Planes) Plane->SetVisibility(false);
        Ground->SetActorEnableCollision(false);
        Actor->SetActorEnableCollision(true);
        // Create the instanced collision bodies after the staged actor enables collision.
        TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
        for (auto* Component : Components)
            if (Component->ComponentHasTag(TEXT("SCBiomeContact")))
                Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Actor->SetActorHiddenInGame(false);
    }
}

void FSCOutdoors::CancelBiome()
{
    if (IsBiomeLoading()) BiomePatch->Cancel();
}

void FSCOutdoors::ClearBiome()
{
    if (IsBiomeReady() && Ground.IsValid())
    {
        TInlineComponentArray<UStaticMeshComponent*> Planes(Ground.Get());
        for (auto* Plane : Planes) Plane->SetVisibility(true);
        Ground->SetActorEnableCollision(true);
    }
    BiomePatch.Reset();
    bBiomeFinished = false;
}

bool FSCOutdoors::IsBiomeReady() const { return bBiomeFinished && BiomePatch && BiomePatch->GetActor(); }
float FSCOutdoors::GetBiomeProgress() const { return BiomePatch ? BiomePatch->GetProgress() : 0.f; }
FString FSCOutdoors::GetBiomePhase() const { return BiomePatch ? BiomePatch->GetPhase() : FString(); }
AActor* FSCOutdoors::GetGround() const { return IsBiomeReady() ? BiomePatch->GetActor() : Ground.Get(); }
