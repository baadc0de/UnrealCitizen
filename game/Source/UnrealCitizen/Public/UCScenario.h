// WP-O1-4: UnrealCitizen's scenario — what a run puts in the world (an environment, a vehicle and its paint, where the
// player starts, the cargo setup and the music) — and the record the prep step (-run=SCPrepare) writes once the
// scenario's levels are prepared as assets. The game runs a scenario only from its record (UUCScenarioSubsystem).
#pragma once
#include "CoreMinimal.h"
#include "Misc/Optional.h"

struct FSCPaintVariant;

/** A scenario definition: Config/Scenarios/<id>.json. Version 2 (WP-F10, docs/work-packages/WP-F10-scenario.md §2) is a
 *  definition using any of "environments", "start_environment", "world", "terrain_mesh" or "placements"; there is no version field, and a
 *  definition without them reads exactly as before. Top-level unknown fields are tolerated; inside a placement or "terrain_mesh" an unknown
 *  key is refused. */
struct UNREALCITIZEN_API FUCScenario
{
    FString Id;          // the file's base name
    FString Title;       // "name"
    /** "environments": object container paths (*.socpak), unique under SameContainer; "environment" (exclusive with it) is
     *  a one-item list. Empty: the map's own hangar (or none, when the cargo setup is in space). */
    TArray<FString> Environments;
    /** "start_environment": the index into Environments the game loads (default 0; refused without environments or out of
     *  range). Not "player.start" (Start). */
    int32 StartEnvironment = 0;
    /** Environments[StartEnvironment], or empty: the environment the game loads (the start-only readers keep reading it). */
    FString Environment;
    /** "valley" (WP-W6): ground made by a generator, with what grows and lies on it, in place of "environment",
     *  "environments" and "world". Its one environment is "<Id>.valley", which exists only as a prepared level. Every value
     *  is named: what the valley is like at its middle, and the seed that everything random in it comes from. */
    struct UNREALCITIZEN_API FValley
    {
        int32 Seed = 0;
        FString Body;                            // the object container of the body whose plants and rocks it takes
        int32 Geology = 0, Soil = 0, Region = 0; // indexes into that body's lists
        int32 HeightMm = 0, TemperatureMc = 0;   // may lie below zero
        int32 RainMm = 0, SoilMm = 0;
        int32 SeasonPpm = 0; // 0 to 1,000,000
        /** The key as the generator's two commands read it: the same text for the same values. */
        FString KeyJson() const;
    };
    TOptional<FValley> Valley;
    /** "world": a route file under Config (e.g. World/phase1-route.json), slashes normalised; empty: none. Its route frames
     *  bind exactly Environments (CheckWorld, at source load and prep, never at runtime). */
    FString World;
    /** "placements": ships on the route's landing areas (requires "world"). Each landing area at most once, exactly one
     *  pilot, whose vehicle is the scenario's Vehicle (ignoring case) and whose landing area is in the start environment. */
    struct FPlacement
    {
        FString Vehicle;     // an entity class (compared ignoring case)
        FString LandingArea; // a route landing area's GUID
        bool bPilot = false;
    };
    TArray<FPlacement> Placements;
    /** One segment of a structured frame path below the system root (WP-F3's route form): "kind" (Container or Entity),
     *  "name" verbatim, "occurrence" among same-named siblings. Compared segment by segment, exactly. */
    struct FFrameSegment
    {
        FString Kind;
        FString Name;
        int32 Occurrence = 0;
        bool operator==(const FFrameSegment& O) const
        {
            return Kind.Equals(O.Kind, ESearchCase::CaseSensitive) && Name.Equals(O.Name, ESearchCase::CaseSensitive) && Occurrence == O.Occurrence;
        }
    };
    /** "terrain_mesh" (WP-F10 PR 2, requires "world"): the Hurston surface mesh around a kept route frame ("frame", whose
     *  parent chain includes a body frame with a route "terrain" entry, CheckWorld) of "texels" (1 to 64) texels each way
     *  from its centre. Unknown keys inside it (and inside a segment) are refused. */
    struct FTerrainMesh
    {
        TArray<FFrameSegment> Frame;
        int32 Texels = 0;
    };
    TOptional<FTerrainMesh> TerrainMesh;
    /** A frame path as the CLI's --frame takes it: compact JSON, [{"kind":…,"name":…,"occurrence":…}, …]. */
    static FString FrameJson(const TArray<FFrameSegment>& Frame);
    /** WP-F3's canonical text form (uc_pack::world::path_id): `<c|e><UTF-8 byte length>:<name>@<occurrence>;` per segment. */
    static FString FrameId(const TArray<FFrameSegment>& Frame);
    /** Read a frame path (a non-empty list of segment objects, each exactly kind/name/occurrence). */
    static bool ReadFrame(const TSharedPtr<class FJsonValue>& Value, TArray<FFrameSegment>& Out, FString& Error);
    FString Vehicle;     // "vehicle": the entity class (required)
    /** "skin": "default" or empty, an index into the vehicle's paints, or a part of a paint's name or palette id
     *  (USCViewerSubsystem::ResolvePaint). The prep step bakes it into the vehicle's level. */
    FString Skin;
    /** "player": {"camera": "first" | "orbit" | "fly" (default first), "start": a part of a teleport destination's label
     *  (first person; empty: where first person puts the player by default), and the body the prep step prepares
     *  (WP-O1-4b-2): "gender" (empty: the exporter's), "loadout" (a p4k loadout path; empty: the exporter's default),
     *  "weapons" (entity class names the loadout's weapons are kept to; empty: all), "spares" (the kept weapons' spare
     *  magazines on the armour; default true, as the viewer's bPlayerSpareAttachments)}. Each typed as written. */
    FString Camera = TEXT("first");
    FString Start;
    /** WP-F8 §8 (implementation note i29): "player.start_seat", the full id of a `Seat` pose of the primary vehicle
     *  (`vehicles[0]`, a pilot seat) where the player starts; required when the effective camera is first person.
     *  "player.start_mode": "seated" (the default: the player starts in that seat, the exit's floor decided when they
     *  stand up, by the motor against the ship and what it rests on) or "standing" (a walker at the seat's exit end, which
     *  prep grounds on the vehicle's own deck). "player.exit_witness" (seated only): prep also derives the exit on the
     *  vehicle's own deck, as a witness that it lands where §8 says. */
    FString StartSeat;
    FString StartMode = TEXT("seated");
    bool bExitWitness = false;
    FString PlayerGender, PlayerLoadout;
    TArray<FString> PlayerWeapons;
    bool bPlayerSpares = true;
    /** The prepared level of the scenario's player body (USCViewerSubsystem::PlayerLevelPath). */
    FString PlayerLevel() const;
    FString Cargo;       // "cargo": a cargo setup under Config/Cargo (its name); empty: none
    FString Music;       // "music": a soundtrack cue (its id or title); empty: none
    FString Json;        // the definition as read
    FString CargoJson;   // the cargo setup's file as read (empty without one)

