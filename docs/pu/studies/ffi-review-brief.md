# Review: the Rust ↔ Unreal boundary for the UnrealCitizen persistent universe

You are Astra, reviewing a design you did not write. Context: you co-authored `out/pu-study/astra-v2.md` and
`out/pu-study/astra-cross.md`; the other analyst wrote `fable-v2.md` and `fable-cross.md`. Both converged on a
deterministic Rust core (from Orrery, copied into `crates/`), peer authority, Unreal as client. The owner then decided
(2026-11-29): **Windows clients only, Linux game servers**; Orrery code is **copied as directories, only when needed,
after a relevance check**; **no Orrery limit or assumption is carried over without review** against UnrealCitizen assets,
Star Citizen data or the owner; **three** of the six servers get datacenter NVMe (FDB triple redundancy).

The owner asked: *"Does Orrery need to be or benefit from being in Rust, and if so, what is the most ergonomic way to
express game code — Rust or C++ — and where is the FFI boundary? Commands/events in queues/channels, or inline
calls?"* The coordinating session answered with the design below. Review it.

## Review rules

- Agreement is not required; proof is. Cite `path:line` you opened in UnrealCitizen (root
  `C:\Users\bojan\Development\SC_UE_ModelViewer`), Orrery (`out/orrery`) or the UE 5.9 fork
  (`C:\Users\bojan\UnrealEngine-5.9-src`); committed measurements; or arithmetic with stated assumptions. Mark each
  claim **[verified]**, **[measured]** or **[inferred]**.
- Check the four facts the design rests on (section "Facts") and every other citation in it.
- For each design element: **accept**, **amend** (say exactly how) or **reject** (say what replaces it), with proof.
- Find what the design misses. Candidates to examine (not exhaustive): Unreal tick groups and where the snapshot is
  consumed relative to physics and camera; render-time interpolation vs the camera and first-person view; how CMC
  walking (local-authoritative in the slice) reports pose and how frame changes interleave with it; DLL loading in a
  packaged UE 5.9 Win64 game and in the editor (hot reload, PIE with several clients, the existing `scbridge.dll`
  pattern in `plugins/SCBridgeImport/Source/ThirdParty/SCBridgeLib` and `scripts/build_ffi.ps1`); panic and abort
  policy across the boundary; MSVC vs Linux determinism of the actual Rust code (float, `libm`, target features,
  `-C target-cpu`); threading (tokio, iroh) inside the UE process; memory ownership of snapshot buffers; ABI
  versioning between client builds and Linux servers; codegen choice (cbindgen vs custom vs `cxx` vs flatbuffers);
  how Blueprint/UMG (mobiGlas, HUD) read canonical state; how editor tooling and the RPC harness
  (`plugins/SCBridge/.../SCRpcSubsystem*`) drive the sim for tests; how headless bots and Linux servers reuse the
  same crates.
- Read-only: change no file, build nothing. Do not read `comparison*.md` or `pu-plan.html`.

Output Markdown: (1) verdict in a few sentences, (2) the four facts checked, (3) element-by-element table
accept/amend/reject with proof, (4) what the design misses, ranked, (5) a revised boundary spec if you would change it
(the ABI surface as a short list of functions and record types), (6) the measurements that should gate it in Phase 0.

---

## The design under review

### Facts it rests on
1. `persistd` links the game's ruleset through a composition seam: "Production games link their own Ruleset through
   the same seam" (`out/orrery/crates/orrery_persistd/Cargo.toml:41-42`). A C++ core would need an FFI from Rust's
   server side anyway.
2. Orrery's determinism discipline is Rust: transcendental maths via the pure-Rust `libm` crate so "three OSes and two
   architectures agree" (`out/orrery/crates/orrery_core/Cargo.toml:25-27`), ChaCha8 RNG per entity and tick, blake3
   hashing, canonical postcard encoding.
3. The Linux servers have no Unreal, so canonical rules cannot depend on Chaos, CMC or UObjects.
4. Orrery's host ABI is already coarse and batch-shaped: submit command, step, drain events, collect states,
   snapshot, restore (`out/orrery/crates/orrery_sim_host/include/orrery_sim_host.h:79-182`).

### Does the core need to be Rust?
Yes for the canonical core; nothing else does.

### Dividing rule
- **Rust, canonical (crate `uc-rules`):** anything that must survive logoff, look the same to every player, or be
  checked for cheating. Flight in space and atmosphere, gravity fields, quantum legs, landing contact against the
  world pack's collision. Frames and frame changes; ship, avatar and seat membership. Claims and grants: seats, doors
  and lift targets, pads, flight lease. Networking, leases, persistence uplink, witness logs, all on Rust threads.
- **C++ / Unreal, presentation and local feel:** rendering, animation, door and ramp clip playback from canonical
  targets, VFX, audio, mobiGlas and HUD. Input mapping and camera. CMC walking in the slice (local-authoritative
  tier), reported to Rust as a pose each frame. Asset streaming and the prep step that writes the world pack. Remote
  ships and avatars as plain local actors placed from snapshots.

### Queues, not inline calls
| Direction | Mechanism | Carries |
|---|---|---|
| UE → Rust | Lock-free command queue written on the game thread, drained by the sim at each tick | Input state (latest value per tick plus edge events), interaction requests (claim seat, order door, request pad, request quantum), local avatar pose, log-in/log-out |
| Rust → UE, state | Triple-buffered snapshot: last two published ticks with timestamps, read lock-free on the game thread | Poses and velocities of relevant entities in frame-local units, frame tree, flight values for HUD. UE interpolates; it extrapolates the local ship to render time |
| Rust → UE, events | Event queue drained once per frame; stable ID `(entity, tick, seq)` per event | Spawn/despawn, claim granted/denied, door target changed, frame changed, quantum phase, landed, errors |
| Inline calls | Lifecycle and read-only lookups against the published snapshot only | Create/destroy, connect, version and digest, diagnostics |
| Never | — | Rust calling back into Unreal; Unreal mutating sim state directly; Chaos answering a canonical collision query; Unreal types or world coordinates in the ABI |

### Clock and threads
- The Rust library owns the 60 Hz sim thread and network threads. On a peer-authoritative design the player's machine
  is the authority others see, so a render hitch must not stop its ticks or its 20 Hz sends.
- Orrery's spikes stepped the sim from the Unreal game thread; fine for single-process tests, not for an authority.
- Latency: input waits at most one tick (16.7 ms) plus a frame; the local ship is extrapolated to render time.

### Ergonomics and build
- Game rules are plain Rust over integer state, tested by `cargo test`, the conformance corpus and headless bots
  without Unreal.
- Command, event and snapshot types defined once in Rust; a build step generates the C header and thin C++ wrappers
  (`USTRUCT`s and an event visitor). No hand-kept header (today's `crates/scbridge-ffi/include/scbridge.h` is hand-kept).
- A `cdylib` (working name `ucsim.dll`) in the runtime plugin, shipped with the packaged game, separate from the
  editor-only `scbridge.dll`. The same crates build the Linux server binaries and the bot.
- `cxx` not needed: a coarse queue boundary of plain records is simpler and keeps the ABI versionable.

### First copies under the vendoring rule
`orrery_protocol` IDs and grid types, then `orrery_core`'s executor, quantisation, RNG, signed log and replay (Phase
0–1); the sim host's ABI shape but probably not its `bevy_ecs` backend (Orrery measured it as an alternative to the
executor, `out/orrery/docs/14-capacity.md:1540-1554`); `persistd` (~81k lines) only in Phase 2, trimmed.
