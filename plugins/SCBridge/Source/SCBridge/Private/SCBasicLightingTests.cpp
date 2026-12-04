// SCBridge.Look.BasicLighting: without hardware ray tracing (the automation run has none: NullRHI) the startup look filters
// up to 32 virtual shadow maps per pixel and holds 60 fps with dynamic resolution (SCLook).
// SCBridge.Look.BasicLightingShadows: without MegaLights only the authored casters cast shadows and area-only lights are
// confined to their room (the WP-L1 rule), whatever the look's settings say (FSCLights::RefreshShadows).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCLook.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"
#include "SCLights.h"
#include "SCVehicle.h"
#include "SCViewerSettings.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBasicLighting, "SCBridge.Look.BasicLighting",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCBasicLighting::RunTest(const FString&)
{
    if (IsRayTracingEnabled())
    {
        AddInfo(TEXT("hardware ray tracing is on: Basic lighting does not apply"));
        return true;
    }
    const TCHAR* Names[] = {TEXT("r.Shadow.Virtual.OnePassProjection.MaxLightsPerPixel"), TEXT("r.DynamicRes.OperationMode"),
                            TEXT("r.DynamicRes.MinScreenPercentage"), TEXT("r.DynamicRes.MaxScreenPercentage"), TEXT("r.DynamicRes.FrameTimeBudget"),
                            TEXT("r.MegaLights.Allowed"), TEXT("r.Shadow.Virtual.AllowScreenOverflowMessages")};
    // Restored afterwards at the priority they had (code priority would pin them for the rest of the session).
    TMap<FString, TPair<FString, EConsoleVariableFlags>> Before;
    for (const TCHAR* Name : Names)
        if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
            Before.Add(Name, {Var->GetString(), EConsoleVariableFlags(Var->GetFlags() & ECVF_SetByMask)});
    SCLook::ApplyBasicLighting();
    auto Int = [](const TCHAR* Name) { const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name); return V ? V->GetInt() : -1; };
    auto Float = [](const TCHAR* Name) { const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name); return V ? V->GetFloat() : -1.f; };
    TestEqual(TEXT("32 filtered virtual shadow maps per pixel"), Int(Names[0]), 32);
    TestEqual(TEXT("dynamic resolution on"), Int(Names[1]), 2);
    TestEqual(TEXT("down to half resolution"), Float(Names[2]), 50.f);
    TestEqual(TEXT("up to full resolution"), Float(Names[3]), 100.f);
    TestEqual(TEXT("held at 60 fps"), Float(Names[4]), 1000.f / 60.f, 1e-3f);
    TestEqual(TEXT("MegaLights not requested (no on-screen notice)"), Int(Names[5]), 0);
    // With the authored casters only, the overflow notices do not fire: they are no longer hidden (REND-7).
    TestEqual(TEXT("the on-screen VSM overflow notices are left as they were"), FString::FromInt(Int(Names[6])), Before.FindRef(Names[6]).Key);
    for (const auto& [Name, Value] : Before)
        if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(*Name))
        {
            Var->Unset(ECVF_SetByCode); // drop the test's code-priority value, back to what was set below it
            if (Var->GetString() != Value.Key) Var->Set(*Value.Key, Value.Value);
        }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBasicLightingShadows, "SCBridge.Look.BasicLightingShadows",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCBasicLightingShadows::RunTest(const FString&)
{
    // The rules (pure): authored casters always; every light and no confinement only while MegaLights traces the shadows.
    for (int32 Case = 0; Case < 8; ++Case)
    {
        const bool bAuthored = Case & 1, bAll = Case & 2, bMegaLights = Case & 4;
        TestEqual(*FString::Printf(TEXT("casts: authored=%d all=%d megalights=%d"), bAuthored, bAll, bMegaLights),
                  FSCLights::CastsShadow(bAuthored, bAll, bMegaLights), bAuthored || (bAll && bMegaLights));
    }
    TestFalse(TEXT("the look with MegaLights: not confined"), FSCLights::ConfinesToRooms(false, true));
    TestTrue(TEXT("the look without MegaLights: confined"), FSCLights::ConfinesToRooms(false, false));
    TestTrue(TEXT("the setting confines with MegaLights"), FSCLights::ConfinesToRooms(true, true));
    TestTrue(TEXT("the setting confines without MegaLights"), FSCLights::ConfinesToRooms(true, false));
    TestTrue(TEXT("MegaLights affords every shadow"), FSCLights::AffordsEveryShadow(true));
    if (!TestFalse(TEXT("no MegaLights does not (the sc.Look.ShadowAll 2 diagnostic is off)"), FSCLights::AffordsEveryShadow(false))) return false;

    // The look as shipped (D15): every light casts, no room confinement. Both hold only while MegaLights traces the shadows.
    USCViewerSettings* Settings = USCViewerSettings::Get();
    const bool bSavedAll = Settings->bShadowAllLights, bSavedConfine = Settings->bConfineLightsToRooms;
    Settings->bShadowAllLights = true;
    Settings->bConfineLightsToRooms = false;
    // MegaLights off as Basic lighting turns it off (also on a ray-tracing GPU, where the run would otherwise have it).
    IConsoleVariable* Allowed = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.Allowed"));
    const FString AllowedBefore = Allowed ? Allowed->GetString() : FString();
    const EConsoleVariableFlags AllowedBy = Allowed ? EConsoleVariableFlags(Allowed->GetFlags() & ECVF_SetByMask) : ECVF_SetByConstructor;
    if (Allowed) Allowed->Set(0, ECVF_SetByCode);

    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    auto Add = [Vehicle](const TCHAR* Name, bool bAuthoredCaster, bool bAreaOnly, const TCHAR* Room) {
        auto* Light = NewObject<UPointLightComponent>(Vehicle, NAME_None, RF_Transient);
        Light->SetCastShadows(true); // as a ray-tracing machine's prep saved it: every light
        Vehicle->Lights.Add(Light);
        FSCImportedLightState& State = Vehicle->LightStates.AddDefaulted_GetRef();
        State.Component = Light;
        State.Name = Name;
        State.bFallbackShadow = bAuthoredCaster;
        State.bAreaOnly = bAreaOnly;
        State.AreaRoom = Room;
        State.bInsideArea = !State.AreaRoom.IsEmpty();
        return Light;
    };
    Vehicle->LightRoomChannels.Add(TEXT("a"), 1);
    Vehicle->LightRoomChannels.Add(TEXT("b"), 2);
    const UPointLightComponent* Authored = Add(TEXT("Authored"), true, false, TEXT(""));
    const UPointLightComponent* Unauthored = Add(TEXT("Unauthored"), false, false, TEXT("a"));
    const UPointLightComponent* InA = Add(TEXT("AreaOnlyA"), false, true, TEXT("a"));
    const UPointLightComponent* InB = Add(TEXT("AreaOnlyB"), true, true, TEXT("b"));
    const UPointLightComponent* Outside = Add(TEXT("AreaOnlyOutside"), false, true, TEXT(""));
    auto Channels = [](const UPointLightComponent* L) {
        return int32(L->LightingChannels.bChannel0) | int32(L->LightingChannels.bChannel1) << 1 | int32(L->LightingChannels.bChannel2) << 2;
    };
    FSCLights::RefreshShadows(Vehicle);
    TestFalse(TEXT("MegaLights is not active"), Vehicle->bMegaLightsActive);
    TestTrue(TEXT("an authored caster casts"), bool(Authored->CastShadows));
    TestFalse(TEXT("an unauthored light does not cast without MegaLights"), bool(Unauthored->CastShadows));
    TestFalse(TEXT("an unauthored area-only light does not cast"), bool(InA->CastShadows));
    TestTrue(TEXT("an authored area-only caster casts"), bool(InB->CastShadows));
    // Unshadowed lights would pass through walls: the WP-L1 room confinement is on with them.
    TestEqual(TEXT("a light that affects everything: every channel"), Channels(Unauthored), 7);
    TestEqual(TEXT("area-only light in room a: its room's channel"), Channels(InA), 2);
    TestEqual(TEXT("area-only light in room b: its room's channel"), Channels(InB), 4);
    TestEqual(TEXT("area-only light outside every room: channel 0"), Channels(Outside), 1);

    Vehicle->Destroy();
    World->DestroyWorld(false);
    if (Allowed)
    {
        Allowed->Unset(ECVF_SetByCode);
        if (Allowed->GetString() != AllowedBefore) Allowed->Set(*AllowedBefore, AllowedBy);
    }
    Settings->bShadowAllLights = bSavedAll;
    Settings->bConfineLightsToRooms = bSavedConfine;
    return true;
}
#endif