    /** "skin" names the default paint (empty or "default", as USCViewerSubsystem::ResolvePaint reads it). */
    bool HasDefaultSkin() const;
    /** The vehicle classes a prepared record lists (FUCPrepared::Vehicles), in order: Vehicle first, then each placement's,
     *  without repeats (classes compared ignoring case; the first spelling kept). */
    TArray<FString> VehicleClasses() const;
    /** The index of the pilot's placement; INDEX_NONE without placements. */
    int32 PilotPlacement() const;
    /** WP-F3's same_container: two object container paths name one container (slashes normalised, a leading Data/ dropped,
     *  case ignored). */
    static bool SameContainer(const FString& A, const FString& B);

    /** <project>/Config/Scenarios. */
    static FString Directory();
    /** Parse a definition (Id names it); CargoJson, when the definition names a cargo setup, is that setup's file: its ship
     *  and environment, when it names them, must be the scenario's loaded (start) environment, and a setup in space takes
     *  no environment. Reads no other file (the route's checks are CheckWorld's). */
    static bool Parse(const FString& Id, const FString& Json, const FString& CargoJson, FUCScenario& Out, FString& Error);
    /** Read Config/Scenarios/<Id>.json and the cargo setup it names (Config/Cargo/<cargo>.json); with "world", the route
     *  file too (WorldFile), checked by CheckWorld. */
    static bool Load(const FString& Id, FUCScenario& Out, FString& Error);
    /** <project>/Config/<World>. */
    static FString WorldFile(const FString& World);
    /** The definition against its route (the route file's text, game/Config/World/*.json): every environment a route frame
     *  binds is listed and every listed environment is bound by a route frame; each placement's landing area is exactly one
     *  of the route's landing areas, in a listed environment; the pilot's is in the start environment. */
    bool CheckWorld(const FString& RouteJson, FString& Error) const;
    /** The definition file is there (a packaged game has none: it runs from the record alone). */
    static bool Exists(const FString& Id);
};

