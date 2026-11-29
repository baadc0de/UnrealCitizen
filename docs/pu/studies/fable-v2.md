# Feasibility study: Orrery parts for a multiplayer persistent-universe UnrealCitizen

Analyst report (Fable), 2026-11-29. Read-only study: nothing was modified or built in either repository.

**How to read the citations.** Paths starting with `orrery:` are relative to `out/orrery` (shallow clone, one commit
`afc8eef`, 2026-09-07). All others are relative to the UnrealCitizen repository root. Line numbers were collected by a
file survey and spot-checked; the ones I re-opened myself are marked **[v]**. Statements marked **[inferred]** are my
reasoning or recalled general knowledge, not something read in code. **[doc]** means a claim that exists only in
Orrery's documents, with no committed data or code behind it that I could find.

---

## 1. Executive verdict

**Feasible with caveats.** The slice (spawn at a station, fly, quantum-travel, land, a handful of players, log off and
back on) can be built, and a specific subset of Orrery is worth taking. But three facts set the cost:

1. **UnrealCitizen has no moving ships, no flight, no planets, no networking and no gameplay persistence today.** Ships
   are static actors; the game is a very good "inside a parked ship in a hangar" simulator. Most of the slice is new
   work that Orrery does not supply either: Orrery contains no flight model, quantum travel, planet, atmosphere or
   landing code.
2. **Orrery's value is its engine-neutral core and its server side** (wire types, deterministic core, C-ABI sim host,
   persistence daemon with leases, identity). Its client-side networking stack is built from Bevy plugins and cannot be
   linked into Unreal as it stands; its Unreal integration is four research spikes on UE 5.8 / Linux, never run on
   Windows or 5.9, under an ADR that is still "Proposed".
3. **The 10k-per-shard target on 6 servers rules out a server-authoritative Unreal design** (it falls short on CPU by
   roughly 2.5–8× and has no answer for a 300-player hub). A peer-authoritative design fits the budget on paper, but
   Orrery's own evidence stops at 32 simulated peers, 8 real-NAT peers and one persistence box. Everything between
   there and 10k is projection, and two components the projection depends on (the "field host" and a durable
   coordinator) do not exist.

**Recommendation:** architecture **B-lite** (section 5): Orrery's engine-neutral simulation core in-process behind a C
ABI, Unreal as presentation and input host with its NetDriver unused, peer authority over one's own avatar and ship
from the first day, Orrery's `persistd` as lease arbiter and store. This is a **scaling path, not a planned pivot**:
the slice runs in Orrery's "mesh" regime (≤ 8 peers) and grows by adding regimes and servers, without discarding the
slice's simulation, wire or storage design. The honest qualifier: several steps on that path are new builds that
nobody has made yet.

---

## 2. What UnrealCitizen has today

### 2.1 Present and reusable

| Area | What exists | Where |
|---|---|---|
| Ships | `ASCVehicle : AActor`, one class for ships, hangars and the player kit; hybrid Nanite / skeletal actor built from game data | `plugins/SCBridge/Source/SCBridge/Public/SCVehicle.h:236` **[v]** |
| Several ships | `FSCVehicleInstances` (id 0 = loaded ship, extras from 1), `Spawn`, `FindFreeFloor`; RPC `/ship/spawn` | `plugins/SCBridge/Source/SCBridge/Public/SCVehicleInstances.h:33-36,100-112` |
| Placement | `RestOnLandingGear`, `USCPlacementLibrary`, hangar ship bay lookup | `SCVehicle.h:549`, `Public/SCPlacement.h:9`, `Public/SCEnvironment.h:32` |
| Player | `ASCFirstPersonCharacter : ACharacter` on stock `UCharacterMovementComponent`; body, first / third person | `Public/SCFirstPersonCharacter.h:73` **[v]**, `Private/SCFirstPersonCharacter.cpp:61-115` |
| Collision | Game's own CryPhysics proxies; physics-grid rule (hull ignored inside the grid volume); colliders ride rig bones for doors and ramps | `SCVehicle.h:582-590`, `SCFirstPersonCharacter.cpp:230-245`, `Private/SCSkeletalCollision.cpp` |
| Seats, ladders | `FSCSeatRuntime` phase machine; sitting disables CMC and capsule and snaps to the seat; role recorded (`Driver` / `Crew`) | `Private/SCSeatRuntime.h:15-33`, `SCSeatRuntime.cpp:279-316`, `Public/SCSeatRecords.h:8` |
| Doors, lifts, panels | State as UPROPERTYs on the vehicle; clip playback in `Tick`; `OrderShipDoor` with role refusals; `FSCLift` | `SCVehicle.h:245-269,400,426,692-696`, `Public/SCLift.h:152` |
| Ownership seed | Ship Link roles `None / Owner / Crew / Guest`, pairings keyed by actor name | `Public/SCShipLinkSubsystem.h:12,72` **[v]** |
| Garage | Fleet list (entity names) in config; retrieval to a ship bay | `game/Source/UnrealCitizen/Public/UCSettings.h:14`, `Public/SCGarageSubsystem.h:57` |
| Places | Object containers (`*.socpak`) exported live in editor/viewer builds; two cooked hangar levels; a "space" preset (zero gravity, a transient sun) | `Public/SCViewerSubsystem.h:186-202,264`, `Private/SCViewerSubsystem.cpp:616-640` **[v: gravity line 627]** |
| Rust ↔ UE seam | A Rust `cdylib` behind a hand-written C header, linked through a `ThirdParty` module, on Win64 / MSVC | `crates/scbridge-ffi/Cargo.toml:8` **[v]**, `plugins/SCBridgeImport/Source/ThirdParty/SCBridgeLib` **[v]** |
| Raw game data | `sc_datacore_record` returns any DataCore record as JSON | `crates/scbridge-ffi/include/scbridge.h:190` **[v]** |
| Scripted control | Localhost HTTP/JSON debug harness on port 8770, compiled out of Shipping. This is a test channel, **not** game networking | `Public/SCRpcSubsystem.h:12`, `Private/SCRpcSubsystem.cpp:1003-1004` |

Size: about 45k lines of C++ in `plugins/SCBridge`, 30k in `game/Source`, 20k in `plugins/SCBridgeImport`, 9k lines
of Rust in `crates/`.

### 2.2 Missing for the slice

- **Ship motion of any kind.** No movement component, physics body, velocity, IFCS, or pilot input. Thrusters are a
  visual preview only (`SCVehicle.h:720-724`, `Private/SCThrusterPreview.cpp:63`); the WP-M4 verification records that
  neither ship moved. The pilot seat is explicitly not wired to flight
  (`docs/work-packages/WP-P6-seats-ladders-boarding.md:164`).
- **Standing in a moving ship.** Only lifts move a base under the player (`Private/SCLift.cpp:194`). There is no logic
  for a walking player inside a ship that translates and rotates.
