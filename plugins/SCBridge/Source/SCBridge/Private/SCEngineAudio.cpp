// Ship engine events and RTPCs driven by the presentation's power and thruster inputs.
#include "SCEngineAudio.h"
#include "SCAudioSystem.h"
#include "SCFirstPersonCharacter.h"
#include "SCLights.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Components/AudioComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace
{
using FObject = TSharedPtr<FJsonObject>;

FString String(const FObject& Obj, const TCHAR* Key)
{
    FString Value;
    Obj->TryGetStringField(Key, Value);
    return Value;
}

TOptional<float> Number(const FObject& Obj, const TCHAR* Key)
{
    double Value;
    return Obj->TryGetNumberField(Key, Value) && FMath::IsFinite(float(Value)) ? TOptional<float>(float(Value)) : TOptional<float>();
}

const TArray<TSharedPtr<FJsonValue>>& Array(const FObject& Obj, const TCHAR* Key)
{
    static const TArray<TSharedPtr<FJsonValue>> Empty;
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    return Obj->TryGetArrayField(Key, Items) ? *Items : Empty;
}

FVector Vector(const FObject& Obj, const TCHAR* Key)
{
    const auto& Items = Array(Obj, Key);
    return Items.Num() == 3 ? FVector(Items[0]->AsNumber(), Items[1]->AsNumber(), Items[2]->AsNumber()) : FVector::ZeroVector;
}

uint32 WwiseId(const FString& Name)
{
    const FTCHARToUTF8 Bytes(*Name.ToLower());
    uint32 Id = 2166136261u;
    for (int32 I = 0; I < Bytes.Length(); ++I) Id = Id * 16777619u ^ uint8(Bytes.Get()[I]);
    return Id;
}

bool IsPlayerVehicle(const ASCVehicle& Vehicle)
{
    const UWorld* World = Vehicle.GetWorld();
    if (!World) return false;
    bool bLocalDriver = false;
    for (auto It = World->GetPlayerControllerIterator(); It; ++It)
        if (const APlayerController* PC = It->Get(); PC && PC->IsLocalController())
            if (const auto* Player = Cast<ASCFirstPersonCharacter>(PC->GetPawn()); Player && Player->GetOccupiedSeatRole() == ESCSeatRole::Driver)
            {
                if (Player->Vehicle == &Vehicle) return true;
                bLocalDriver = true;
            }
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(World);
    return !bLocalDriver && Viewer && Viewer->GetVehicle() == &Vehicle;
}

bool ResolvePlace(const FSCAudioScene& Scene, const FSCEngineAudioEmitter& E, int32 Index, FSCAudioPlace& Place)
{
    const ASCVehicle* Vehicle = Scene.Vehicle.Get();
    if (!Vehicle || E.bInactive) return false;
    if (E.Interior != INDEX_NONE)
    {
        if (!Scene.InteriorAnchors.IsValidIndex(E.Interior) || !Scene.InteriorAnchors[E.Interior].IsValid()) return false;
        Place.Interior = E.Interior;
        Place.ContainerPos = E.Position;
        Place.Room = E.Room;
    }
    else
    {
        Place.Attach = E.Port.IsEmpty() ? Vehicle->GetRootComponent() : Vehicle->PortAnchors.FindRef(E.Port).Get();
        if (!E.Bone.IsNone())
        {
            USCRigComponent* Rig = E.Port.IsEmpty() ? Cast<USCRigComponent>(Vehicle->GetRootComponent()) : Vehicle->PortRigs.FindRef(E.Port).Get();
            if (Rig && Rig->GetBoneIndex(E.Bone) != INDEX_NONE)
            {
                Place.Attach = Rig;
                Place.Socket = E.Bone;
            }
        }
        if (!Place.Attach.IsValid()) return false;
        Place.Offset = FSCLights::ContainerBasis(E.Offset, !Place.Socket.IsNone()) * 100;
    }
    Place.Emitter = FString::Printf(TEXT("engine:%d"), Index);
    Place.Label = FString::Printf(TEXT("engine:%s:%s"), *Vehicle->GetName(),
        *(E.Port.IsEmpty() ? (E.Point.IsEmpty() ? E.Group.ToString() : E.Point) : E.Port));
    Place.Switches = &E.Switches;
    return true;
}

TOptional<float> Target(const FSCEngineAudioParameter& P, const FSCEngineAudioInput& Input, bool bOn, bool bShipBoost, float Spool)
{
    if (P.Source == TEXT("FireStrength") || P.Source == TEXT("FireStrengthSmoothed")) return Input.Thrust;
    if (P.Source == TEXT("AfterburnerEnabled")) return Input.bBoost ? 1.f : 0.f;
    if (P.Source == TEXT("Ship_AfterburnerEnabled") || P.Source == TEXT("Ship_AfterburnerCommanded") ||
        P.Source == TEXT("Ship_AfterburnerRampUpRatio")) return bShipBoost ? 1.f : 0.f;
    if (P.Source == TEXT("EnginePower") || P.Source == TEXT("ShipPower") || P.Source == TEXT("PowerRatio")) return bOn ? 1.f : 0.f;
    if (P.Source == TEXT("Spool")) return Spool;
    return P.Default;
}

bool SetValue(FSCEngineAudioControls& Controls, const FString& Name, float Value)
{
    if (const float* Old = Controls.Values.Find(Name); Old && *Old == Value) return false;
    Controls.Values.Add(Name, Value);
    return true;
}

// Wwise's filter-value table, approximated as in WP-A2 §2.
float LowPassHz(float Value)
{
    const float V = FMath::Clamp(Value, 0.f, 100.f);
    return V <= 30.f ? FMath::Lerp(20000.f, 7000.f, V / 30.f) : 7000.f * FMath::Pow(17.f / 7000.f, (V - 30.f) / 70.f);
}

void UpdateControls(const FSCAudioScene& Scene, const FSCEngineAudioEmitter& E, FSCEngineAudioPlayback& Live,
                    bool bOn, bool bInside, float DeltaTime)
{
    bool bChanged = false;
    Live.bDirty = false;
    const float Spool = !bOn ? 0.f : E.SpoolSeconds > 0.f ? FMath::Min(Live.SpoolElapsed / E.SpoolSeconds, 1.f) : 1.f;
    for (const FSCEngineAudioParameter& P : E.Parameters)
    {
        const float* BankDefault = Scene.Manifest.RtpcDefaults.Find(P.Name);
        if (!BankDefault) continue;
        const TOptional<float> Wanted = Target(P, Live.Input, bOn, Scene.bEngineBoost, Spool);
        if (!Wanted.IsSet()) continue;
        const float To = P.bPlayerOnly && !Scene.bEnginePlayerVehicle ? *BankDefault : Wanted.GetValue();
        const float* Existing = Live.Controls->Values.Find(P.Name);
        const float From = Existing ? *Existing : *BankDefault;
        float Value = To;
        if (bOn && P.Behavior == TEXT("SSmoothingTimeBased"))
        {
            const float Rate = To > From ? P.Attack : P.Release;
            if (Rate > 0.f) Value = FMath::FInterpConstantTo(From, To, DeltaTime, Rate);
        }
        else if (bOn && P.Behavior == TEXT("SSmoothingWithLerp") && DeltaTime > 0.f)
            Value = FMath::Lerp(From, To, P.Lerp);
        else if (bOn && P.Behavior == TEXT("SSmoothingWithLerp"))
            Value = From;
        if (FMath::Abs(Value - To) <= P.ClampBelow) Value = To;
        Live.bDirty |= Value != To;
        bChanged |= SetValue(*Live.Controls, P.Name, Value);
    }
    // The Wwise containment parameter is 0 for exterior and 1 for an enclosed listener.
    static const FString Contained(TEXT("PlayerActorContained"));
    if (Scene.Manifest.RtpcDefaults.Contains(Contained))
        bChanged |= SetValue(*Live.Controls, Contained, bInside ? 1.f : 0.f);
    if (bChanged) ++Live.Controls->Revision;
}

int32 PostEvent(USCAudioSubsystem& Audio, FSCAudioScene& Scene, const FSCEngineAudioEmitter& E, FSCAudioPlace Place,
                const TCHAR* Role, bool bTail = false)
{
    const FString* Trigger = E.Events.Find(Role);
    if (!Trigger) return INDEX_NONE;
    Place.bEngineTail = bTail;
    return Audio.Post(Scene, *Trigger, Place);
}
}