/** What the prep step prepared for a scenario: Content/SCPrepared/<id>.json, staged with a packaged game. */
struct UNREALCITIZEN_API FUCPrepared
{
    /** Version of the levels the prep step writes (pooled meshes and textures, constant materials, the staged audio beside
     *  them). Each prepared level carries it (<level>.cookformat beside the .umap); a level with another version is stale.
     *  Until record format 35 the record carried it too. History (it was USCCookLibrary::FormatVersion):
     *  2: WP-I1 review (screens: M_SC_Screen / _Translucent masters and per-face panel images; pooled meshes keyed by
     *  their section topology). 3: WP-I1 I1-5 (panel renders at their face aspect with owner values). 4, 5: WP-I1 fix
     *  passes (screen emission; panel renders' layout, glyphs, styles). 6: WP-A1 (the level's package audio staged beside
     *  it: Content/SCAudio/<level>). 7: WP-A1 A1-2 (the staged audio.json carries the bus effects). 8: hangar waypoints
     *  (ASCVehicle::Waypoints). 9: WP-I1-4 (a large button's background at its styled alpha; generated UI textures pooled
     *  under a key carrying this version). The hover renders, panel aims and usables are import-time records a prepared
     *  level does not keep yet. 10: WP-O1-4 (the prep step; levels and records written by -run=SCPrepare). 11: the WP-O1
     *  series review (a prepared vehicle saves the paint it was prepared with, ASCVehicle::ActivePaint). 12: WP-O1-4b-1a
     *  (rigs kept: rig meshes with editor source models and their skeletons saved under <root>/Rigs, the clip catalog
     *  saved with the actor, rig collision saved on the rig; a level prepared before has its rigs baked static). 13: the
     *  held clip layers saved (ASCVehicle::HeldPlayback; a clip played after the load keeps the landing gear deployed). 14:
     *  rig meshes with 16-bit skin weights, their source models carrying the bones, rig collision per material slot; the
     *  hangar's waypoint sources saved (a waypoint on a mechanism follows it). 15: rig meshes saved as copies (the
     *  import's stay as they are), the presented state saved (ASCVehicle::PresentedState), black vertex colours kept. 16: a rig's skin bones saved
     *  with its collision (a load scans no vertices). 17: rig collision baked in the rig's saved pose
     *  (USCRigComponent::CollisionPose: a load refits nothing). 18: the clip catalog's root
     *  rig mesh saved (USCClipCatalog::RootMesh, placed or not). 19: WP-O1-4b-1b doors
     *  saved (door records and interactions with their tags, ship doors with their sweeps, door controls and pad reach,
     *  door sensors, port rigs, the doors' fragment states, the physics grid). 20: the lift-driven doors saved. 21:
     *  WP-O1-4b-1b-2 lifts saved (FSCSavedLift, made again at load), the interaction network and the lift panels. 22: the audio scene's entity emitters saved; parts
     *  under an interaction anchor kept as components. 23: WP-O1-4b-1c screens and panels saved (screen faces with
     *  constant renders, panel aims, drawn panels with their render targets as assets, drawn again at load). 24: WP-O1-4b-1b-3 ladders,
     *  usables, seat records, light groups, the lights' authored state values and the room channels saved. 25: the
     *  manifest's interaction points saved (a seat route is pressed at one). 26: WP-O1-4b-2 the player body prepared (its own
     *  level: the kit actor with its rigs, its parsed kit and clips; the record names it, PlayerLevel). 27: its kit as one payload
     *  read whole, its package audio staged. 28: WP-O1-4b-2b the traversal clips (seats, ladders) prepared for the body
     *  (TraversalClips). 29: WP-O1-4b-3 the cargo setup's boxes prepared (a level per box entity, CargoLevels) and its
     *  tractor record kept (TractorRecordJson). 30: WP-O1-4b-3b the tractor's hit and the box contacts' effects resolved
     *  (CargoFxJson). 31: WP-O1-4c-1 the levels' media saved as SoundWave assets (ASCVehicle::CookedAudioMedia; UE decodes
     *  them), no longer staged as Ogg files. 32: WP-A1 door effects (audio.json classes carry `door`; the audio entities of
     *  loadout doors and their helper frames saved). 33: WP-A1 hangar doors (a socpak's animated placements are doors:
     *  their identity kept, their clips with Mannequin fragments). 34: a wildcard-only chrparams' loose CAFs are clips (the
     *  player kit's sniper fire clips). 35: WP-U6 (levels saved by the Unreal Engine 6 editor; a ship saved resting on its
     *  true lowest surface, ASCVehicle::LowestVisibleZ: the C2 stood 18.7 m above its floor). 36: the exporter's
     *  stand-in for a projector texture that it cannot read is an image that loads (its light is a square projector; it
     *  stayed a cone). 37: WP-P1 the ship's entrances (kind Entrance) among a vehicle's saved spawns.
     *  38: WP-L3 lights by the game's distance law and colour, none for a light that lights no surface.
     *  39: WP-R5 texture roles by shader and slot (glass with a decal sheet is drawn, a decal's dirt has its own mask).
     *  40: WP-U3b the glass's background is as far behind it as its material states (GlassRefractionDistance).
     *  41: WP-R5 smoothness of normal maps whose file is not called ddna (most armour and clothes).
     *  42: WP-V1 the parts of repeated usables (chairs, beds) stay components, so they can be used; slots of a Nanite mesh
     *  that draw nothing hold no material.
     *  43: WP-F8 a seat keeps an authored action that plays nothing (the Gladius's pilot seat has its boarding route).
     *  44: WP-F10 every texture of a source, however large they are together (the rest stop lacked 403).
     *  45: WP-A1 the player's items have their sounds (torch; drawing, holstering, aiming and firing a weapon).
     *  46: WP-P2 the player's kit has the hands' and aim poses of the weapons (saved kit version 3).
     *  47: WP-P2 the kit has the weapons' own motion and the poses at the sights (saved kit version 4).
     *  48: WP-P2 the kit has the player's breathing (saved kit version 5).
     *  49: WP-A1-4 the parts of a fragment for the hull and for each landing gear leg are told apart (FSCClipFragment::Contexts,
     *  USCRigComponent::ScopeContext).
     *  50: WP-A1-4 the clips' fragments have their sounds (FSCClipFragment::Sounds).
     *  51: WP-P6-4 the usables have their places and clips (FSCUsableTarget::Slots).
     *  52: WP-P5-2 a lift's gateway doors include the hull's doors that a shaft's door opens (FSCSavedLift).
     *  53: WP-P5-2 the places to call a lift from outside are kept (ASCVehicle::LiftPoints).
     *  54: WP-D1 the paints that fit the ship, each with its palette, the materials' own default palettes, and which attached
     *      parts wear the ship's look.
     *  55: WP-K4 a cargo box knows what its colliders are made of (FSCItemOccupancy::SurfaceGroup).
     *  56: WP-D1 a ship that shares its vehicle file has the ports and parts of its own modification of it.
     *  57: WP-P6 saved seats accept linked gateway opening dependencies.
     *  58: WP-P6 saved seats distinguish an authored look-only Idle.
     *  59: WP-P6 authored turret seats without a flight capability are saved as Crew.
     *  60: WP-P6 saved seat transitions retain the authored interior entrance flag.
     *  61: WP-I1 placed switches and their links to hull doors are saved in the interaction network.
     *  62: WP-P6 saved seats retain Host attachments and template-free body actions. Controller clips resolve wildcard names.
     *  63: WP-A1 saved clip catalogues carry sound-only Mannequin options.
     *  64: WP-P6 saved seats and dashboards retain limb targets, joint input curves and pedal rest poses.
     *  65: WP-P6 saved ladder moves, contact settings and geometry.
     *  66: WP-R3 saved clips keep the item port of an independent loadout rig.
     *  67: WP-L4 prepared levels save native interior projector decals.
     *  68: WP-A1-5 the player kit and collider materials retain their footstep data.
     *  69: WP-D1 saved clips name the items that they are for; a part has the clips that its rig file names.
     *  70: WP-I1 door pads keep the links, states and state renders' buttons of their light buttons (DoorPanelLocks,
     *      FSCPanelAim::States).
     *  71: WP-P3 a vehicle saves the volumes that its moving parts add to its physics grid; they are no colliders any more.
     *  72: WP-L3 prepared environments save the authored far camera fade on local lights.
     *  73: WP-P6 saved ladders step off at a middle deck and end a climb at the highest one.
     *  74: WP-A1-6 the ship's staged audio carries its engine emitters.
     *  75: WP-P5-3 a place saves its loading platforms: the doors that move together and their light group.
     *  76: WP-R5 materials: a file without Specular or Shininess has 0; a part without a palette has the game's default.
     *  77: WP-F2 a saved door without a close clip closes by its open clip in reverse.
     *  78: WP-R5 the engine's glow is on the thrusters' meshes only; unlit relief decals of the forward pass are drawn.
     *  79: WP-R5 pane prints and authored screen glow textures are saved with their materials.
     *  80: PIPE-8 (game 5.0) the staged audio of a vehicle or a place says how its reverbs' channels are laid out.
     *  81: WP-W6 J generated valley ground and vegetation.
     *  82: a vehicle knows the slots of its engine glow, and all three limits of the control.
     *  83: WP-U2 the Illum second blend layer and the HardSurface / LayerBlend hue lookup.
     *  84: WP-W6 valley plants save their rigs and shared wind tracks.
     *  85: WP-U2 the pictures and parameters of force fields, and blended surfaces that move.
     *  86: WP-L4 PR 1 moves in step with the package cache's light fog multiplier.
     *  87: WP-L4 PR 3 saves authored fog volume meshes and fog lights. */
    static constexpr int32 StampFormat = 87;
    /** Version of this record's schema (split from StampFormat: a level's content does not change with the record's
     *  schema). 34 and before: StampFormat's number. 35: WP-F10 (the scenario's environments, vehicles, world and bundle
     *  with their packs under Content/SCPacks/<id>/, placements, level digests, provenance); it also gained, at 35,
     *  terrain_level (#99), the actor pack and an always-present bundle (#106) and player_start (#107). 36: WP-K4 a cargo
     *  setup's tractor record is always there (the drones' values have no other source), its effects are by the boxes'
     *  surface. */
    static constexpr int32 RecordFormat = 36;