- **Worlds.** No planet, moon, terrain, atmosphere, station exterior, solar-system layout or quantum travel. No World
  Partition, origin rebasing or sky atmosphere anywhere in source or config (0 matches **[v]**). StarBreaker's socpak
  reader puts `PlanetAreaEntity` and `LandingArea` on its skip list (`vendor/StarBreaker/.../socpak.rs:1387-1417`).
- **Networking.** Zero uses of Unreal replication: no `bReplicates`, `DOREPLIFETIME`, server/client RPCs,
  `HasAuthority` or `GetNetMode` in any module (0 matches **[v]**). No `PlayerState` / `GameState`. Mover,
  NetworkPrediction and Iris are not enabled in either `.uproject`.
- **Persistence.** No `USaveGame`; nothing writes positions, ship state or inventory. "Saved" UPROPERTYs on
  `ASCVehicle` are asset cooking at prep time, not player persistence. Garage "stored" ships are an in-memory map
  (`SCViewerSubsystem.h:475`).
- **Fixed tick / determinism.** Gameplay runs on variable delta time; the only fixed step is offline render capture
  (`Private/SCRpcRender.cpp:524-598`).

### 2.3 Single-player assumptions that a pivot has to remove

- One loaded ship and one player are held by a game-instance singleton: `USCViewerSubsystem` fields `Vehicle`,
  `Environment`, `FirstPerson`, one load pipeline at a time (`SCViewerSubsystem.h:471-485,532`).
- The first-person character explores exactly one vehicle plus the hangar; interaction loops iterate
  `{Vehicle, GetHangar()}` (`SCViewerSubsystem.cpp:700,1126,1146,2034`). Extra ship instances are probably not
  walkable **[inferred]**.
- The player's identity is the literal name `"you"` (`SCShipLinkSubsystem.h:72` **[v]**).
- 47 call sites in 25 files use "player 0" or the game viewport (`GetFirstPlayerController`, `GetPlayerPawn(…,0)`,
  `GEngine->GameViewport`), for input, audio listener, cargo queries and the look system.
- Static globals: `ASCVehicle::OnDoorMotion` (`SCVehicle.h:611`), a static door-use registry
  (`Private/SCShipLinkDoors.cpp:448`), several global maps in the look, emissive and FX code.
- The packaged game has no archive reader, so every place and ship in a multiplayer build must be a prepared (cooked)
  asset (`AGENTS.md`, layout section).

None of these is hard individually. Together they mean every gameplay system gets touched once to replace "the ship"
and "the player" with entities looked up by a persistent id.

---

## 3. What Orrery has

### 3.1 Architecture in brief

Peers simulate at a fixed 60 Hz and replicate to each other over iroh QUIC with NAT hole punching. Every entity has
exactly one authority at a time, arbitrated by leases that a persistence cluster issues. Players own their characters;
there is no gameplay host. A deterministic "verifiable core" (game rules behind a `Ruleset` trait) lets other peers and
the cluster re-execute signed input logs to detect cheating. Bulk state flows to in-memory cell actors that journal
and checkpoint to FoundationDB; valuable operations are signed, witnessed "intents" committed transactionally. Topology
adapts to population: full mesh up to 8, interest mesh to 32, an infrastructure "field host" above that
(`orrery:docs/00-overview.md:102-138`). One 64-bit `CellId` is the interest group, storage prefix and authority unit;
nested grids (`GridId`) model moving frames such as ships and planets.

### 3.2 Maturity by crate (code-verified)

| Crate | What it is | Size / tests | Engine coupling | Maturity |
|---|---|---|---|---|
| `orrery_protocol` | All wire and data types: `CellId`, `GridId`, leases, intents, gateway messages | 11.4k lines, 186 tests | none | Solid; used by everything |
| `orrery_core` | Ruleset trait, 60 Hz executor, seeded RNG, mm quantization, signed logs, replay | 6.8k, 120 tests | none | Solid. `fixed-point` feature unimplemented (`orrery:crates/orrery_core/Cargo.toml:14-16`); `FrameChange` records "not yet here" (`orrery:crates/orrery_core/src/lib.rs:65-71` **[v]**) |
| `orrery_sim_host` | Fixed-step host seam plus a 15-symbol C ABI (`orrery_host_*`: step, submit, snapshot, restore…) | 3.4k, 59 tests | `bevy_ecs` only | Good. Library is a plain rlib; the only `cdylib` is an example (`orrery:crates/orrery_sim_host/Cargo.toml:18` **[v]**) |
| `orrery_persistd` | Cell actors, journal (wal-db), group commit, iroh gateway, lease registrar, FDB checkpoints, chain replication, Parquet archive | 81k, 901 tests, benches | none | The most mature part; runnable single-node daemon with one async follower. Multi-node placement is design only **[inferred]** |
| `orrery_identity` | Accounts, NodeId binding, session tokens | 9.6k, 92 tests | none | Runnable binaries |
| `orrery_coordinator` | Presence, island form/merge/split, interest grants, witness-seed epochs | 5.3k, 79 tests | none | Self-labelled "P1 stub"; state in memory; `fdb-state` durability not implemented (`orrery:crates/orrery_coordinator/src/lib.rs:1-19` **[v]**) |
| `orrery_witness` | Invariant checks, log re-execution, evidence reports | 3.5k, 62 tests | Bevy optional (default on) | Works in "shadow mode" (default `true`, `orrery:crates/orrery_witness/src/witness.rs:63`); false-positive criterion unmeasured |
| `orrery_conformance`, `orrery_ruleset_digest` | Cross-platform determinism corpus; build-time ruleset identity | 1.3k / 0.8k | none | CI runs the corpus on four OS/arch pairs |
| `orrery_net` | Session lifecycle over `aeronet_iroh`, island membership, coordinator client | 3.4k, 74 tests | **Bevy plugins** | Works in Bevy; real peer dial code exists (`orrery:crates/orrery_net/src/coordinator.rs:708-731`) |
| `orrery_authority` | Client-side optimistic authority and lease state | 5.4k, 63 tests | **Bevy** | Works in Bevy |
| `orrery_spatial` | big_space ↔ `CellId`, 27-cell interest, replicon visibility | 1.2k, 38 tests | **Bevy, big_space, replicon** | Works; **never references `GridId`** (0 uses **[v]**), so nested frames are not implemented here |
| `orrery_predict` | lightyear 0.29 configuration, tick bridge, rollback budget | 3.2k, 57 tests | **Bevy + lightyear** | Not a rollback engine of its own; `avian` feature not wired |
| `orrery_persist_client` | Gateway session, diff uplink, area load, intent queue | 7.4k, 107 tests | **Bevy + aeronet + replicon** | Works in Bevy |
| `orrery_games` | Reference rulesets Skirmish and Regolith (planar combat, kinematic craft) | 12.3k, 135 tests | `bevy_ecs` | Real, but neither is spaceflight |
| `orrery_ipc`, `orrery_ipc_transport`, `orrery_sidecar` | Sidecar process: Bevy app serving frames to an engine over TCP loopback | 0.7k / 2.9k / 1.2k | sidecar is Bevy | Serves a synthetic one-integer ruleset only |
| `clients/regolith` | The one real client: Bevy 0.19, 34k lines, 340 tests | — | Bevy | Speaks iroh directly and does **not** use the `orrery` facade (`orrery:README.md:219-224`) |