void FSCEngineAudioEmitter::Parse(const FObject& Root, TArray<FSCEngineAudioEmitter>& Emitters)
{
    const FObject* Engine = nullptr;
    if (!Root->TryGetObjectField(TEXT("engine_audio"), Engine)) return;
    for (const auto& Value : Array(*Engine, TEXT("emitters")))
    {
        const FObject* Obj = nullptr;
        if (!Value->TryGetObject(Obj)) continue;
        FSCEngineAudioEmitter E;
        E.Group = FName(*String(*Obj, TEXT("group")));
        E.Bone = FName(*String(*Obj, TEXT("bone")));
        E.Offset = Vector(*Obj, TEXT("offset"));
        E.SpoolSeconds = Number(*Obj, TEXT("spool_seconds")).Get(0.f);
        E.TimeSinceBoostOn = String(*Obj, TEXT("time_since_boost_on_rtpc"));
        E.TimeSinceBoostOff = String(*Obj, TEXT("time_since_boost_off_rtpc"));
        (*Obj)->TryGetBoolField(TEXT("inactive"), E.bInactive);
        TArray<FString> Ports;
        for (const auto& Port : Array(*Obj, TEXT("port_path"))) Ports.Add(Port->AsString());
        E.Port = FString::Join(Ports, TEXT("/"));
        if (const FObject* Point = nullptr; (*Obj)->TryGetObjectField(TEXT("point"), Point))
        {
            E.Interior = int32(Number(*Point, TEXT("interior")).Get(float(INDEX_NONE)));
            E.Point = String(*Point, TEXT("entity_id"));
            E.Room = String(*Point, TEXT("room"));
            E.Position = Vector(*Point, TEXT("position"));
        }
        if (const FObject* Events = nullptr; (*Obj)->TryGetObjectField(TEXT("events"), Events))
            for (const auto& [Role, Trigger] : (*Events)->Values)
                if (!Trigger->AsString().IsEmpty()) E.Events.Add(FString(Role), Trigger->AsString());
        if (const FObject* Switches = nullptr; (*Obj)->TryGetObjectField(TEXT("switches"), Switches))
            for (const auto& [Group, State] : (*Switches)->Values)
                if (!State->AsString().IsEmpty()) E.Switches.Add(WwiseId(FString(Group)), WwiseId(State->AsString()));
        for (const auto& Parameter : Array(*Obj, TEXT("parameters")))
        {
            const FObject* Row = nullptr;
            if (!Parameter->TryGetObject(Row)) continue;
            FSCEngineAudioParameter P;
            P.Name = String(*Row, TEXT("name"));
            P.Source = String(*Row, TEXT("source"));
            P.Behavior = String(*Row, TEXT("behavior"));
            P.Default = Number(*Row, TEXT("value"));
            P.Attack = Number(*Row, TEXT("attack_slew")).Get(0.f);
            P.Release = Number(*Row, TEXT("release_slew")).Get(0.f);
            P.ClampBelow = Number(*Row, TEXT("clamped_below")).Get(0.f);
            P.Lerp = Number(*Row, TEXT("lerping_factor")).Get(0.f);
            (*Row)->TryGetBoolField(TEXT("player_only"), P.bPlayerOnly);
            if (!P.Name.IsEmpty()) E.Parameters.Add(MoveTemp(P));
        }
        if (!E.Events.IsEmpty()) Emitters.Add(MoveTemp(E));
    }
}