    int32 Format = 0;
    FString Scenario;        // the scenario's id
    FString Definition;      // the scenario's definition as prepared (the run plays this copy)
    FString CargoDefinition; // its cargo setup as prepared (empty without one)
    FString EnvironmentLevel; // long package name; empty when the scenario has no environment
    FString VehicleLevel;     // long package name (the paint baked in)
    FString PlayerLevel;      // long package name of the player body's level (WP-O1-4b-2; shared by scenarios with the same body)
    FString TraversalClips;   // package of the seat and ladder clips read for that body (WP-O1-4b-2b, TraversalClipsPath)
    /** WP-O1-4b-3: the cargo setup's box entities and their prepared levels (CargoLevelPath; shared by scenarios), and the
     *  tractor record the setup names as DataCore answered at prep (empty only without a setup). */
    TMap<FString, FString> CargoLevels;
    FString TractorRecordJson;
    /** WP-O1-4b-3b: the tractor's hit and the box contacts with the scenario's ship and obstacles, resolved at prep for the
     *  surfaces of its boxes (FSCCargoFxMapping as JSON; empty: none resolved). */
    FString CargoFxJson;
    /** WP-O1-4b-3c: the cargo setup's obstacle entities and their prepared levels (the default-paint ship level,
     *  USCViewerSubsystem::ShipLevelPath; an extra instance streams it). Extra instances of the scenario's own ship stream
     *  its vehicle level. */
    TMap<FString, FString> ObstacleLevels;
    /** WP-O1-4b-3c: the soundtrack catalogue as read at prep (JSON rows, as the archive answers) and the scenario's cue
     *  saved as a SoundWave asset (cue id -> MusicWavePath); empty when the scenario names no music. */
    FString MusicCatalogueJson;
    TMap<FString, FString> MusicWaves;
    /** The save id (stamp) of each wave as this prep left it: a wave another scenario's prep saved again (a newer archive's
     *  recording) makes this record stale. */
    TMap<FString, FString> MusicWaveIds;
    /** Where the prep step saves a music cue's wave. */
    static FString MusicWavePath(const FString& CueId);
    /** The cue a scenario's music names in a catalogue (its id, else its title ignoring case; as the run and the prep step
     *  find it); empty when none does. */
    static FString ResolveMusicCue(const FString& CatalogueJson, const FString& Music);
    /** Where the prep step saves a cargo box entity's level. */
    static FString CargoLevelPath(const FString& Entity);
    FString Archive;          // the archive builds the levels were prepared from, comma-separated (information)
    FString PreparedAt;       // UTC, ISO 8601
    /** WP-N6b: the content digests (BLAKE3, lowercase hex) of the simulation packs the prep step wrote for the vehicle and the
     *  environment (SimPackFile beside each level; docs/pu/simulation-pack.md); empty: none written (a record from before). */
    FString VehiclePackDigest;
    FString EnvironmentPackDigest;