Not present at all: `orrery_field_host` (`orrery:README.md:38-40` **[v]**). `orrery:game/` ("Mothership") is design
documents only.

### 3.3 The Unreal crates

All four are spikes; the workspace manifest calls them a research branch that nothing depends on
(`orrery:Cargo.toml:44-77`).

| Crate | What it proved | How it binds |
|---|---|---|
| `orrery_unreal_observer` (588 lines) | A UE process can display 24 entities fed from the sidecar: crossing p50 25.5 µs, p99 56.5 µs (`orrery:docs/spikes/898-unreal-observer/results/paced-n24-2026-09-05.txt`) | Rust `staticlib`, 6 `extern "C"` symbols, TCP loopback to the sidecar |
| `orrery_unreal_host` (672 lines) | `sim_host` plus a headless Bevy `App` inside one staticlib. Its own notes say the rollback driver does not exist and the two handles are not connected | staticlib, 10 symbols |
| `orrery_unreal_direct` (302 lines) | `sim_host` plus Skirmish with **no Bevy App**; a 272-line prediction ring and rollback driver in C | staticlib + rlib, 3 symbols |
| `orrery_unreal_interiors` (1.1k lines) | A throwaway nested-frame ruleset (station, ship, mech, avatar) stepped inside UE; frame changes are hash-exact across rollback | staticlib, 3 symbols |

- **Binding:** hand-written C headers, `#[no_mangle] extern "C"`, static archives linked from a game module's
  `.Build.cs` with Linux system libraries. No `.uplugin`, no cbindgen.
- **Engine version:** UE **5.8** everywhere (`EngineAssociation "5.8"`; game ADR
  `orrery:game/docs/adr/0002-client-engine.md` **[v]**). Nothing names 5.9.
- **Did they run?** Yes, against real UE 5.8.2 processes, headless or off-screen, on the author's Linux box and an M1
  Mac, with committed result files. **Never on Windows, never under MSVC** (the spike says so itself:
  `orrery:docs/spikes/1045-moving-interiors/README.md`, "Could not establish" **[v]**). CI runs no Unreal process.
- **Status of the decision:** ADR D53 (Unreal host scope) is **Proposed**. It lists what the C ABI does not carry:
  connect and session, correction intake and the rollback driver, a spawn/despawn stream, interpolation and interest,
  the hit-claim path, a shippable library, non-Linux proof (`orrery:docs/adr/0053-unreal-client-host-scope.md:277-338`
  **[v]**).

The most useful single result for UnrealCitizen is spike #1045's measurement of `CharacterMovementComponent` in a
moving frame (`orrery:docs/spikes/1045-moving-interiors/README.md:430-500` **[v]**):

- A scene component in the frame's local space, written from canonical state, has **0.000 mm** drift at 500 m/s with
  a 5°/s roll, 400 km from the origin.
- CMC with based movement on double-counts the ship's motion every tick.
- CMC driving itself in a rolling ship **lost the floor at 132° of roll and fell** for the rest of the run.
- Verdict: CMC "cannot be the thing that moves the avatar" in a moving nested frame.

### 3.4 Where Orrery's documents and code disagree

| Document claim | Code / data |
|---|---|
| "20 first-party crates" (`orrery:README.md:306`) | 28 `crates/*` members |
| `orrery_games` has no Bevy dependency (`orrery:README.md:287`) | Declares `bevy_ecs` (`orrery:crates/orrery_games/Cargo.toml:40`) |
| Overview diagram and services doc describe the field host, warm pools and promotion | Crate does not exist; the "4 vCPU per hot cell" figure is an estimate (`orrery:docs/09-services-and-ops.md:168`) |
| Spatial doc §13 specifies nested grids, frame migration and `FrameChange` in normative voice | `orrery_spatial` has no `GridId`; `FrameChange` is deferred; the only nested-frame code is the throwaway spike |
| P1 "32-peer swarm, one hour" | In-process router, no sockets; the hour is simulated in about 2.5 minutes (`orrery:gates/p1-swarm/src/main.rs:32-36` **[v]**, `orrery:docs/11-roadmap.md:74` **[v]**) |
| P0 "8 peers on real NATs, 30 min, zero drops" | I found only a 34-line dashboard fixture committed, not the run data **[doc]** |
| `docs/14-capacity.md` is "a measurement document" | True for records/s on one box, but those runs used the Fjall journal that D19 has since replaced; every player count in it is derived, not measured (`orrery:docs/14-capacity.md:28-31,347-366` **[v]**) |
| Coordinator as a full service with witness seeding and field-host scheduling | Library is "P1 stub"; a binary exists; durable state is not implemented |
| Prediction with rollback (D8) | `orrery_predict` configures lightyear; rollback over canonical state exists only as C code in a spike |
| Witnessing as trust mechanism | Implemented, but shipped in shadow mode with its false-positive criterion unmeasured (`orrery:README.md:30-38`) |

---

## 4. Candidate reuse map

Effort: S ≈ days, M ≈ 1–2 weeks, L ≈ 3–6 weeks, XL ≈ months, at this project's agent-driven pace **[inferred]**.

