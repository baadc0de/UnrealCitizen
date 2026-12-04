# WP-F3 verification — the world pack (PR 1: the world section; PR 2: terrain)

Brief: `docs/work-packages/WP-F3-world-pack.md`. Contract: `docs/pu/simulation-pack.md` (the `world` kind),
`docs/04-persistent-universe.md` §3 (registry encoding v3, checkpoint v5, content-frame orientation) and §4 (register
rows). Archive facts: `out/f3/investigation.md` and `out/f3/evidence/` (gitignored, LIVE `4.10.201.48085`).

## Design review (before implementation)

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f3-brief-terra.md`) | 12 | One basis with witnesses; F4's quantised link algebra with bounds; the M5 gate at the pack's precision; route file; interpreted values with provenance; grid fields; the interior chain; canonical v3 rows; N7's sampling declared; cross-target extraction |
| 2 | Terra (`-terra2.md`) | 9 | Canonical words never normalised; oracles on the quantised and the exact rotation; the error recurrence corrected; link provenance in the pack; landing areas bound to their frame; per-field interpretation; structured paths; the gravity walk by frame |
| 3 | Astra (`-astra3.md`) | 12 | DataCore floats as bits with one exact rounding; per-field model table; pinned mount and gateway; `WholeFrame` for vis-areas; one ordered gravity table; the wide down path; drift; terrain id; kinds from the map type |
| 4 | Astra (`-astra4.md`) | 11 | L1's 41,000 km sphere; L1's `Asteroid` type; the star kept; terminated terrain id; exponent-aware floats; declared interpretations of sourced raws; stored mount; closed-form drift; per-link admission |
| 5 | Astra (`-astra5.md`) | 6 | Kinds keyed by type GUID; `OutOfRange`; `E₂₀₀`; the inclusive velocity bound; the magnitude check before a float shift |
| 6 | Astra (`-astra6.md`) | 2 (P3) | Sign-dependent `i64` limit; type records described as they are. **Implement** |

The archive investigation then amended the design (the brief's "Amendments from the investigation"):
- path segments use `@entityName`, and entity segments use the GUID;
- float text with exponents is parsed exactly;
- an interior's link composes through its gateway, with the join declared;
- the §5 items are settled.

## PR 1: the world section

| Check | Result |
|---|---|
| `uc-pack` (`tests/world.rs`, 8 tests) | **Pass.** Round trip, every structural refusal, injective path ids (the formerly colliding pair, container against entity), exact decimals including exponents and 20-digit fractions, one final rounding (2.48000002 h → 8,928,000 ms, 5.51000023 h → 19,836,001 ms, the 0.9 float → 91,192 Pa, subnormal → 0, 2¹²² refused, −2⁶³ fits), per-field models, decode recomputation. |
| `uc-rules` (`world_frames_tests.rs`, 8 tests) | **Pass.** Frames from the world section, with exact translations beyond ±2,147 km. Every cross-section refusal, including the pad of another mount. Non-canonical orientations refused, never normalised. The rotated link, over 1,002 positions (2²⁰ to 2⁸⁵, and the route's offsets) with Green Glade's real rotation: **exactly** the quantised-matrix oracle and within ε(c) of the exact rotation (256-bit limb oracle). Round trips within the bound. **100 round trips at 10 km drift 1.316 mm against the closed-form bound of 2.794 mm.** A wide down path rotates into range; per-link admission refuses at the parent; the inclusive 2⁶⁶ velocity bound. Encoding v3 round-trips and refuses other words; a checkpoint is refused under one quantum of rotation. `gravity_source` covers every row of the §5.3 table. |
| Rust suite | **Pass** (`cargo test --workspace --no-fail-fast`, after review r3: 333 passed; the one failure is `scbridge-ffi`'s shell test, which runs `python3`, the Microsoft Store stub on this machine; the crate is untouched). The golden encoding is re-specified for v3 (hash `e7870e91…`). The corpus is re-baselined: only hash fields changed; positions, velocities, events and receipts are byte-identical to F4's. |
| Archive gate (`scviewer-core/tests/world_pack.rs`, ignored, at prep) | **Pass**, see the next section. |
| Determinism | **Pass**, after review r4 (`out/f3/xt/determinism-5.txt`; earlier rounds: `determinism-2.txt` to `-4.txt`): `scripts/check_determinism.ps1` gives Windows equal to Arch on every line, `PASS 20 cases 467 ticks`. The `world` witness line is equal (`4c5d5e9b…`, `frames=6`). It runs the extractor's own archive-independent code, the traversal (`uc-world-walk`) and the seam (`uc_rules::placement`), over a synthetic container tree written as archive XML: exact decimals, the basis change, F4's quaternion rounding, segment matching over inline and manifest children, the traversal order with a container and an entity at one index, nearest kept ancestors, and integer composition through a rotated unkept container. |
| Cross-target pack | **Pass.** `uc-bot --pack out/f3/phase1-world.pack` on Windows and in Arch (`out/f3/xt/`): bundle `58c14109…`, world section `d1dc05aa…`, identical lines (`world-*-4.txt`, after review r3; review r2 moved the digests with the notes' text, r3 left them). Arch decodes the Windows-written pack and re-encodes it to the same digests. Extraction reads the archive and runs at prep on Windows; it is not run on Linux, and nothing claims it is (as in F2). The float-dependent steps it uses are the witness line above. |
| Game | **Pass** (source `a967025`, before reviews r1 and r2; their changes leave the toy content's frames and the corpus unchanged, as the determinism runs show). `game/scripts/build_ucsim.ps1` and `UnrealCitizenEditor Win64 Development` (only the pre-existing `UCGrantSubsystem.cpp:421` C4701). `sim-tests.ps1 -Runs 2` (`out/f3/game/tests`): 42 tests per run, both green, 39 sessions opened and closed; the checkpoint tests run on the v5 format and the larger ceiling. `sim-corpus.ps1` (`out/f3/game/corpus`): the corpus through `ucsim.dll` in the running game equals `uc-bot` on all 469 lines, zero differences. The toy content has no world section, so the game's frame and corpus counts are unchanged. |

### The archive gate (LIVE 4.10.2)

`scviewer world-pack --route game/Config/World/phase1-route.json` writes `frames=8 collapsed=0 bodies=1
landing_areas=3 destinations=3 declared=8` in about 1.2 s. The test converts N3's decimals independently:
- **Placements.**
  - Every frame equals M1–M3 to the micrometre and the quaternion quantum.
  - Green Glade is at (−262,923,203,070, −3,998,772,246,343, −484,614,272,233) µm in L1, in the pack basis.
- **Kinds.** The star, Hurston and the city are Sourced (their `StarMapObjectType` GUIDs). L1 and the station are
  Declared.
- **Interiors.** The Lorville XL interior's link is [Sourced, Sourced, Declared], through `lorville_sp_ext` and gateway
  `4b02b14a…`. Green Glade's large hangar is [Sourced, Declared], through gateway `44f4f4af…`. Both gateways are
  pinned pending the owner's choice.
- **Hurston.**
  - Rotation 8,928,000 ms, Sourced (`StarCitizen.exe 4.10.201.48085 sub_1406878d0`).
  - Phase 0, Declared.
  - Pressure 91,192 Pa, gravity −9,810,000 µm/s² and decay altitude 10,000 m, all Declared.
  - Body grid 2,000 km, a Declared sphere. Spin axis (0, 0, 10⁶) ppm.
- **Destinations.** The extractor decides provenance; the route only selects. Hurston and Green Glade are Sourced:
  the record is the frame's own placement, nothing below it references it, and its type is not on a parent's
  surface. Lorville's marker is the city pivot, Declared: its LandingZone type is on its parent's surface, and the
  data has no marker. Lorville's radii are 0 / 20 km / 0 / 10 km (M4).
- **Landing areas.** All three resolve, through the environment writer's hierarchy, to exactly one Pad pose each:
  - Green Glade's gate pad: `interior/0:rs_ext_hur-l1`, docking class 4;
  - the Lorville XL hangar's: `interior/1:hangar_xltop_001`, class 6;
  - Green Glade's large hangar's: `interior/3:hangar_lrgfrnt_001`, class 5.
- **M5.**
  - Green Glade's gate pad (`46d590e9…`, mount `interior/0:rs_ext_hur-l1`), resolved through the world frame and the
    station's environment section, equals M5's `Pos`/`Rotate` exactly under the environment writer's quantisation:
    (20,444, 1,106,442, −36,000) mm, with axes (−984,807, 173,650, 0), (−173,650, −984,807, 0), (0, 0, 10⁶) ppm.
  - Pad kind, dimensions and docking class 4 match.
  - Placed in L1 through the world frame, it agrees with the f64 composition within 134 µm, because the pose is
    stored to the millimetre.
- **The session bundle.** The world, the station and both hangars pass `Content::new`, which derives the 8 frames
  itself. Content digest `6011736e…` (after reviews r2 to r4, `out/f3/gate-r4.txt`).
- **Markers.** No destination container's SOCs hold a `QuantumTravelMarker` or an entity referencing its record;
  each note says so.

## Code review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f3-pr1-terra.md`) | 11 | Fixed (`ffb579b`, `83cb44f`): `Content::new` derives its frames (caller frames only for tests); a position-only gravity walk; container and entity ordering keys and structured ancestry; unkept containers with semantics refused; all three landing areas resolved through the writer's hierarchy; body frames need their record and grid; marker provenance decided by the extractor; bounded exponents; the shared placement seam in the cross-target witness; an independent matrix oracle; recorded raw evidence checked |
| 2 | Astra (`out/review/f3-pr1-astra2.md`) | 10 | Fixed (`ee2413e`): caller-given frames only behind uc-rules' `test-frames` feature; the world section validated before frames are derived; one placement listed twice refused by its resolved steps, and entity segments spelled as the archive spells the GUID; body evidence (an ALE) keeps a container; environment bindings belong to their kept frame; pad ids from the writer's mount and the authored GUID; marker entities searched in the destination's SOCs; the production walker run over the witness's tree on Windows; a zero's written scale kept and bounded; decoder refusals tested through resealed payloads |
| 3 | Astra (`out/review/f3-pr1-astra3.md`) | 4 | Fixed (`f93a52a`): caller-given frames only under `cfg(test)`, and integration tests give theirs as a world section; marker evidence matched over every `Entity`, with or without an identity; the traversal moved to the archive-independent crate `uc-world-walk`, which the witness runs on both targets; docking evidence paths spelled as the archive spells the GUID |
| 4 | Astra (`out/review/f3-pr1-astra4.md`) | 2 | Fixed (`a2a51a7`): a marker's record reference is scanned in the entity's own elements, so a nested Entity counts once; the test-only import gated |
| 5 | Astra (`out/review/f3-pr1-astra5.md`) | 0 | **Merge** |

