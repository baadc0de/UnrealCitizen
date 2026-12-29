#pragma once

#include "CoreMinimal.h"

class AActor;
class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class UWorld;
struct FSCTerrainTile;

struct FUCValleyCounts
{
    int32 Blocking = 0, OtherPlants = 0, Cover = 0, Rocks = 0;
};

struct FUCValleyData
{
    struct FPart
    {
        const UInstancedStaticMeshComponent* Source = nullptr;
        bool bPlant = false;
        TArray<FTransform> Transforms;
        TArray<float> Custom;
    };

    // The prepared meshes and material overrides are reused by every copy.
    AActor* Source = nullptr;
    TArray<UStaticMeshComponent*> Ground;
    TMap<FIntVector, FPart> Parts;
    FUCValleyCounts Counts;
    FVector ForestPoint = FVector::ZeroVector;

    bool Read(UWorld& World, const FString& Folder, FString& Error);
    double SpanCm() const { return (Posts - 1) * double(StepMm) / 10; }
    double HeightCm(double X, double Y) const;
    FSCTerrainTile FlightTile(int32 X, int32 Y) const;

    static constexpr int32 FlightQuads = 64;
    static constexpr int32 FlightStepMm = 2000;
    static constexpr int32 FlightTileMm = FlightQuads * FlightStepMm;
    static constexpr double FlightTileCm = FlightTileMm / 10.0;

private:
    int32 Posts = 0, StepMm = 0;
    TArray<int32> Heights;
    TArray<uint8> Weights;
    double MirrorPost(double Mm) const;
    double SampleHeight(double X, double Y) const;
};