| Orrery component | Slice need | Decision | Effort | Risk |
|---|---|---|---|---|
| `orrery_protocol` (ids, `CellId`, `GridId`, lease and gateway messages) | Common vocabulary for wire, storage and authority | **Take as-is** | S | Low |
| `orrery_core` (Ruleset trait, 60 Hz executor, quantization, signed input log, replay) | Deterministic flight and location state; the base for later witnessing | **Take as-is**; write a new UnrealCitizen ruleset on it | S to take, L for the ruleset | Medium: `FrameChange` must be added for frame transitions |
| `orrery_sim_host` + C ABI | In-process stepping from Unreal, snapshot / restore | **Take, adapt**: give it a real library target; build under MSVC | M | Medium: Windows unproven |
| Spike #1045's nested-frame ruleset and mirror pattern (`orrery_unreal_interiors`, `InteriorsScenario`) | Avatars in moving ships; EVA / boarding transitions | **Reimplement the idea**; read the code as reference | M | Medium |
| Spike #1052's C rollback driver (`orrery_unreal_direct`) | Rollback when predicting others' entities | **Leave for the slice**; own entities are locally authoritative so the slice needs no rollback. Revisit for collisions and combat | — | — |
| `orrery_persistd` (cell actors, journal, lease registrar, gateway, FDB checkpoints) | Persistence and the arbiter of who owns which entity | **Take as-is**, single node, linked with the new ruleset | M to stand up, ongoing ownership cost | Medium-high: 81k lines; FoundationDB on the ops side |
| `orrery_identity` | Accounts, login, binding a key to a player | **Take as-is** | S–M | Low |
| `orrery_coordinator` | Who is near whom; island membership; NodeId handout | **Take, adapt** (it is a stub with in-memory state) | M | Medium |
| iroh transport choice, channel policy (datagrams for state, streams for control), relay fleet design | P2P connectivity with NAT traversal | **Take the design and the dependency**; self-host `iroh-relay` | S | Medium: iroh on Windows clients at scale is untested here |
| `orrery_net`, `orrery_authority`, `orrery_persist_client` (Bevy plugins) | Client session, lease client, diff uplink, area load | **Reimplement engine-neutrally**, lifting state machines and tests; one new Rust crate over raw iroh, as the Regolith client and the persistd gateway already do | L | Medium |
| `orrery_spatial` (27-cell interest, hysteresis, 24-entity high-rate set) | Interest management | **Reimplement the idea** without big_space / replicon; not needed at ≤ 8 peers, needed at the next step | M (later) | Low |
| `orrery_predict` (lightyear) | Prediction and interpolation | **Leave.** Remote entities need snapshot interpolation only, which is small to write | — | — |
| `orrery_replicon`, vendored `bevy_replicon`, `aeronet_*`, `orrery` facade, `orrery_compose` | Bevy integration | **Leave**: Bevy-specific | — | — |
| `orrery_witness`, `orrery_conformance`, `orrery_ruleset_digest` | Cheat detection; determinism gate | **Leave for the slice, required on the trajectory.** Take the conformance corpus pattern early so the flight ruleset is born deterministic | S now, L later | High later (false positives unmeasured) |
| Intents, ledger, attestation, strikes, enforcement ramp | Economy and anti-dupe | **Leave for the slice** (no economy). Required before trading or cargo value exists | — | — |
| Chain replication, Parquet archive, journal retention ADRs | Durability beyond one disk; history | **Leave for the slice**; turn on at scale | S later | Low |
| `orrery_sidecar`, `orrery_ipc*`, `orrery_unreal_observer` | Out-of-process alternative | **Leave**, keep as fallback if in-process Rust proves unstable inside Unreal | — | — |
| `orrery_unreal_host` (Bevy `App` inside Unreal) | — | **Leave**: 32 MB Bevy archive in the game process, rollback not connected to canonical state | — | — |
| `orrery_games` (Skirmish, Regolith), `clients/regolith`, `orrery_seed`, gates | — | **Leave**, except as reading material and as the model for a headless bot swarm gate | — | — |
| Field host design (`docs/09`), population-adaptive topology (D6), low-population path (D29) | Hubs above 32 players | **Reimplement the idea** later as a relay / witness host; no code to take | L–XL (later) | High |

Deliberately not taken, with the reason in one line each:

- **Unreal's own networking is not combined with any of this.** Running Unreal replication alongside per-entity peer
  authority gives two sources of truth for the same actor.
- **lightyear / replicon / big_space**: three Bevy ecosystems with pinned forks; none can be hosted in Unreal.
- **Witness-attested intents for the slice**: K-of-N signatures need at least five non-party peers nearby; a
  handful-of-players slice cannot satisfy that and has nothing of value to protect yet.

---

## 5. Integration architecture options

### Option A — Unreal replication on dedicated servers, Orrery-derived persistence service

| Topic | How it would work |
|---|---|
| Flight authority | Server simulates ships (Chaos or a custom movement component); clients predict their own ship with Mover / NetworkPrediction (both experimental plugins in the fork: `Engine/Plugins/Experimental/Mover`, `Engine/Plugins/Runtime/NetworkPrediction` **[v]**) |
| Large world | Server holds one world in LWC doubles; a system 40+ million km across sits near the limit of comfortable precision **[inferred]**; origin rebasing is per client |
| FTL | Server moves the ship; relevancy switches by distance |
| Landing | Server Chaos contact against terrain collision |
| Interior / exterior | Characters use CMC with the ship as movement base, the configuration spike #1045 measured as broken for rolling ships |
| Relies on | Iris (beta in the fork **[v]**), dedicated-server target, cooked collision on the server |
| Fights | The project has zero replication code, so every gameplay class is rewritten for it; no seamless multi-server world (`MultiServerReplication` is flagged experimental **[v]**) |
| Orrery reuse | `persistd` and identity only, called from the server |
| Trajectory | **Planned pivot with a large discard.** Breaks at roughly 1,500–3,500 players on the budget (section 5b); all replication code written for it is thrown away |

### Option B — Orrery as the full simulation and network layer, Unreal as renderer (Orrery's own D53 plan)

All canonical state, including avatar locomotion, lives in the Rust ruleset; Unreal mirrors it; CMC and Chaos are
presentation only; the Bevy-based client crates are hosted in-process or in a sidecar.

- Matches Orrery's design intent and its spikes.
- Costs: avatar movement must be re-implemented in the ruleset against cooked collision (the ruleset has no
  static-geometry test today, per D53 item 5), which discards UnrealCitizen's entire working first-person collision
  stack (WP-P3 / P4 / P5 / P6). The Bevy client stack must be made to run inside Unreal on Windows, which is the part
  D53 lists as missing.
- Scaling path, but the slice would be dominated by rebuilding what already works.

### Option B-lite — engine-neutral Orrery core in-process, peer authority, tiered trust (recommended)

The same shape as B, cut along the line of what is durable and valuable.

**Tiering.**