    /** WP-F10, record format 35 (docs/work-packages/WP-F10-scenario.md §3). The singular fields above are the start
     *  environment's and the pilot ship's entries. Every list is derived from the record's definition copy (Problem). */
    struct FEnvironmentEntry
    {
        FString Source;     // the definition's object container path, as listed
        FString Level;      // USCViewerSubsystem::EnvironmentLevelPath(Source)
        FString Pack;       // EnvironmentPackPath(scenario, index), relative to Content/
        FString PackDigest; // the pack's BLAKE3 trailer, lowercase hex
        /** "presentation": the environment actor's saved transform in its level (a translation only), the rigs' state
         *  and the ship bay part PlaceOnFloor used (empty: none). */
        FVector TranslationCm = FVector::ZeroVector;
        FString Rigs;
        FString ShipBay;
    };
    struct FVehicleEntry
    {
        FString Record;     // the archive's bare class name
        FString PaintKey;   // the resolved paint variant key (PaintKey), empty for the default paint
        FString Level;      // VehicleLevelPath(Record, PaintKey)
        FString Pack;       // VehiclePackPath(scenario, index)
        FString PackDigest;
    };
    struct FWorldEntry
    {
        FString Route;       // the definition's "world"
        FString RouteDigest; // BLAKE3 of the route file
        FString Pack;        // WorldPackPath(scenario)
        FString PackDigest;
    };
    /** WP-F8 §3.5: the actor pack (the player's `actor` section, written by `scviewer actor-pack <class>` for the class the
     *  prep step's configuration names), in every record, the bundle's last input. */
    struct FActorEntry
    {
        FString Pack;       // ActorPackPath(scenario)
        FString PackDigest;
    };
    struct FBundleEntry
    {
        FString Pack;           // BundlePackPath(scenario)
        FString Digest;
        TArray<FString> Inputs; // the pack digests merged, in BundleInputPacks' order: [world] + environments + vehicles + actor
    };
    struct FPlacementEntry
    {
        int32 Id = 0;               // its index in the definition's placements
        FString Vehicle;            // the definition's
        int32 VehicleIndex = 0;     // into Vehicles
        FString LandingArea;        // the definition's
        FString Environment;        // the landing area's environment (an Environments source)
        int32 EnvironmentIndex = 0; // into Environments
        FString Pad;                // <mount>/<landing area>
        bool bPilot = false;
    };
    /** WP-F10 PR 2: the terrain level (the "terrain_mesh" glb imported as a static mesh into its own level). Its stamp
     *  records, at save time, the imported glb's BLAKE3, the bundle digest, the frame, texels and the writer digest
     *  (SCPrepareTerrain); the deep check compares them with this entry, the bundle, the definition and provenance. */
    struct FTerrainLevelEntry
    {
        FString Level;                                // TerrainLevelPath(scenario, frame, texels)
        TArray<FUCScenario::FFrameSegment> Frame;     // the definition's terrain_mesh.frame
        FString MeshDigest;                           // BLAKE3 of the glb the level imported
    };
    TArray<FEnvironmentEntry> Environments;
    TArray<FVehicleEntry> Vehicles;
    TOptional<FWorldEntry> World;   // exactly when the definition has "world"
    /** WP-F8 §3.5 (amends WP-F10 §3): the actor pack and the bundle are in every record, worldless ones included; optional
     *  here only so that Parse reads an older record and Problem refuses it by name. */
    TOptional<FActorEntry> Actor;
    TOptional<FBundleEntry> Bundle;
    TOptional<FTerrainLevelEntry> TerrainLevel; // exactly when the definition has "terrain_mesh"
    /** WP-F8 §8 (implementation note i29): the prepared start, exactly when the definition names `player.start_seat`: the
     *  primary vehicle (index 0), the seat's full pose id (equal to the definition's), the start's mode ("seated": the player
     *  starts in the seat, no walker at prep; "standing": a walker at its exit end) and, exactly for a standing start or a
     *  seated start with "exit_witness", the exit end's feet in whole millimetres in the ship frame and its facing in µdeg,
     *  derived on the vehicle's own deck (`scviewer scenario-start`; the deep check re-derives them through scenario-verify). */
    struct FPlayerStartEntry
    {
        int32 VehicleIndex = 0;
        FString Seat;
        FString Mode = TEXT("seated");
        bool bExit = false; // FeetMm and FacingUdeg are recorded
        FIntVector FeetMm = FIntVector::ZeroValue;
        int64 FacingUdeg = 0;
    };
    TOptional<FPlayerStartEntry> PlayerStart;
    /** The terrain level of a frame and a window (derived from the frame's canonical form and texels, never from a name's
     *  meaning), scoped by scenario (WP-F8 §8, finding r11-1: each record its own level and stamp):
     *  /Game/SC/Terrain/Maps/<scenario>/<last segment's name, sanitised>_t<texels>_<CRC of scenario|FrameId|texels>. */
    static FString TerrainLevelPath(const FString& Scenario, const TArray<FUCScenario::FFrameSegment>& Frame, int32 Texels);
    TArray<FPlacementEntry> Placements;
    /** Every level the record names (NamedLevels) -> its level digest (BLAKE3 over the level's canonical listing). */
    TMap<FString, FString> LevelDigests;
    /** "provenance": the archive build the packs and levels came from, the BLAKE3 of the pack writer prep ran and the
     *  level stamp format. */
    FString ProvenanceArchive;
    FString ProvenanceWriter;
    int32 ProvenanceStampFormat = 0;

