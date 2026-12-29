#pragma once

#include "Engine/StaticMesh.h"

#include "SCRuntimeStaticMesh.generated.h"

/// The mesh that SCRuntimeMesh::Install makes: a static mesh that gives its share of the page budget back when it goes.
UCLASS(Transient)
class USCRuntimeStaticMesh : public UStaticMesh
{
    GENERATED_BODY()

public:
    virtual void FinishDestroy() override; ///< by now the render thread has given the pages back

    uint32 RootPages = 0;
};
