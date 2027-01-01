#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ShaderCore.h"

class FSCBridgeShadersModule final : public IModuleInterface
{
    void StartupModule() override
    {
        const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("SCBridge"));
        check(Plugin);
        AddShaderSourceDirectoryMapping(TEXT("/Plugin/SCBridge"), FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders")));
    }
};

IMPLEMENT_MODULE(FSCBridgeShadersModule, SCBridgeShaders)