bool USCAudioSubsystem::SetEngineAudio(ASCVehicle* Vehicle, bool bOn, TConstArrayView<FSCEngineAudioInput> Groups)
{
    const TSharedPtr<FSCAudioScene> Scene = SceneOf(Vehicle);
    if (!Scene || Scene->Manifest.EngineEmitters.IsEmpty()) return false;
    FSCAudioScene& S = *Scene;
    if (!bOn && !S.bEnginesOn) return true;
    const bool bPowerChanged = bOn != S.bEnginesOn;
    S.bEnginesOn = bOn;
    const bool bShipBoost = bOn && Groups.ContainsByPredicate([](const FSCEngineAudioInput& Group) { return Group.bBoost; });
    const bool bShipBoostChanged = bShipBoost != S.bEngineBoost;
    S.bEngineBoost = bShipBoost;
    if (bPowerChanged)
    {
        if (bOn)
        {
            S.Engines.SetNum(S.Manifest.EngineEmitters.Num());
            ActiveEngines.Add(Scene);
        }
        else ActiveEngines.RemoveAll([&](const auto& Weak) { return Weak.Pin() == Scene; });
    }
    const bool bInside = Vehicle->IsInsideLightArea(ListenerPos);
    const bool bPlayerVehicle = IsPlayerVehicle(*Vehicle);
    const bool bContextChanged = bInside != S.bEngineListenerInside || bPlayerVehicle != S.bEnginePlayerVehicle;
    S.bEngineListenerInside = bInside;
    S.bEnginePlayerVehicle = bPlayerVehicle;
    for (int32 Index = 0; Index < S.Engines.Num(); ++Index)
    {
        const FSCEngineAudioEmitter& E = S.Manifest.EngineEmitters[Index];
        FSCEngineAudioPlayback& Live = S.Engines[Index];
        const FSCEngineAudioInput* Group = Groups.FindByPredicate([&](const FSCEngineAudioInput& In) { return In.Group == E.Group; });
        const float Thrust = bOn && Group && FMath::IsFinite(Group->Thrust) ? FMath::Clamp(Group->Thrust, 0.f, 1.f) : 0.f;
        const bool bBoost = bOn && Group && Group->bBoost;
        const bool bBoostChanged = bBoost != Live.Input.bBoost;
        if (!bPowerChanged && !bContextChanged && !bShipBoostChanged && !bBoostChanged && Thrust == Live.Input.Thrust) continue;
        FSCAudioPlace Place;
        if (!ResolvePlace(S, E, Index, Place)) continue;
        // The retiring loop keeps the values it had at the power edge while its authored release plays.
        if (bPowerChanged && Live.Controls) Live.Controls = MakeShared<FSCEngineAudioControls>(*Live.Controls);
        else if (!Live.Controls) Live.Controls = MakeShared<FSCEngineAudioControls>();
        Place.EngineControls = Live.Controls;
        Live.Input = {E.Group, Thrust, bBoost};
        if (bOn && bPowerChanged) Live.SpoolElapsed = 0.f;
        UpdateControls(S, E, Live, bOn, S.bEngineListenerInside, 0.f);
        if ((bOn && bPowerChanged) || (bBoost && bBoostChanged))
            PendingBreaks.RemoveAll([&](const FPendingBreak& Break) { return Break.Scene.Pin().Get() == &S && Break.Place.SameEmitter(Place); });
        if (bPowerChanged && bOn)
        {
            for (int32 Handle : {Live.Start, Live.Loop, Live.Stop, Live.Shutdown, Live.Spool, Live.Boost, Live.BoostLoop, Live.BoostEnd, Live.BoostStop})
                ReleaseEnginePost(Handle, false);
            Live.Start = PostEvent(*this, S, E, Place, TEXT("start"));
            Live.Spool = E.SpoolSeconds > 0.f ? PostEvent(*this, S, E, Place, TEXT("spool_play")) : INDEX_NONE;
            Live.Loop = PostEvent(*this, S, E, Place, TEXT("play"));
        }
        if (bBoostChanged)
        {
            if (bBoost)
            {
                for (int32 Handle : {Live.Boost, Live.BoostLoop, Live.BoostEnd, Live.BoostStop}) ReleaseEnginePost(Handle, false);
                if (!E.TimeSinceBoostOn.IsEmpty() && Live.LastBoostOn >= 0.0)
                    Place.Parameters.Add(E.TimeSinceBoostOn, float(Clock - Live.LastBoostOn));
                Live.LastBoostOn = Clock;
                Live.Boost = PostEvent(*this, S, E, Place, TEXT("boost_on"));
                Live.BoostLoop = PostEvent(*this, S, E, Place, TEXT("boost_play"));
            }
            else
            {
                if (!E.TimeSinceBoostOff.IsEmpty() && Live.LastBoostOff >= 0.0)
                    Place.Parameters.Add(E.TimeSinceBoostOff, float(Clock - Live.LastBoostOff));
                Live.LastBoostOff = Clock;
                Live.BoostStop = PostEvent(*this, S, E, Place, TEXT("boost_stop"), true);
                Live.BoostEnd = PostEvent(*this, S, E, Place, TEXT("boost_off"), true);
                ReleaseEnginePost(Live.Boost, true);
                ReleaseEnginePost(Live.BoostLoop, true);
            }
        }
        if (bPowerChanged && !bOn)
        {
            if (Live.Spool != INDEX_NONE) PostEvent(*this, S, E, Place, TEXT("spool_stop"), true);
            Live.Stop = PostEvent(*this, S, E, Place, TEXT("stop"), true);
            Live.Shutdown = PostEvent(*this, S, E, Place, TEXT("shutdown"), true);
            ReleaseEnginePost(Live.Start, false);
            ReleaseEnginePost(Live.Spool, true);
            ReleaseEnginePost(Live.Loop, true);
        }
        if (bLog)
        {
            TArray<FString> Values;
            for (const auto& [Name, Value] : Live.Controls->Values) Values.Add(FString::Printf(TEXT("%s=%g"), *Name, Value));
            Values.Sort();
            UE_LOG(LogTemp, Display, TEXT("AUDIO_ENGINE emitter=\"%s\" power=%d thrust=%g boost=%d inside=%d loop=%d rtpcs=\"%s\""),
                   *Place.Label, bOn, Thrust, bBoost, S.bEngineListenerInside, Live.Loop, *FString::Join(Values, TEXT(" ")));
        }
    }
    return true;
}

