// Cargo scenario (WP-K1, content): ship and environment it is meant for, the stock to put on grids (box entities,
// counts, commodity), drone docks, and the drone definition (which tractor-beam record, flight limits).
// Loaded from game/Config/Cargo/<name>.json via UUCSettings::CargoScenario / -SCCargoScenario=, or a game scenario's
// prepared copy (UCScenario.h: its "cargo").
#pragma once
#include "CoreMinimal.h"
#include "Cargo/SCCargoTypes.h"

class ISCArchive;

/** Which grid: the vehicle's or the environment's, by index in export order, or the first whose port path / entity
 *  contains Match (case-insensitive). */
struct UNREALCITIZEN_API FSCCargoGridSelector
{
    ESCCargoGridKind Kind = ESCCargoGridKind::Vehicle;
    int32 Vehicle = 0; // which of the scenario's vehicles (0: the loaded one, then the extra instances in order)
    int32 Index = 0;
    FString Match;
};

struct UNREALCITIZEN_API FSCCargoStockEntry
{
    FString Entity; // box entity class (exported as a package for its mesh and occupancy)
    int32 Count = 1;
    FName Commodity;
    FText CommodityLabel;
    /** Optional lattice cell (min corner) and yaw for every box of the entry (content: e.g. a stacked column); without,
     *  the planner's best fit. */
    TOptional<FIntVector> Origin;
    bool bRotated = false;
    FName Owner; // whose boxes; None = the grid's owner (the player on shared grids)
};

struct UNREALCITIZEN_API FSCCargoStock
{
    FSCCargoGridSelector Grid;
    TArray<FSCCargoStockEntry> Boxes;
};

struct UNREALCITIZEN_API FSCCargoDockSpec
{
    FSCCargoGridSelector Grid;
    int32 Drones = 0;
};

/** Lift from a DataCore tractor-beam action. The scenario names the record and the action; every value is the record's,
 *  read at prep (the prepared record keeps it) or from the open archive, and zero until then: there is no copy to fall back
 *  on. Flight limits are viewer choices (no drone entity exists in the game data). */
struct UNREALCITIZEN_API FSCCargoDroneDefinition
{
    FString TractorRecord, TractorRecordGuid, TractorAction;
    /** The record as it is asked for: its name, else its GUID. */
    const FString& TractorRecordName() const { return !TractorRecord.IsEmpty() ? TractorRecord : TractorRecordGuid; }
    double MaxForceN = 0;
    double MinDistanceM = 0, MaxDistanceM = 0, FullStrengthDistanceM = 0;
    /** maxVolume: what one beam takes, applied in SCU (the unit the boxes' occupancy volume is authored in): a larger box
     *  needs more beams together.
     *  volumeForceCoefficient: read and logged, not applied. In the client it is the share of its force a beam loses,
     *  linearly, as its target's volume approaches maxVolume (StarCitizen.exe 4.10.201.48085 sub_145ec0670); that volume
     *  comes from the target's physics (mass over density, sub_145ec8f50), so it reads as cubic metres, not SCU. */
    double MaxVolume = 0, VolumeForceCoefficient = 0;
    /** maxAngle: the cone (degrees off the emitter's aim) the beam holds within (round 5: how far below level a drone's
     *  hold may point). */
    double MaxAngleDeg = 0;
    /** The tractor's effects (WP-K4c), from the same action: its beam (beamGroup.beamEffects[0].particleEffect) and
     *  muzzle (fireEffects[0].firstPerson) particle effect references (`<GUID>|<library>.<effect>`), and its hit effect,
     *  a MaterialEffects custom effect name (beamGroup.hitEffectName). Empty without the record. */
    FString BeamEffect, MuzzleEffect, HitEffectName;
    /** beamStrengthValues: the effects' EmitterStrength by beam state (stable: holding its target, unstable: a target
     *  not under control, noTarget), the impact's (controlling / invalid target), and beamEffectBlendCoeff, the rate
     *  (1/s) at which the shown strength approaches the state's. bSet only once read from the record. */
    struct FStrengths
    {
        double Stable = 0, Unstable = 0, NoTarget = 0, ImpactControlling = 0, ImpactInvalid = 0, BlendCoeff = 0;
        bool bSet = false;
    } Strengths;
    /** Take the tractor values from a DataCore record JSON (sc_datacore_record's shape, `__type`; the CLI's `_Type_`
     *  also accepted): the SWeaponActionFireTractorBeamParams object named TractorAction. False (values unchanged) with
     *  Error, which names the record, when it has no such action or the action lacks a value the drones work with. */
    bool ApplyTractorRecord(const FString& RecordJson, FString& Error);
    /** The prep step's read: asks the archive for the record (blocks) and applies it; OutJson is the record as answered.
     *  False with Error naming the record when it cannot be read or does not apply. */
    bool ReadTractorRecord(ISCArchive& Client, FString& OutJson, FString& Error);
    float MaxSpeedMS = 0, MaxAccelMS2 = 0, ClearanceMarginM = 0, FormationSpacingM = 0;
    /** Jerk limit (m/s^3), drone mass (kg), the least acceleration a loaded team must keep (m/s^2), and how far a box is
     *  drawn along its grid's normal (beyond its own height) before it flies free (m). Viewer choices. */
    float MaxJerkMS3 = 0, DroneMassKg = 0, MinLoadAccelMS2 = 0, NormalClearanceM = 0;
    /** Gusts in atmosphere (viewer choices): position wander (cm), wobble (degrees) and base frequency (Hz) of an empty
     *  drone at rest; less under load, a little more at speed. */
    float SwayAmplitudeCm = 4, SwayTiltDeg = 3, SwayFrequencyHz = 0.3f;
};