    /** Where a format-35 scenario's packs live, relative to Content/: SCPacks/<scenario>/env-<i>.ucpack,
     *  vehicle-<i>.ucpack, world.ucpack, actor.ucpack (WP-F8 §3.5), bundle.ucpack. */
    static FString EnvironmentPackPath(const FString& Scenario, int32 Index);
    static FString VehiclePackPath(const FString& Scenario, int32 Index);
    static FString WorldPackPath(const FString& Scenario);
    static FString ActorPackPath(const FString& Scenario);
    static FString BundlePackPath(const FString& Scenario);
    /** WP-F8 §3.5 (finding r10-12): the bundle's inputs in order, as (pack path relative to Content/, pack digest): the world
     *  when the record has one, each environment, each vehicle, then the actor (when recorded). The one rule in Unreal: the
     *  prep step merges these packs in this order and Problem requires bundle.inputs to be their digests (Rust's is
     *  scenario_verify::bundle_inputs); a test never lists inputs itself. */
    TArray<TPair<FString, FString>> BundleInputPacks() const;
    /** The digests of BundleInputPacks, in its order: what bundle.inputs must be. */
    TArray<FString> BundleInputs() const;
    /** A paint's level variant key (the paint's palette id, else its subgeometry tag, else its name, and a hash of all
     *  three), as the prep step resolves a skin to; recorded as a vehicle entry's paint_key. */
    static FString PaintKey(const FSCPaintVariant& Paint);
    /** The prepared level of a vehicle class with a paint key (empty: the default paint): ShipLevelPath, derived from the
     *  record alone (no manifest), so shallow verification binds a vehicle entry's level to its class and paint. */
    static FString VehicleLevelPath(const FString& Class, const FString& PaintKey);
    /** Every level the record names, each once, in a stable order: the environments', the vehicles', the singular vehicle,
     *  environment and player levels, the cargo boxes' and the obstacles', the terrain level (the key set of LevelDigests). */
    TArray<FString> NamedLevels() const;

