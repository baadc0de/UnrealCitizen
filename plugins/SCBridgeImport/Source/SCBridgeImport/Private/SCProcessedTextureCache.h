// Texture worker requests share the viewer's processed asset disk budget.
#pragma once
#include "CoreMinimal.h"

class FSCProcessedCache;
class FSCProcessedWriteBatch;

struct FSCTextureCacheRequest
{
    FSCProcessedCache* Cache = nullptr;
    FString ArchiveBuild;
    bool bForceRebuild = false;
    FSCProcessedWriteBatch* Batch = nullptr;
};