## Owner questions

- **Which gateway each hangar uses.** F7 needs this; F3's gates do not. Lorville has three equivalent XL top
  gateways (`-000`, `-001`, `-003`); Green Glade has six size-5 large-hangar gateways. The route pins Lorville
  `-000` and Green Glade `_005`, which shares its pose with `HangarDoor_LargeFront-005`.
- **The declared identity join** (each interior's origin at its gateway). No transform exists in the data.

## PR 2: the terrain section

| Check | Result |
|---|---|
| `uc-pack` (`tests/terrain.rs`, 3 tests) | **Pass.** Round trip with its kind (code 5) and summary; the id is the body path's canonical form (a name holding `/`, `:`, `@`, `;` at occurrence 2 round-trips; the formerly colliding pair encode distinctly; a non-canonical id and two terrains for one body refused); dimensions that disagree with the samples, a zero or oversized side, an empty path, a sourced projection, a note out of range, a wrong model, a mismatched or negative `si` refused. |
| `uc-rules` | **Pass.** `terrain.rs`: the height formula at samples 0, 16,384 and 65,535 and its rounding both ways; the seam from both sides, Cry +Y, both poles (the south-pole clamp), a zero and a NaN direction refused. `world_frames_tests.rs`: a terrain on the body frame is found by its content frame and sampled; on a lagrange point, on an unknown path, or without a world section, refused. |
| `scviewer-core` | **Pass.** `the_elevation_map_follows_the_material_slot`: the `TexSlot8` source's stem as `.dds`, one 16-bit plane row-major; a short payload, two slots or none refused. |
| Rust suite | **Pass** (`cargo test --workspace --no-fail-fast`: 341 passed; the one failure is the environmental `scbridge-ffi` shell test, `python3` being the Microsoft Store stub). No warnings (`cargo check --workspace --tests`). |
| Archive test (`live_hurston_terrain_reproduces_n7`, ignored, at prep; `out/f3/gate-pr2.txt`) | **Pass.** Hurston's map 1024 × 1024 (samples 141 to 65,535), offset 250,000 ppm and scale 4,096 m, all Declared. N7's control sets, rebuilt from the body's own ALE JSON and manifest and sampled through the section alone: **19 springs, r 0.9631, RMS 219.09 m; 173 `RastarLocationEntity` placements, r 0.9793, RMS 145.91 m** (0.963112 / 219.0893 m and 0.979286 / 145.9102 m). Lorville's pivot selects texel (700, 313), sample 30,245, 866,341,344 µm. The PR 1 gate passes with the terrain in the bundle: `Content::terrain` finds Hurston's by its content frame; content digest `4f3e14ef…`. |
| Determinism (`out/f3/pr2/determinism.txt`) | **Pass.** Windows equals Arch on every line, `PASS 20 cases 467 ticks`; the new `terrain` line `edabeadd…` (`directions=51 heights=32`) and the `world` line `4c5d5e9b…` equal. |
| Cross-target pack (`out/f3/pr2/`) | **Pass.** `world-pack --terrain` writes bundle `1687a998…` (world `d1dc05aa…`, terrain `c8083d58…`); Arch decodes and re-encodes it to the same digests. |
| Game | **Pass**, on PR 2's source (which includes all of PR 1's review fixes; `out/f3/pr2/game`): `game/scripts/build_ucsim.ps1` and `UnrealCitizenEditor Win64 Development` (only the pre-existing `UCGrantSubsystem.cpp:421` C4701); `sim-tests.ps1 -Runs 2`, 42 tests per run, both green, 39 sessions opened and closed; `sim-corpus.ps1`, the corpus through `ucsim.dll` in the running game equals `uc-bot` on all 469 lines. The toy content has no world or terrain section. |

### Code review (PR 2)

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f3-pr2-terra.md`) | 4 | Fixed (`c4e548f`): each terrain section validated with its id when content is built (a bundle need not be decoded); the terrain-only ALE fields optional for a world export and required for a terrain; every elevation-slot texture counted before its file is read; real rounding ties tested both ways. After the fixes: 342 tests, the archive tests unchanged (`out/f3/gate-pr2-r1.txt`), the pack digest unchanged |
| 2 | Terra (`out/review/f3-pr2-terra2.md`) | 0 | **Merge** |