    /** <level>.ucpack beside a prepared level's .umap: the simulation pack of the asset the level was prepared from. */
    static FString SimPackFile(const FString& Level);
    /** A pack file's content digest, checked against its trailer (the BLAKE3 of every byte before it), as lowercase hex;
     *  false with Error when the file does not read, is not a v2 pack or its trailer disagrees. */
    static bool SimPackDigest(const FString& File, FString& OutDigest, FString& Error);

    /** <level>.cookformat beside a prepared level's .umap (or asset's .uasset): the format it was prepared in, the archive
     *  build it was prepared from, an id new with each save (WP-O1-4b-2b) and, for the traversal clips, the ids of the levels
     *  they were read from (one line each), written once it saved. */
    static FString StampFile(const FString& Level);
    /** The archive build a level's stamp names (empty: none, e.g. a level stamped before WP-O1-4a's review). */
    static FString LevelBuild(const FString& Level);
    /** The id a level's stamp names (new with each save; empty: none). */
    static FString LevelId(const FString& Level);
    /** The ids of the levels the traversal clips were read from (body|vehicle|environment), from the levels' stamps now
     *  (Sources: what to write in the clips' stamp; empty when a level the record names has none) or from the clips' stamp
     *  (Recorded). The clips are current only while the two agree and are not empty: a level saved again since (by this
     *  scenario's prep or another's sharing it) makes them stale. */
    FString TraversalSources() const;
    static FString RecordedSources(const FString& TraversalClips);
    /** The level exists and was prepared in StampFormat, its stamp complete (format, build, the save's id) (a packaged
     *  game, which has no stamps, only checks it exists: the packaging refuses unstamped levels). Reads no archive. */
    static bool IsLevelCurrent(const FString& Level);
    /** Prep only (WP-F10 §3): the level is current and its stamp names the archive build Build (a level from another
     *  build is prepared again). */
    static bool IsLevelBuiltFrom(const FString& Level, const FString& Build);
    /** <project>/Content/SCPrepared, and the record of a scenario in it. */
    static FString Directory();
    static FString File(const FString& Id);
    static bool Parse(const FString& Json, FUCPrepared& Out, FString& Error);
    FString ToJson() const;
    /** False with Error when the scenario has no record (not prepared), it does not read, or it is another scenario's
     *  (its embedded "scenario" is not Id). */
    static bool Load(const FString& Id, FUCPrepared& Out, FString& Error);
    /** As Load, from RecordFile (WP-F10: -ScenarioRecord=<path>, a candidate record beside the published one): the same id
     *  check. */
    static bool LoadFrom(const FString& Id, const FString& RecordFile, FUCPrepared& Out, FString& Error);
    bool Save(FString& Error) const;
    /** Why the game cannot run the scenario from this record (empty: it can), the shallow check (WP-F10 §4): another record
     *  format; the record's lists not exactly those its definition copy requires (environments, vehicles, world, actor, bundle,
     *  placements, their pack paths and levels, the singular fields, the player level and traversal clips, the level
     *  digests' key set); a level that is not current (missing, or a preparation that did not finish: no stamp); or — when
     *  Source (the definition on disk) is given — a definition or cargo setup changed since it was prepared. Reads no pack
     *  and no Config file. Each answer ends with what to do. */
    FString Problem(const FUCScenario* Source, TFunctionRef<bool(const FString& Level)> LevelCurrent,
                    TFunctionRef<bool(const FString& Ship, bool bFleetShip)> HasGarageDetails) const;
    /** As above, the Garage details taken as prepared (tests of the other rules). */
    FString Problem(const FUCScenario* Source, TFunctionRef<bool(const FString& Level)> LevelCurrent) const;
    /** The game's and the packaging's answer: the levels' stamps and the shared Garage details table. */
    FString Problem(const FUCScenario* Source) const;
    /** The command that prepares the scenario. */
    static FString PrepareCommand(const FString& Id);
};
