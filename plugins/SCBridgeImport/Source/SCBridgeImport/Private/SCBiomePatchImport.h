#pragma once
#include "SCArchive.h"
#include "SCBiomePatch.h"
#include "SCImport.h"

namespace SCBiomePatchImport
{
TSharedPtr<ISCBiomePatch> Start(UWorld& World, double FloorZ, const FString& KeyJson, const FString& ArchiveBuild,
    TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive, TSharedPtr<ISCProcessedCache, ESPMode::ThreadSafe> Cache);
}
