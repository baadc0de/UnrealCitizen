#include "SCEngineMeshRepresentation.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

// The engine defines it in a file of MeshUtilities that a game target does not compile.
DEFINE_LOG_CATEGORY(LogMeshUtilities);

namespace SCRuntimeMesh
{
void EndBuilds(); // SCRuntimeMesh.cpp
}

// Ends the builds before the engine takes anything down that they use.
class FSCMeshBuilderModule : public IModuleInterface
{
    virtual void StartupModule() override { PreExit = FCoreDelegates::OnEnginePreExit.AddStatic(&SCRuntimeMesh::EndBuilds); }
    virtual void ShutdownModule() override
    {
        FCoreDelegates::OnEnginePreExit.Remove(PreExit);
        SCRuntimeMesh::EndBuilds();
    }
    FDelegateHandle PreExit;
};

IMPLEMENT_MODULE(FSCMeshBuilderModule, SCMeshBuilder);
