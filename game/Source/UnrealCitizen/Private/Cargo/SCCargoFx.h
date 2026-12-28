// The game's effects for the cargo drones at run time (WP-K4c hook-up). What plays comes from the data, through the
// archive (FFI), and the Niagara system for an effect reference from the naming rule SCFxBuild built it by
// (SCFxNames.h); no asset or effect name is written here.
//  - The tractor beam, its muzzle and its hit: the tractor record's action (FSCCargoDroneDefinition: beamEffects,
//    fireEffects, hitEffectName). The hit effect is a MaterialEffects custom effect: MaterialEffects.xml gives the FXLib
//    entry for the surface group of what it hits (a box), and that entry (sc_material_effect) its particle effect.
//  - A box hitting a ship: the ship record's CollisionMFXEntityParams.customEffect, resolved the same way.
//  - Both depend on what the box is made of: its package's surface group (FSCItemOccupancy::SurfaceGroup).
// Viewer choices (Config/FX/effects.json "runtime"): the contact threshold and rate limit (CryEngine's mfx_* thresholds
// are engine settings, not data).
// Without the archive, or a system not built on this machine, the effect is missing: the caller falls back (logged once).
#pragma once
#include "CoreMinimal.h"
#include "Cargo/SCCargoScenario.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
class ISCArchive;
struct FSCCargoFxMapping;

class FSCCargoFx : public TSharedFromThis<FSCCargoFx>
{
public:
    /** Effects.json "runtime": the least speed change (cm/s) along the contact normal a box hit plays its effect at, and
     *  the least time (s) between two effects of one box. */
    struct FRuntime
    {
        double ContactMinSpeedCmS = 0, ContactMinIntervalS = 0, ContactFullSpeedCmS = 0;
        bool bLoaded = false;
    };
    static const FRuntime& Runtime();

    /** Resolve the tractor's effects (once per definition): Beam / Muzzle at once; the hit depends on the box (Hit). */
    void Start(const TSharedPtr<ISCArchive, ESPMode::ThreadSafe>& InClient, const FSCCargoDroneDefinition& Drone);
    /** WP-O1-4b-3b: a prepared scenario's effects: the beam and muzzle as Start sets them, the hits and the contacts from
     *  the mapping the prep step resolved (FSCCargoFxMapping); InClient (may be null) for ships and surfaces it does not
     *  cover. */
    void StartPrepared(const TSharedPtr<ISCArchive, ESPMode::ThreadSafe>& InClient, const FSCCargoDroneDefinition& Drone, const FSCCargoFxMapping& Mapping);
    /** The archive's client once it is open, when the effects started without one: a ship nothing resolved yet asks it. */
    void UseClient(const TSharedPtr<ISCArchive, ESPMode::ThreadSafe>& InClient)
    {
        if (!Client && InClient) Client = InClient;
    }
    UNiagaraSystem* Beam() const { return BeamSystem.Get(); }
    UNiagaraSystem* Muzzle() const { return MuzzleSystem.Get(); }
    /** Reads ahead what the contacts with the ship of ShipEntity need whatever hits it: its record and MaterialEffects.xml. */
    void Expect(const FString& ShipEntity);
    /** Boxes of surface group Group will be here: what they can play is resolved ahead, so a first hit plays too (the
     *  tractor's on them, and theirs on the ship of ShipEntity; empty: no ship). */
    void Want(const FString& ShipEntity, const FString& Group);
    /** Whether an answer of what Want asked is still to come (it always does: one that fails is "none"). */
    bool IsPending(const FString& ShipEntity, const FString& Group) const;
    /** The tractor's hit on a box of surface group Group; null while it is being resolved (started on the first ask), when
     *  there is none, or for a box whose surface is not known (Group empty). */
    UNiagaraSystem* Hit(const FString& Group);
    const FSCCargoDroneDefinition::FStrengths& Strengths() const { return StrengthValues; }
    /** The effect a box of surface group Group plays hitting the ship of entity ShipEntity, and its scale range (the FXLib
     *  entry's minscale / maxscale); null as for Hit. */
    UNiagaraSystem* Contact(const FString& ShipEntity, const FString& Group, float& OutMinScale, float& OutMaxScale);
    /** Why the effects are missing, for a once-only log (empty when the tractor's are resolved). */
    FString Missing() const { return Why; }

private:
    TSharedPtr<ISCArchive, ESPMode::ThreadSafe> Client;
    FString StartedFor;
    FString HitName; // the tractor's hit effect: a MaterialEffects custom effect
    TStrongObjectPtr<UNiagaraSystem> BeamSystem, MuzzleSystem;
    FSCCargoDroneDefinition::FStrengths StrengthValues;
    FString Why = TEXT("not started");
    // MaterialEffects.xml: custom effect -> surface group -> `<FXLib>:<effect>` (lower-case keys).
    enum class EXml : uint8 { None, Loading, Ready, Failed } Xml = EXml::None;
    TMap<FString, TMap<FString, FString>> Custom;
    TArray<TFunction<void()>> AfterXml;
    /** An effect as resolved (System null: being resolved, none, or not built here). */
    struct FPlayed
    {
        bool bPending = false; // being resolved
        TStrongObjectPtr<UNiagaraSystem> System;
        float MinScale = 1, MaxScale = 1;
    };
    TMap<FString, FPlayed> Hits;                     // by surface group
    TMap<TPair<FString, FString>, FPlayed> Contacts; // by ship entity and surface group

    /** A ship's contact effect (CollisionMFXEntityParams.customEffect of its record; empty: none), read once. */
    struct FShipEffect
    {
        bool bKnown = false;
        FString CustomName;
        TArray<TFunction<void(FSCCargoFx&, const FString&)>> Waiting;
    };
    TMap<FString, FShipEffect> Ships; // by ship entity

    /** Then once MaterialEffects.xml is read, or cannot be (Custom is empty then). Needs Client. */
    void WithMaterialEffects(TFunction<void()> Then);
    void WithShipEffect(const FString& ShipEntity, TFunction<void(FSCCargoFx&, const FString&)> Then);
    /** What custom effect CustomName plays on surface group Group, through MaterialEffects.xml and its FXLib entry, then
     *  Done with it (System null: none), whatever fails on the way. What: for the log. */
    void ResolvePlayed(const FString& CustomName, const FString& Group, const TCHAR* What, TFunction<void(FSCCargoFx&, FPlayed&&)> Done);
    /** The built system of an effect reference (SCFxNames rule); null, logged once, when it is not built. */
    static UNiagaraSystem* Load(const FString& Reference, const TCHAR* What);
};
