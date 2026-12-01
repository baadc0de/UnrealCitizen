// WP-F10 §6 step 7: which prepared package an actor in a PIE world came from. The loaded package itself carries the PIE
// prefix and a _LevelInstance_<n> suffix (LevelStreaming.cpp), so it is not compared: the streaming level whose loaded
// level is the actor's level names the package it loaded (PackageNameToLoad).
#pragma once
#include "CoreMinimal.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace UCStreamedLevel
{
/** The PackageNameToLoad of the one streaming level of World whose GetLoadedLevel() is Actor's level; empty when none (or
 *  several) holds it, e.g. an actor imported into the persistent level instead of streamed from a prepared one. */
inline FString PackageOf(const UWorld* World, const AActor* Actor)
{
    if (!World || !Actor || !Actor->GetLevel()) return FString();
    FString Found;
    int32 Count = 0;
    for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming && Streaming->GetLoadedLevel() == Actor->GetLevel())
        {
            ++Count;
            Found = Streaming->PackageNameToLoad.IsNone() ? FString() : Streaming->PackageNameToLoad.ToString();
        }
    return Count == 1 ? Found : FString();
}
} // namespace UCStreamedLevel
