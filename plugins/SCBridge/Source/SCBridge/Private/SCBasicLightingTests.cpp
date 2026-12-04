// SCBridge.Look.BasicLighting: without hardware ray tracing (the automation run has none: NullRHI) the startup look filters
// up to 32 virtual shadow maps per pixel and holds 60 fps with dynamic resolution (SCLook).
// SCBridge.Look.BasicLightingShadows: without MegaLights only the authored casters cast shadows; room confinement follows
// its setting on every machine; the session's overrides change neither setting (FSCLights::RefreshShadows); a loaded
// vehicle follows MegaLights switched on and off after its load, and a load completed between two ticks, in its own world
// only (FSCLights::FollowMegaLights).
// SCBridge.Look.MegaLightsGate: the MegaLights state follows the fork's gates, inline ray tracing included.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCLook.h"
#include "SCLightJson.h"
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

// SCBridge.Look.MegaLightsGate: the viewer's MegaLights state follows the fork's gates; an inline-only machine (Win64
// RayTracingMode=Inline: no ray-generation shaders) runs MegaLights, so every light keeps its shadow there (PR #117 round 2).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMegaLightsGate, "SCBridge.Look.MegaLightsGate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMegaLightsGate::RunTest(const FString&)
{
    using SCLightJson::FMegaLightsGate;
    FMegaLightsGate Inline;
    Inline.bRHI = Inline.bEnableForProject = Inline.bAllowed = Inline.bShaders = Inline.bRayTracing = Inline.bHardwareRayTracing =
        Inline.bInlineRayTracing = true; // and no ray-generation shaders: the gate does not ask for them
    TestTrue(TEXT("inline ray tracing only: MegaLights runs"), Inline.Active());
    TestTrue(TEXT("inline only: every light casts in the look"), FSCLights::CastsShadow(false, FSCLights::EveryLightCasts(true, Inline.Active())));
    bool FMegaLightsGate::* const Gates[] = {&FMegaLightsGate::bRHI,     &FMegaLightsGate::bEnableForProject,    &FMegaLightsGate::bAllowed,
                                             &FMegaLightsGate::bShaders, &FMegaLightsGate::bRayTracing,          &FMegaLightsGate::bHardwareRayTracing,
                                             &FMegaLightsGate::bInlineRayTracing};
    for (int32 I = 0; I < UE_ARRAY_COUNT(Gates); ++I)
    {
        FMegaLightsGate G = Inline;
        G.*Gates[I] = false;
        TestFalse(*FString::Printf(TEXT("gate %d closed: no MegaLights"), I), G.Active());
    }
    // The live state is the rule on the live gates (this run: -nullrhi, so none).
    TestEqual(TEXT("live"), SCLightJson::MegaLightsActive(), FMegaLightsGate::Live().Active());
    if (GUsingNullRHI) TestFalse(TEXT("-nullrhi: no MegaLights"), SCLightJson::MegaLightsActive());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBasicLightingShadows, "SCBridge.Look.BasicLightingShadows",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCBasicLightingShadows::RunTest(const FString&)
{
    // The rules (pure): authored casters always; every light only while MegaLights traces the shadows.
    for (int32 Case = 0; Case < 8; ++Case)
    {
        const bool bAuthored = Case & 1, bAll = Case & 2, bMegaLights = Case & 4;
        TestEqual(*FString::Printf(TEXT("casts: authored=%d all=%d megalights=%d"), bAuthored, bAll, bMegaLights),
                  FSCLights::CastsShadow(bAuthored, FSCLights::EveryLightCasts(bAll, bMegaLights)), bAuthored || (bAll && bMegaLights));
    }
    // The session's overrides (sc.Look.ShadowAll 2, sc.Look.Confine): the test starts and ends without one.
    const FSCLights::FPolicyOverride SavedOverride = FSCLights::PolicyOverride();
    FSCLights::PolicyOverride() = FSCLights::FPolicyOverride();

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
    // The tick's reconciliation (FSCLights::FollowMegaLights), in the fixture world only. A vehicle of a second world stands
    // for the editor level during PIE: it is never changed.
    UWorld* OtherWorld = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Bystander = OtherWorld->SpawnActor<ASCVehicle>();
    auto* BystanderLight = NewObject<UPointLightComponent>(Bystander, NAME_None, RF_Transient);
    Bystander->Lights.Add(BystanderLight);
    FSCImportedLightState& BystanderState = Bystander->LightStates.AddDefaulted_GetRef();
    BystanderState.Component = BystanderLight;
    BystanderState.Name = TEXT("Bystander");
    BystanderState.bFallbackShadow = false; // unauthored
    FSCLights::RefreshShadows(Bystander, false);
    TestFalse(TEXT("the other world's unauthored light: no shadow"), bool(BystanderLight->CastShadows));
    TestEqual(TEXT("first tick, MegaLights off as at the load: nothing to change"), FSCLights::FollowMegaLights(World, false), 0);
    // MegaLights switched on after the load, then off again (a route's r.MegaLights.Allowed 0): the loaded vehicle follows,
    // once per change.
    TestEqual(TEXT("MegaLights on: the loaded vehicle is refreshed"), FSCLights::FollowMegaLights(World, true), 1);
    TestTrue(TEXT("MegaLights on: its state"), Vehicle->bMegaLightsActive);
    TestTrue(TEXT("MegaLights on: an unauthored light casts (the look)"), bool(Unauthored->CastShadows));
    TestTrue(TEXT("MegaLights on: an unauthored area-only light casts"), bool(InA->CastShadows));
    TestEqual(TEXT("MegaLights on, unchanged: nothing more"), FSCLights::FollowMegaLights(World, true), 0);
    // A load completed between two ticks (WaitForLoad pumps it without the tick) while MegaLights was briefly off: the load
    // applied the off policy, and by the next tick MegaLights is on again, the state this world last saw. The load marked
    // the vehicle, so it is reconciled although the state did not change.
    FSCLights::RefreshShadows(Vehicle, false); // what the load path does (RefreshLightShadowPolicy, under MegaLights off)
    TestFalse(TEXT("loaded under MegaLights off: the unauthored light has no shadow"), bool(Unauthored->CastShadows));
    TestEqual(TEXT("next tick, MegaLights on as before: the new load is reconciled"), FSCLights::FollowMegaLights(World, true), 1);
    TestTrue(TEXT("reconciled: the unauthored light casts"), bool(Unauthored->CastShadows));
    TestEqual(TEXT("and only once"), FSCLights::FollowMegaLights(World, true), 0);
    TestEqual(TEXT("MegaLights off: the loaded vehicle is refreshed"), FSCLights::FollowMegaLights(World, false), 1);
    TestFalse(TEXT("MegaLights off: its state"), Vehicle->bMegaLightsActive);
    TestFalse(TEXT("MegaLights off: the unauthored light stops casting"), bool(Unauthored->CastShadows));
    TestTrue(TEXT("MegaLights off: the authored caster still casts"), bool(Authored->CastShadows));
    TestEqual(TEXT("MegaLights off, unchanged: nothing more"), FSCLights::FollowMegaLights(World, false), 0);
    TestFalse(TEXT("the other world's vehicle: untouched (state)"), Bystander->bMegaLightsActive);
    TestFalse(TEXT("the other world's vehicle: untouched (shadow)"), bool(BystanderLight->CastShadows));
    Bystander->Destroy();
    OtherWorld->DestroyWorld(false);
    // Confinement follows the setting (off), not the machine: a prepared level's confined channels are undone at load.
    for (const UPointLightComponent* Light : {Authored, Unauthored, InA, InB, Outside})
        TestEqual(TEXT("not confined: every channel"), Channels(Light), 7);
    // The setting, or the session's override, confines: an area-only light takes its room's channel.
    FSCLights::PolicyOverride().Confine = true;
    FSCLights::RefreshShadows(Vehicle);
    TestEqual(TEXT("a light that affects everything: every channel"), Channels(Unauthored), 7);
    TestEqual(TEXT("area-only light in room a: its room's channel"), Channels(InA), 2);
    TestEqual(TEXT("area-only light in room b: its room's channel"), Channels(InB), 4);
    TestEqual(TEXT("area-only light outside every room: channel 0"), Channels(Outside), 1);
    // sc.Look.ShadowAll 2's comparison: both decisions overridden, the saved preferences untouched even when they differ.
    Settings->bShadowAllLights = false;
    Settings->bConfineLightsToRooms = true;
    FSCLights::PolicyOverride().EveryLightCasts = true;
    FSCLights::PolicyOverride().Confine = false;
    FSCLights::RefreshShadows(Vehicle);
    TestTrue(TEXT("override: an unauthored light casts without MegaLights"), bool(Unauthored->CastShadows));
    TestEqual(TEXT("override: nothing confined"), Channels(InA), 7);
    TestTrue(TEXT("override: the preferences are as they were"), !Settings->bShadowAllLights && Settings->bConfineLightsToRooms);
    FSCLights::PolicyOverride() = FSCLights::FPolicyOverride();
    FSCLights::RefreshShadows(Vehicle);
    TestFalse(TEXT("override ended: the preference again (authored casters)"), bool(Unauthored->CastShadows));
    TestEqual(TEXT("override ended: the preference again (confined)"), Channels(InA), 2);
    FSCLights::PolicyOverride() = SavedOverride;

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
