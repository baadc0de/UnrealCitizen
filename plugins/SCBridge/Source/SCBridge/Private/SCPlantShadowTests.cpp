#if WITH_DEV_AUTOMATION_TESTS
#include "SCPlantWind.h"
#include "Components/SceneComponent.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlantShadows, "SCBridge.PlantWind.Shadows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlantShadows::RunTest(const FString&)
{
    auto& Console = IConsoleManager::Get();
    auto* Lod = Console.FindConsoleVariable(TEXT("r.Shadow.NaniteLODBias"));
    auto* Pages = Console.FindConsoleVariable(TEXT("r.Shadow.Virtual.ResolutionLodBiasDirectional"));
    if (!TestNotNull(TEXT("Nanite shadow bias"), Lod) || !TestNotNull(TEXT("directional page bias"), Pages)) return false;

    const FName BaselineTag(TEXT("SCPlantShadowTest"));
    const auto* A = NewObject<USceneComponent>();
    const auto* B = NewObject<USceneComponent>();
    ON_SCOPE_EXIT
    {
        SCPlantWind::EndShadows(*A);
        SCPlantWind::EndShadows(*B);
        Lod->Unset(ECVF_SetByTemp, BaselineTag);
        Pages->Unset(ECVF_SetByTemp, BaselineTag);
    };
    const auto Check = [&](const TCHAR* Label, float ExpectedLod, float ExpectedPages)
    {
        TestEqual(FString(Label) + TEXT(" Nanite LOD"), Lod->GetFloat(), ExpectedLod);
        TestEqual(FString(Label) + TEXT(" directional pages"), Pages->GetFloat(), ExpectedPages);
    };
    Lod->Set(1.f, ECVF_SetByTemp, BaselineTag);
    Pages->Set(-1.5f, ECVF_SetByTemp, BaselineTag);
    for (bool bEndFirstOwner : {false, true})
    {
        SCPlantWind::BeginShadows(*A);
        Check(TEXT("enter"), 3.5f, -.5f);
        SCPlantWind::BeginShadows(*B);
        SCPlantWind::EndShadows(bEndFirstOwner ? *A : *B);
        Check(TEXT("one owner remains"), 3.5f, -.5f);
        SCPlantWind::EndShadows(bEndFirstOwner ? *B : *A);
        Check(TEXT("both left"), 1.f, -1.5f);
    }
    Lod->Set(4.f, ECVF_SetByTemp, BaselineTag);
    Pages->Set(0.f, ECVF_SetByTemp, BaselineTag);
    SCPlantWind::BeginShadows(*A);
    Check(TEXT("already coarser"), 4.f, 0.f);
    SCPlantWind::EndShadows(*A);
    Check(TEXT("coarser after leaving"), 4.f, 0.f);
    return true;
}
#endif
