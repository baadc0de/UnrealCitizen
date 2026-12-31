#pragma once

#include "CoreMinimal.h"

class UWorld;
class UObject;

namespace SCPlantWind
{
inline const FName Tag(TEXT("SCPlantWind"));
inline const FName CoverTag(TEXT("SCWindCover"));
inline constexpr int32 Directions = 8;
inline constexpr int32 Phases = 8;
inline constexpr float PeriodSeconds = 8.f;
inline constexpr float Breeze = 3.f;
inline constexpr float MaxSpeed = 10.f;
inline constexpr int32 CoverDistanceCm = 4000;
inline constexpr float AnimationMinScreenSize = .001f;

SCBRIDGE_API FLinearColor Read(UWorld& World);
SCBRIDGE_API void Set(UWorld& World, FLinearColor Wind);
void BeginShadows(const UObject& Owner);
void EndShadows(const UObject& Owner);
SCBRIDGE_API float Phase(FVector WorldPoint, FVector WindDirection, float InstancePhase);
SCBRIDGE_API int32 Track(const FTransform& WorldTransform, FVector WindDirection, float InstancePhase);
}