| Tier | State | Simulated by | Checked by |
|---|---|---|---|
| Canonical (verifiable core) | Ship pose and velocity per frame, flight mode, quantum leg, landed / docked state, location frame of every avatar (which ship or station it is in), seat occupancy, door and lift targets | New deterministic Rust ruleset at 60 Hz on the owner's machine | Later: witnesses and the cluster by re-execution |
| Local-authoritative presentation | An avatar's exact walking pose inside its frame | The existing CMC code on the owner's machine, in frame-local coordinates | Invariant checks only (speed cap, stays inside the frame's volume, no teleports) |
| Pure presentation | Animation, door clip playback, VFX, audio | Unreal on every machine, from canonical targets | Nothing |

This keeps the first-person stack and puts only what must survive logoff and resist cheating into the core.

**How each slice element works.**

- **Flight physics authority.** The pilot's machine holds the lease on the ship and steps the flight ruleset; inputs
  go into the signed log. Other peers receive 20 Hz snapshots and interpolate. No client prediction or rollback is
  needed for one's own ship, because there is no remote authority to disagree with. Chaos is not used for ship motion.
- **Large-world coordinates.** Canonical positions are `(GridId, integer mm)` per frame, as Orrery specifies
  (`orrery:crates/orrery_core/src/quantize.rs:14-19`, `orrery:crates/orrery_protocol/src/grid.rs:1-20`). Unreal never
  sees solar-system coordinates. **Proposal [inferred, needs a spike]:** the Unreal world origin is always the local
  player's current frame.
  - On foot inside a ship or station: that ship or station is fixed in the Unreal world; everything else is attached
    under one "universe root" actor that moves. The existing CMC, collision, lift, ladder and seat code runs unchanged
    because, for it, the ship still never moves. This sidesteps the #1045 failure.
  - Seated (CMC already disabled by `SCSeatRuntime.cpp:279-316`): the fixed frame is the nearest large body (planet,
    station) so terrain, Lumen and distance fields are not dragged every frame.
  - Remote avatars are plain components attached to their ship's actor in local space (the 0 mm variant in #1045).
- **FTL.** A quantum leg is an analytic trajectory in the ruleset between two frames' reference points, with spool
  and cooldown from drive data. On the wire it is one record per leg, not a stream of positions. Peers in quantum are
  dropped from high-rate interest.
- **Landing.** The ruleset needs ground contact, so it needs a height query for the body. For the slice: a
  deterministic heightfield per moon served from the same data that renders it, landing gear modelled as support
  points. Unreal collision is used only for the avatar.
- **Station interior / exterior handoff.** A frame change in Orrery's sense: teleport-class when docked or landed
  (relative velocity zero), continuous-class for flying out of a hangar or EVA
  (`orrery:docs/01-spatial-model.md:278-288` **[v]**). On the Unreal side it is a re-parent plus an origin switch.
- **Unreal features.** Relies on: LWC doubles for the universe-root transform, Nanite / Lumen as today, a ThirdParty
  Rust library as today. Does not use: NetDriver, replication, Iris, Mover network prediction, Chaos for ships,
  World Partition for the universe. Unreal runs as a standalone game; remote players are ordinary locally spawned
  actors.

**Rust shape.** One new crate in UnrealCitizen (working name `ucnet`), exposed through a C header like
`scbridge-ffi`: `orrery_sim_host` + the UnrealCitizen ruleset + an engine-neutral session layer on raw iroh and tokio
using `orrery_protocol` messages. Server side: `persistd`, identity and coordinator binaries built with the same
ruleset crate.

**Why this one.** It is the only option where the slice's simulation, wire and storage formats survive to 10k. It
keeps the most existing UnrealCitizen code. It takes the parts of Orrery that are tested and engine-neutral, and
leaves the parts that are Bevy-bound or unproven.

**What it is not.** It is not "apply Orrery and get multiplayer". The client session layer, the flight ruleset, the
frame handling in Unreal and all world content are new.

---

## 5b. Capacity and the road to 10k

### Assumptions

| Parameter | Value | Source |
|---|---|---|
| Concurrent players per shard | 10,000 | Brief |
| Servers | 6 × Core Ultra 7 265 (8 P + 12 E, no SMT), 64 GB, 10 Gbit; 2 with datacenter NVMe | Brief |
| E-core throughput | ≈ 0.55 of a P-core, so one box ≈ 14.6 P-core equivalents; 6 boxes ≈ 88; 4 boxes ≈ 58 | **[inferred]** |
| Simulation tick / network send rate | 60 Hz / 20 Hz | Orrery R10, D16 |
| High-rate interest set | 24 entities; others as 1–4 Hz proxies | `orrery:crates/orrery_spatial/src/config.rs:44-45` |
| Entities per player | 2 authored core (avatar, ship) + 4 hot world entities → 20k core, 40k hot | `orrery:docs/09-services-and-ops.md:317` **[v]** |
| Persistence uplink | 10 diff records/s per player, ≈ 260 B each | same |
| Player distribution (Star Citizen-like) | 35 % in about 12 hubs of ≈ 290; 45 % in groups ≤ 8; 20 % alone | **[inferred]**; Orrery assumes mean island 20, 2 % of islands over 32 |
| NVMe size on the two storage boxes | 2 × 1.92 TB mirrored | **[assumed; not in the brief]** |

### Where a server-authoritative Unreal design breaks

| Resource | Need at 10k | Available | Result |
|---|---|---|---|
| Egress | 10k × ≈ 288 kb/s (12·n kb/s at n = 24) ≈ 2.9 Gbit/s | 10 Gbit per box | **Fits** (about 30 % of one link) |
| Ingress | 10k × ≈ 30 kb/s of input ≈ 0.3 Gbit/s | same | Fits |
| CPU | One Unreal server process is one game thread. At 64–100 players per process at 30 Hz **[inferred, industry practice; not measured here]**: 100–156 processes × ≈ 1.5 cores ≈ 150–235 P-core equivalents | 58 on 4 boxes (2 kept for storage); 88 on all 6 | **Short by 2.6–4.0× (4 boxes) or 1.7–2.7× (6 boxes)**. At 60 Hz: 5–8× |
| P-cores for game threads | 100–156 game threads | 32 (4 boxes) or 48 (6) | Short by 2–5×; a game thread on an E-core runs at roughly half rate |
| Memory | 100–156 processes × 2–4 GB with station and ship collision loaded **[inferred]** ≈ 200–620 GB | 256 GB on 4 boxes | From just fitting to 2.4× short |
| Structure | A 290-player hub in one place | One process handles ≈ 100 | **No scaling change fixes this**: stock Unreal has no seamless hand-off between server processes |

So the practical ceiling is roughly 1,500–3,500 players spread thinly, and no dense hub. Bandwidth is not the
problem; game-thread CPU and the single-world limit are. UnrealCitizen's per-mesh complex collision
(`docs/02-implementation-plan.md`, D7) would push the per-process number down further.

### The same load in a peer-authoritative design

**Bandwidth.**

| Flow | Per player | Total on servers |
|---|---|---|
| Peer ↔ peer state (not through servers) | Down ≈ 288 kb/s **[doc projection]**; up ≤ 1 Mbit/s budget, 719 kb/s worst peak measured in the 32-peer in-process swarm, 973 kb/s with witnessing on (`orrery:docs/11-roadmap.md:74,705`) | 0 for directly connected pairs |
| Relayed pairs (5–10 % cannot hole-punch) | ≈ 1.5 Mbit/s | 0.75–1.5 Gbit/s **[doc]** |
| Persistence uplink | 10 × 260 B = 21 kb/s | 208 Mbit/s (26 MB/s) |
| Hub fan-out hosts | — | 3,500 hub players ÷ 64 × 13 Mbit/s ≈ 0.7 Gbit/s (up to ≈ 1 Gbit/s at 128 per host) **[doc figure, my distribution]** |
| Signed input logs to a server-side verifier (optional, below) | ≈ 14 kb/s | ≈ 140 Mbit/s **[inferred]** |
| **Server total** | | **≈ 2–3 Gbit/s peak, about 5 % of the 60 Gbit aggregate** |

A player needs about 1 Mbit/s upstream. That excludes some connections and is a product decision.

**CPU on the servers.**

| Work | Load | Evidence | Cores |
|---|---|---|---|
| `persistd` bulk path | 100k records/s | No knee below ≈ 143k records/s on one 8-core Ryzen 7 7700, single FDB process, 30 s runs, older journal backend (`orrery:docs/14-capacity.md:19-31` **[v]**) | ≈ 8–12, on the NVMe boxes. Headroom 1.4× on different hardware: must be re-measured |
| Intents (later, with an economy) | 500/s average, 5,000/s peaks | One box binds at ≈ 1,300/s on the FDB client thread (`14-capacity.md:19-26`) | Peaks exceed the measured figure by ≈ 4×: needs several gateway processes |
| Signature checks | ≈ 15k ed25519/s at peak | **[doc]** | ≈ 1 |
| Coordinator, identity | ≈ 1k messages/s; 33 logins/s in a login storm | **[doc]** | < 2 |
| Relays | 0.75–1.5 Gbit/s of forwarding | **[inferred]** | 2–4 |
| Server-side re-execution of the canonical core | 20k core entities at 60 Hz | Measured: 24,000 kinematic entities step in 15.5 ms on one core (`orrery:docs/14-capacity.md:1548-1554` **[v]**) | ≈ 1 at Skirmish cost; 4–5 if a flight ruleset costs 5× **[inferred]** |
| Hub hosts as full 60 Hz simulations | 55 hot cells × 4 vCPU **[doc estimate, component does not exist]** | — | **≈ 220: exceeds the 4 non-storage boxes (80 cores) by 2.75×** |
| Hub hosts as relays + witnesses for low-rate on-foot avatars | 55 cells × ≤ 0.5 core | **Design target, unmeasured** | ≈ 28 |

The binding item is therefore what a hub host does. If a busy station is simulated at 60 Hz by infrastructure, the
budget fails. If players keep authority over their own avatars and ships and the hub host only filters, forwards and
spot-checks, the budget holds. On-foot social areas are low-action, which is what makes that acceptable.

**Memory.** Hot state for 60k entities is about 1 GB including idle neighbourhoods **[doc]**; FoundationDB storage
processes 8–16 GB each **[inferred]**; relay connection state well under 1 GB. No box approaches 64 GB.

**Persistence write rate and storage.**

- Journal ingest at Orrery's sizing: 26 MB/s = 94 GB/hour = **2.25 TB/day**. On an assumed 1.92 TB mirror that is
  under a day of raw retention, and roughly one full drive write per day, which is the usual endurance rating of
  datacenter NVMe **[inferred]**.
- FoundationDB checkpoints: ≈ 2,000 writes/s **[doc]**; database size for a million accounts with ten rows each is on
  the order of 10 GB **[inferred]**. Not a constraint.
- Consequences: Orrery's requirement R7 ("persist everything including event history") cannot be met on two NVMe
  boxes at this rate. Either retention is hours (the journal-retention ADRs D20 / D23 exist for this), or the uplink
  is thinned. UnrealCitizen can thin it: a parked or landed ship emits nothing, a ship in quantum emits one record per
  leg. At 2–3 records/s per player the journal is 0.45–0.7 TB/day **[inferred]**.
- FoundationDB with fault tolerance needs at least three machines, so some FDB processes sit on non-NVMe boxes
  **[inferred]**.

**A possible layout of the six servers [inferred].**

| Box | Role |
|---|---|
| 1 (NVMe) | `persistd` primary, FDB log + storage |
| 2 (NVMe) | `persistd` chain follower, FDB log + storage, archive |
| 3 | Gateways, identity, coordinator (active), FDB coordinator / storage |
| 4 | Relay, coordinator (standby), server-side verifier |
| 5, 6 | Hub hosts, second relay |

There is no spare: losing one box removes either half the hub capacity or the storage redundancy.

### What must run on players' machines, what stays on the servers

| On players' machines | On the six servers |
|---|---|
| Simulation authority for their own avatar, their own ship, and things they touch (lease-held) | Lease registrar: the single arbiter of who holds authority over what |
| Replication fan-out to the peers in their interest set | Durable state: journal, checkpoints, later the ledger |
| Interest management, computed locally from signed grants | Coordinator: presence, island membership, witness-set seeding |
| Witnessing: re-executing a few neighbours' signed input logs (up to 7 links) | Adjudication of disputes by re-execution; strikes and bans |
| Persistence caching: queued uplink and intents when the cluster is unreachable; cached area state | Relays for pairs that cannot connect directly |
| | Hub hosts for cells above ≈ 32 players |
| | Identity, login, matchmaking into a shard |

Not on players' machines: hosting for others. Orrery bans elected player hosts outright
(`orrery:docs/00-overview.md:138` **[v]**) and that ban should be kept.

### Trust and cheating consequences

- **Protected** (once witnessing and intents are on): durable value, i.e. ship ownership, location, cargo, money.
  A peer cannot grant itself items or teleport its ship without the log failing re-execution.
- **Detectable but not preventable:** speed, teleport and flight-envelope cheats, caught after the fact by validators
  and log replay, with a delay and a strike system that has never run outside shadow mode.
- **Not protected, by design:** aim assistance, and seeing everything in one's interest area (wallhacks, radar).
  Orrery states this as an accepted limit (`orrery:docs/00-overview.md:19` **[v]**).
- **Local-authoritative avatar walking** (the B-lite tier) is weaker still: only bounds-checked. Acceptable while
  on-foot play has no combat; it must move into the core before on-foot combat exists.
- **Collusion:** a ship's whole crew can lie together. Witness sets are seeded by the coordinator and exclude parties,
  which helps in populated areas only; empty space falls back to cluster-side spot replay. The measured cost of
  re-execution (one core for 24k entities) suggests the servers could replay *every* core entity, which would remove
  the dependency on honest neighbours for the flight core **[inferred, unmeasured for a flight ruleset]**.
- **Address exposure:** direct P2P reveals players' IP addresses to nearby players. Relaying everyone would cost
  about 10 Gbit/s and is outside the budget.
- **Client integrity:** the client is the authority and holds all assets; assume modified clients exist.

### Orrery re-evaluated against the trajectory

| Piece | How far the evidence goes | Verdict for the trajectory |
|---|---|---|
| iroh transport, hole punching | 8 real-NAT peers for 30 minutes **[doc]**; in-process elsewhere | Necessary. Unproven above 8 real peers |
| Per-entity authority and leases | 8 OS processes, 400 entities, recovery ≈ 9.9 s after kill **[doc]**; registrar well tested in code | Necessary from the first slice, because it is the piece that cannot be retrofitted |
| Spatial cells and interest | 32 in-process peers, simulated hour | Necessary from about 9 players per area. Nested grids must be written |
| Witnessing | Built; shadow mode; false positives unmeasured | Becomes necessary the moment anything has value. The largest unknown in the trust model |
| Persistence cluster | One box, single FDB process, one follower, short runs | Necessary; the best-evidenced piece. Multi-node placement unproven |
| Capacity documents | Records/s measured on one box; every player figure is arithmetic | Useful method and harness; not evidence for 10k |
| Field host | Does not exist | Necessary for hubs; must be designed as a relay / witness, not a simulator, to fit the budget |
| Intents, attestation, ledger | Gate exists (`p5-dupe-gauntlet`); partially built | Necessary before an economy; outside the slice |

Pieces that the slice could skip but the trajectory makes mandatory in the *design* from day one: the signed input
log, integer frame-local coordinates, persistent ids, leases, and a deterministic ruleset. Retrofitting any of them
means rewriting the simulation.

### How Unreal 5.9 fits a mostly peer-authoritative world

- **What replaces the NetDriver:** nothing inside Unreal. The game runs as a standalone world. A game-instance
  subsystem owns the Rust library handle, steps it at a fixed 60 Hz from an accumulator, submits local input, and
  drains spawn / despawn / state for mirroring. Transport threads live inside the Rust library.
- **Remote entities** are ordinary non-replicated actors: `ASCVehicle` for ships, a body actor for avatars,
  positioned from interpolated snapshots in their frame's local space.
- **First-person code:** stays, under the "current frame is the world origin" rule, for the local player only.
  `ASCFirstPersonCharacter` must stop reaching for "the vehicle" and take the frame it is in from canonical state.
- **Seats:** `FSCSeatRuntime` already disables CMC and snaps to the seat. Occupancy becomes a canonical command (a
  strong-ownership claim on the seat); the driver role is what grants the flight lease.
- **Doors and lifts:** today a target tag per rig plus clip playback (`SCVehicle.h:692-696`). The target becomes
  canonical state written by a command; playback stays local presentation. `OrderShipDoor` with its role refusals is
  already the right seam. Door proximity sensors currently run from the local player's tick
  (`SCFirstPersonCharacter.cpp:208`) and must be driven by whichever peer holds the ship.
- **Collision:** the avatar keeps Unreal collision in its own frame. Ship-versus-world contact is the ruleset's job
  (landing gear on terrain; hangar bounds). Ship-versus-ship collision is not solved by either codebase and is out of
  the slice.
- **Cargo boxes and drones** (the only Chaos-simulated bodies, `SCCargoContainer.cpp:96-106`) are non-deterministic
  and stay local or parked until a later phase.
- **Unreal features left unused:** replication, Iris, Mover's network prediction, dedicated-server targets,
  `MultiServerReplication`. This costs nothing today because none is in use.

---

## 6. Persistence design for the slice

**What is saved.**

| Record | Fields |
|---|---|
| Account | Identity key binding, owned ship ids (replaces the config-file `GarageFleet`) |
| Avatar | Persistent id; location frame (`GridId` of a station, ship, or body) and local pose; seat id if seated; loadout reference |
| Ship | Persistent id; entity class (DataCore record) and paint; location frame and pose, or "stored at station X"; velocity if in free flight; flight mode; landed / docked flag; door and lift targets; powered state |
| Frame registry | `GridId` → what it is (station, body, ship) and its parent |

**When.**

- Bulk diffs at 1–4 Hz while something changes, through the gateway to the cell actor, journalled, checkpointed every
  20 s. This is `persistd`'s normal path and needs no new code.
- On clean logoff: a final flush. On crash: the lease expires after 10 s, and the entity is parked with its last
  journalled state (`orrery:crates/orrery_persistd/src/lease.rs:25`).
- A rule the game must supply: what happens to a ship in flight when its pilot disconnects. For the slice: it parks
  where it is and is restored there. This is a design decision for the owner (see section 9).
- On login: identity → coordinator → area load for the avatar's frame; the client re-claims its avatar and ship
  leases and Unreal builds the scene from the restored state.

**Where.** One `persistd` process and one FoundationDB process on a single machine. Chain follower, archive, intents
and witnessing all off.

**Why not something simpler.** For five players, a small service over SQLite would restore positions equally well and
cost a fraction of the effort. The reason to take `persistd` anyway is that in Orrery the lease registrar runs inside
its cell actors: authority arbitration and persistence are one component. Building the slice on a different store
means building a different authority arbiter, and that is exactly the piece the trajectory does not allow to be
replaced later. If the owner wants the fastest possible demo and accepts a rewrite of authority, the simple store is a
legitimate choice, and then the overall recommendation becomes a planned pivot rather than a scaling path.

**Mapping gaps.** `persistd` links the game's ruleset for validation, so the server binaries are built from
UnrealCitizen's ruleset crate. Storage keys already carry the grid id (`orrery:crates/orrery_persistd/src/keyspace.rs:22-37`),
so frame-local storage needs no schema change. The `FrameChange` log record is missing and only matters once
witnessing is on.

---

## 7. Gaps independent of Orrery

| Gap | In either codebase? | Can game data supply it? |
|---|---|---|
| Flight model: space (coupled / decoupled, per-axis thrust, speed limits) and atmosphere (drag, lift, gravity) | No | **Probably** **[inferred]**: DataCore holds per-ship flight-controller and thruster parameters and mass; `sc_datacore_record` reaches any record raw. No typed parser exists; the only related code detects thruster categories (`vendor/StarBreaker/.../decomposed.rs:776-780`) and seat control groups (`pipeline/seat_controls.rs:19,77-125`). Atmosphere properties per body are less certain |
| Quantum travel: drive speed, spool, cooldown, fuel, destinations | No | **Probably** **[inferred]**: `SCItemQuantumDriveParams` appears in a StarBreaker example query (`starbreaker-datacore/examples/query_showcase.rs:114-133`). Destination and star-map records are not parsed anywhere |
| Solar-system layout: body positions, radii, orbits, station positions | No | **Unknown.** Not parsed; needs a research spike into the system object containers and star-map records |
| Planet / moon terrain | No; `PlanetAreaEntity` is skipped | **The largest unknown.** The game's planets are procedural with their own data format and shaders that are not in the archive **[inferred]**. Expect a reconstruction (heightfield from whatever height data is recoverable, own materials), not an import. Under the look decision D15 the project already allows invented lighting; an invented surface would need the same kind of owner decision |
| Atmosphere and sky rendering | No | Parameters possibly from data; rendering is Unreal's sky atmosphere and volumetric clouds, currently unused |
| Station exterior and landing pads | Hangar interiors only; `LandingArea` skipped | **Likely**: stations are object containers, which the exporter already reads; exterior scale, streaming and pad records are new work |
| Hangar-to-space transition | No | Geometry yes; the door / force-field behaviour partly exists (hangar force field in recent commits) |
| Ship spawning at a pad for a given owner | Garage retrieval to a ship bay exists | Yes |
| Pilot controls and flight HUD | Seat role and HUD framework exist; no flight input | Bindings and HUD layouts partly in data; project policy replaces HUDs with own designs |
| Landing gear ground contact in a deterministic form | Visual gear and `RestOnLandingGear` exist | Gear geometry yes |
| Ship-versus-ship and ship-versus-station collision in the core | No | Collision proxies exist for avatars; a deterministic integer test is a research item (Orrery spike #1044 looked at this for one body) |
| Cooked universe for a packaged game | Two ships, two hangars cooked | Process exists (prep step); breadth is content work, and cooking happens only on the owner's request |
| Accounts, login UI, shard selection | No | Not a data question |

The project rule holds throughout: flight, drive and body values come from DataCore / P4k through new typed exports
in a StarBreaker branch, never as constants.

---

## 8. Phased plan

### First slice

| # | Work package | Goal | Size | Verification |
|---|---|---|---|---|
| N0 | Windows / 5.9 host spike | Link `orrery_sim_host` with a toy ruleset into the UE 5.9 fork on Win64 through a ThirdParty module | S–M | Orrery's C-consumer tests pass under MSVC; state-hash chain equals the Linux chain from spike #1045 |
| N1 | Game data research | Find and dump flight, thruster, quantum-drive, star-map and body records; decide what terrain data is recoverable | M | A written inventory with record paths for three ships and one moon; no code |
| N2 | Entities by persistent id | Replace "the vehicle" / "you" with a registry keyed by persistent id; walk any spawned ship | M–L | Existing automation tests green; two ships both explorable on foot |
| N3 | Frames in Unreal | Universe root, origin-is-current-frame rule, ships that move kinematically with a player walking inside | L | Walk a corridor loop while the ship does 500 m/s with roll: 0 mm frame drift, doors / lifts / seats / ladders tests green; Lumen stable in the captured frames |
| N4 | Flight parameter export | Typed flight and drive data in the ship manifest (StarBreaker branch) | M | Values equal raw DataCore dumps for three ships; grep shows no constants |
| N5 | Flight ruleset | Deterministic 60 Hz space and atmospheric flight in Rust, pilot seat input, minimal flight HUD | L | Conformance corpus hash-identical on Windows and Linux; acceleration and top speed match data-derived expectations |
| N6 | System layout and quantum travel | Body and station frames from data; quantum leg as an analytic trajectory; spool / cooldown | M–L | Station → moon leg arrives within a stated tolerance; replay of the input log reproduces it |
| N7 | Moon surface and atmosphere | One body: terrain, deterministic height query, sky, landing with gear contact | L–XL | Land, walk out, take off; the ruleset's height equals the rendered surface within tolerance at 100 sample points |
| N8 | Station exterior and departure | One station exterior, hangar spawn from the Garage, fly out through the hangar door | L | Scripted run: spawn, board, depart, without loading screen |
| N9 | Session layer | `ucnet`: iroh endpoints, coordinator presence, full mesh ≤ 8, snapshot interpolation, remote avatars, doors, seats | L | Four machines on different networks see each other fly and walk; upload per peer recorded |
| N10 | Persistence and identity | `persistd` + FDB single node, leases, logoff / login restore of avatar and ship in all three frame kinds | L | Kill -9 a client in a station, in space and on the surface; log back in; state within the journal window |
| N11 | Slice acceptance | 4–8 players, real NATs, the whole loop | M | A recorded session plus the measurements below as the baseline |

N1, N2, N3 and N0 can run in parallel. N7 carries the most schedule risk and should start as soon as N1 reports.

### Road to 10k, each step gated by a measurement

| Step | Change | Gate |
|---|---|---|
| S1: 32 per area | Interest mesh: 27-cell interest, 24-entity high-rate set, proxies | Real sockets, 32 peers, one real hour: p99 upload ≤ 1 Mbit/s, no proxy pops (Orrery only has this in-process) |
| S2: witnessing in shadow | Signed logs streamed to witness sets; `FrameChange` records; cluster adjudication | False-positive rate against honest players on bad links, measured over ≥ 100 player-hours (Orrery's own unmet P4 criterion) |
| S3: hub host | Relay / witness host for cells above 32 | 128 then 300 players in one hub: ≤ 0.5 core and ≤ 35 Mbit/s per 64 players; clients hold frame rate |
| S4: persistence on target hardware | `persistd` + follower on the two NVMe boxes; retention policy | Knee ≥ 150k records/s sustained for hours, not 30 s; journal growth per day within the retention plan; follower recovery point measured |
| S5: 1,000 synthetic players | Headless bot swarm (ruleset + session layer, no Unreal) on two servers; durable coordinator; several gateways | All of: shed ≤ 1 %, lease recovery ≤ 12 s, relay share and bandwidth as predicted |
| S6: 10,000 synthetic players | Six-server layout, realistic distribution including hubs | Server CPU ≤ 60 %, egress ≤ 3 Gbit/s, one box killed without data loss |
| S7: enforcement and economy | Witnessing out of shadow mode; intents and ledger | Dupe gauntlet green; intent peaks of 5,000/s served |

What is thrown away along the path: nothing structural. What is added: interest management, witness streaming, the
hub host, multi-process server deployment. What the slice must not foreclose:

1. No Unreal world coordinates in any saved or transmitted state; only frame id plus integer local position.
2. No gameplay mutation outside a command that passes through the Rust core.
3. No ship motion from Chaos or variable-delta code.
4. No use of Unreal replication, even "temporarily".
5. Every entity addressed by persistent id; every authority change through a lease.

---

## 9. Risks and open questions for the owner

Ranked by how much each can change the plan.

1. **Planet surface from game data may not be achievable as an import.** If N1 finds no usable height data, the slice
   needs an invented moon. Is a reconstructed or invented surface acceptable, in the way D15 accepted an invented
   look?
2. **Orrery's Unreal host is spike-grade and Windows-unproven**, and its client networking must be rewritten without
   Bevy. This is the largest pure engineering item (N0, N9) and the place where "apply Orrery" turns into "write new
   code using Orrery's types".
3. **The 10k number is not evidenced by anything.** Largest real results: 32 in-process peers, 8 real-NAT peers, one
   persistence box. The hub host does not exist, and with full simulation it would exceed the budget by about 2.75×.
   Is "10k per shard including 300-player hubs" the requirement, or would caps per hub be acceptable?
4. **Trust model.** Peer authority means cheats are detected late, not prevented, and some classes are not addressed
   at all. Witnessing has never left shadow mode. Is that acceptable for the intended audience, and is on-foot combat
   on the roadmap (it forces avatar movement into the deterministic core)?
5. **Determinism is a permanent tax.** Flight, landing and later collisions must be written as deterministic Rust,
   not with Chaos. Ship-versus-ship collision has no design in either codebase.
6. **The frame-as-origin proposal is unproven** (rendering stability with Lumen when the exterior world moves around a
   walked ship). N3 decides it; the fallback is #1045's finding: abandon CMC for avatars in moving ships.
7. **Operating burden.** `persistd` is 81k lines plus FoundationDB, relays, identity and a coordinator, for one owner
   with agents. Orrery has had no commit since 2026-09-07 in this clone; is it to be maintained as a dependency, or
   are the taken crates forked into UnrealCitizen?
8. **Assets and distribution.** A packaged multiplayer game ships prepared assets derived from another company's game
   to every player. That is a different exposure from a local viewer pointed at the user's own install. I am not in a
   position to assess it; it should be decided before any public test.
9. **Disconnect rule for ships in flight** (park in place, despawn to the station, or keep simulating server-side):
   a gameplay decision that shapes the persistence rules.
10. **Traffic cost and address exposure.** Roughly 2 Gbit/s sustained is on the order of 650 TB a month; the hosting
    terms for that were not checked. Direct P2P exposes players' IP addresses to each other.
11. **Player upstream requirement** of about 1 Mbit/s sustained excludes some players.
12. **Uncertain inputs in this report:** E-core performance ratio, players per Unreal server process, NVMe sizes,
    per-process memory, and all DataCore availability statements in section 7 are inferred, not measured or read.