void USCAudioSubsystem::UpdateEngineAudio(float DeltaTime)
{
    for (const auto& Weak : ActiveEngines)
    {
        const TSharedPtr<FSCAudioScene> Scene = Weak.Pin();
        if (!Scene) continue;
        FSCAudioScene& S = *Scene;
        const ASCVehicle* Vehicle = S.Vehicle.Get();
        if (!Vehicle) continue;
        const bool bInside = Vehicle->IsInsideLightArea(ListenerPos);
        const bool bPlayerVehicle = IsPlayerVehicle(*Vehicle);
        const bool bContextChanged = bInside != S.bEngineListenerInside || bPlayerVehicle != S.bEnginePlayerVehicle;
        S.bEngineListenerInside = bInside;
        S.bEnginePlayerVehicle = bPlayerVehicle;
        for (int32 Index = 0; Index < S.Engines.Num(); ++Index)
        {
            FSCEngineAudioPlayback& Live = S.Engines[Index];
            if (!Live.Controls) continue;
            const FSCEngineAudioEmitter& E = S.Manifest.EngineEmitters[Index];
            const bool bSpooling = Live.SpoolElapsed < E.SpoolSeconds;
            if (bSpooling) Live.SpoolElapsed += DeltaTime;
            if (bSpooling || Live.bDirty || bContextChanged) UpdateControls(S, E, Live, true, bInside, DeltaTime);
            if (bSpooling && Live.SpoolElapsed >= E.SpoolSeconds && Live.Spool != INDEX_NONE)
            {
                FSCAudioPlace Place;
                if (ResolvePlace(S, E, Index, Place))
                {
                    Place.EngineControls = Live.Controls;
                    PostEvent(*this, S, E, Place, TEXT("spool_stop"), true);
                    PostEvent(*this, S, E, Place, TEXT("spool_up_completed"), true);
                }
                ReleaseEnginePost(Live.Spool, true);
                Live.Spool = INDEX_NONE;
            }
        }
    }
}