struct UNREALCITIZEN_API FSCCargoScenario
{
    FString Path, Name, Ship, Environment;
    /** Air where the drones fly (gusts): no data signal names a room's atmosphere, so the scenario says so; when it does
     *  not, a scenario with an environment (a hangar: pressurised) has air, one without does not (vacuum). */
    bool bAtmosphere = false;
    /** Owners (multi-owner hangars): the player's id, labels of the others, and the owner of each vehicle (index 0 the
     *  loaded ship; more entries spawn more instances of the scenario's ship). */
    FName Player = TEXT("you");
    TArray<TPair<FName, FText>> Owners;
    TArray<FName> VehicleOwners;
    TArray<FSCCargoStock> Stock;
    TArray<FSCCargoDockSpec> Docks;
    FSCCargoDroneDefinition Drone;

    /** Space (WP-K3): no environment (the ships float where they are placed), no gravity, no atmosphere. */
    bool bSpace = false;
    /** The space sun's illuminance in lux (`sun_lux`; viewer choice); unset (< 0): the viewer's default. */
    double SunLux = -1;
    /** Where each vehicle is (index as VehicleOwners, metres and degrees); unset: placed on free floor beside the first. */
    TArray<TOptional<FTransform>> VehiclePoses;
    /** Other entities placed as they are (asteroids around the ships in space): obstacles to the drones and loads. */
    struct FObstacle
    {
        FString Entity;
        FTransform Pose;
    };
    TArray<FObstacle> Obstacles;
    /** Stock put down loose (WP-K2): at a pose, or at free reachable spots drawn from the scenario's seed. */
    struct FLoose
    {
        FString Entity;
        int32 Count = 1;
        FName Commodity, Owner;
        FText CommodityLabel;
        TOptional<FTransform> At;
    };
    TArray<FLoose> Loose;
    int32 Seed = 1;

    bool IsSet() const { return !Path.IsEmpty(); }
    /** Distinct box entities of the stock. */
    TArray<FString> Entities() const;
    static bool Load(const FString& File, FSCCargoScenario& Out, FString& Error);
    static bool Parse(const FString& Json, FSCCargoScenario& Out, FString& Error);
};
