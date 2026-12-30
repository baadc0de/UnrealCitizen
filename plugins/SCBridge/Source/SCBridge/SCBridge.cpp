#include "Modules/ModuleManager.h"
#include "HAL/IConsoleManager.h"
#include "EngineUtils.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
class FSCBridgeModule : public IModuleInterface
{
    TUniquePtr<FAutoConsoleCommandWithWorldAndArgs> GlowCommand;
public:
    virtual void StartupModule() override
    {
#if SC_WITH_MESH_BUILDER
        FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("SCMeshBuilder"));
#endif
        GlowCommand = MakeUnique<FAutoConsoleCommandWithWorldAndArgs>(TEXT("sc.EngineGlow"), TEXT("sc.EngineGlow <strength>: main-thruster emission (scene controls.engine_glow range)"),
            FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
            {
                if (Args.IsEmpty()) return;
                const float Strength = FCString::Atof(*Args[0]);
                // Target the viewer's loaded ship when one exists (matching sc.Thrusters.Preview and sc.Paint); fall back
                // to world vehicles for standalone folder imports without a viewer.
                if (USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(World); Viewer && Viewer->GetVehicle())
                    Viewer->GetVehicle()->SetEngineGlow(Strength);
                else
                    for (TActorIterator<ASCVehicle> It(World); It; ++It) It->SetEngineGlow(Strength);
            }));
    }
    virtual void ShutdownModule() override { GlowCommand.Reset(); }
};
IMPLEMENT_MODULE(FSCBridgeModule, SCBridge);