void USCAudioSubsystem::ReleaseEnginePost(int32 Post, bool bRespectEvent)
{
    if (Post == INDEX_NONE) return;
    for (auto& [Id, I] : Instances)
        if (I.Group == Post && (!bRespectEvent || !I.bStopping))
            ScheduleStop(I, Clock, bRespectEvent ? 0.05f : 0.f); // the player's short release when an event supplies none
}

void USCAudioSubsystem::UpdateEngineVoice(const FSCAudioScene& S, const FInstance& I, FVoice& V, const FVector& Emitter)
{
    V.EngineRevision = I.Place.EngineControls->Revision;
    V.EngineDb = V.EngineAux = 0.f;
    float Pitch = V.PitchCents, Lpf = V.Lpf, Hpf = V.Hpf;
    for (const FSCAudioRtpcCurve* C : V.EngineCurves)
    {
        const float X = RtpcValue(S, I, C->Rtpc, Emitter);
        if (C->Param == TEXT("pitch")) Pitch += C->Curve.Eval(X);
        else if (C->Param == TEXT("lpf")) Lpf += C->Curve.Eval(X);
        else if (C->Param == TEXT("hpf")) Hpf += C->Curve.Eval(X);
        else if (C->Param == TEXT("game_aux_send_volume")) V.EngineAux += C->Curve.EvalDb(X);
        else if (FSCAudioBus::IsVoiceGain(C->Param) || FSCAudioBus::IsOutputGain(C->Param)) V.EngineDb += C->Curve.EvalDb(X);
    }
    for (const auto& [Blend, Child] : V.EngineBlends)
        V.EngineDb += BlendGainDb(S, I, S.Manifest.Nodes[Blend], Child, Emitter);
    if (!V.Component) return;
    const float Ratio = FMath::Pow(2.f, Pitch / 1200.f);
    if (V.LastPitch != Ratio) V.Component->SetPitchMultiplier(Ratio);
    V.LastPitch = Ratio;
    if (Lpf != V.LastLpf)
    {
        V.Component->SetLowPassFilterEnabled(Lpf > 0.f);
        if (Lpf > 0.f) V.Component->SetLowPassFilterFrequency(LowPassHz(Lpf));
        V.LastLpf = Lpf;
    }
    if (Hpf != V.LastHpf)
    {
        V.Component->SetHighPassFilterEnabled(Hpf > 0.f);
        if (Hpf > 0.f) V.Component->SetHighPassFilterFrequency(LowPassHz(100.f - Hpf));
        V.LastHpf = Hpf;
    }
}

void USCAudioSubsystem::ClearEngineAudio(FSCAudioScene& Scene)
{
    Scene.Engines.Reset();
    Scene.bEnginesOn = false;
    Scene.bEngineBoost = false;
    ActiveEngines.RemoveAll([&](const auto& Weak) { return Weak.Pin().Get() == &Scene || !Weak.IsValid(); });
}
