# StarBreaker analysis (as of upstream `7d3f01e`, 2026-10-15)

Analysis written 2026-11-09 against the local install
`~/Games/star-citizen/drive_c/Program Files/Roberts Space Industries/StarCitizen/LIVE`
(build `sc-alpha-4.10.2`, version `4.10.197.2878`, `Data.p4k` = 156 GB).

## What StarBreaker is today

StarBreaker (MIT, github.com/diogotr7/StarBreaker) was rewritten from C# into a
**Rust workspace** (edition 2024). The legacy C# lives on the `master` branch and
is irrelevant for us. The Rust tree is vendored at `vendor/StarBreaker`.

| Layer | Crate / dir | What we get |
| --- | --- | --- |
| Archive | `starbreaker-p4k` | mmap'd `Data.p4k` reader, AES/zstd, case-insensitive lookup, dir listing, search. Install auto-discovery for the Linux Wine path we use. |
| Database | `starbreaker-datacore` | `.dcb` parser, record query by dotted property path, loadout resolution. |
| XML | `starbreaker-cryxml` | CryXmlB → XML (`.mtl`, `.cdf`, `.chrparams`, `.xml`). |
| Geometry | `starbreaker-chunks`, `starbreaker-3d::{ivo,nmc,skeleton,types,dequant}` | IVO/CrCh chunk files: `.cga/.cgam`, `.cgf/.cgfm`, `.skin/.skinm`, `.chr`. Positions, UVs, normals, tangents, colours, BoneMap12 weights, NMC node table, rigid‑vs‑soft submesh split. |
| Materials | `starbreaker-3d::mtl`, `material_slots`, `pipeline/textures`, `starbreaker-dds` | `.mtl` parsing incl. shader family classification (Illum, HardSurface, Glass, Layer, MeshDecal/POM, …), `StringGenMask` decode, tint palettes / paints, DDS (BC1‑7, split mips) → PNG, DDNA normal+smoothness → roughness derivation. |
| Assembly | `starbreaker-3d::pipeline` | `assemble_glb_with_loadout(...)`: entity → full loadout tree (hardpoints, thrusters, seats, weapons), interiors from `.socpak`, lights, helpers; `skin_to_glb` for single files. |
| Animation | `starbreaker-3d::animation`, `chrparams`, `clip` | `.dba`/`.caf` decode (SmallTree48 quats, SNORM positions, keyframe bitmaps), `.chrparams` clip catalogue, Mannequin ADB fragments/tags, `Clip` type, glTF animation emitter (`gltf/animation.rs`). |
| Characters | `starbreaker-3d::character`, `-chf`, `-dna` | `.chf` heads, DNA morphs, armour loadouts, face/body clips. |
| Export | `starbreaker-3d::gltf`, `decomposed.rs`, `starbreaker-blend` | Bundled GLB (textures embedded as PNG) **or** decomposed package: `Packages/<name>/scene.json` + `animations/*.json` + shared `Data/**/*.glb|.blend`, `*.materials.json`, `*.png`. Contract: `vendor/StarBreaker/docs/decomposed-export-contract.md`. |
| Apps | `cli/` (`starbreaker`), `app/` (Tauri 2 + React 19 + three.js 0.186), `mcp/` (MCP server), `blender_addon/` | The Tauri app already has a P4k browser, DataCore browser, a three.js `GeometryPreview` (GLB via `skin_to_glb`), export dialogs, and a character builder. |

`starbreaker-ui` is relevant since WP-I1: the exporter draws the screens of door, lift and light panels with it.

Audio (`-wwise`, `-wem`) is relevant since WP-A1 (D18): banks, ATL triggers, playable trees, the mix and the
reverb impulse responses come from them, and the decomposed package carries `audio.json` with Ogg media.

## Verified on this machine

```
cargo build -p starbreaker            # 30 s wall, debug profile is opt-level 1
starbreaker entity loadout Gladius    # 1.6 s, resolves the full hardpoint tree
starbreaker entity export Gladius gladius.glb --lod 1 --mip 2
                                      # 4.8 s, 67 MB GLB: 1072 nodes, 220 meshes,
                                      # 184 materials, 334 PNG textures, 42 skins,
                                      # KHR_lights_punctual / transmission / ior /
                                      # volume / texture_transform — and 0 animations
```

Toolchain present: rustc 1.99.1, node 26.13, python3 + uv, blender, clang/cmake,
webkit2gtk 2.54 + gtk3 (Tauri deps), Codex CLI 0.167 (`gpt-6-astra`, high).
**Unreal Engine 5.8.2** (`++UE5+Release-5.8`, CL 56702186) is installed at
`~/UnrealEngine/5.8` (Linux editor; `Engine/Binaries/Linux/UnrealEditor`). GPU:
RTX 4090 (Nanite, Lumen and hardware ray tracing are fine on Linux/Vulkan). The install (73 GB) ships the
plugins the UE briefs need: `Interchange`, `InterchangeEditor`, `PythonScriptPlugin`,
`GeometryScripting`, `EditorScriptingUtilities`. Disk: 84 GB free on `/` — exports and `target/` must stay bounded.

## Gaps we must close

The viewer renders in Unreal (plan D2), so the decomposed package — not the GLB —
is our interchange. Ordered by how much they block that path:

1. **No in-memory decomposed export, no C ABI, no cache.** The exporter writes a
   folder each time; the UE app wants the same package as bytes and a build-id-keyed
   cache so repeat loads skip the export (WP-R1 sink abstraction + layer-1 cache,
   WP-R4 FFI).
2. **No "clip catalogue" API** (see 3 below; WP-R3).
3. *(Lower priority now)* **Vehicle GLBs carry no animations.** `pipeline/glb_assembly.rs` passes
   `animations: Vec::new()` to `GlbInput` for entity exports (lines ~477 and ~521).
   The emitter (`gltf/animation.rs::add_animations`) exists and is used by the
   character path; vehicle clips are only serialised into decomposed
   `animations/*.json` sidecars (Blender convention: Z-up, `[w,x,y,z]`, per-sample
   axis-swapped). Fix: resolve clips for the root skeleton + child skeletons
   (`chrparams` ∪ DBA catalogue) into `clip::Clip` (bones **by node name**, which
   `shared_clip()` already does from CRC32 hashes) and pass them into `GlbInput`.
   Keep the glTF Y-up convention (clips are emitted under the `CryEngine_Z_up`
   wrapper node like the geometry).
   Clip catalogue detail: the viewer needs a list before loading anything:
   clip name, source (`chrparams` event / DBA-only), fps, frame count, Mannequin
   fragment + tags (`animation/mannequin.rs`), and which entity/skeleton owns it.
   Today that information is only assembled inside `decomposed.rs`.
4. **Library surface is `pub(crate)` in places.** `pipeline`, `gltf`, `decomposed`
   are crate-private modules with a curated `pub use` list in `lib.rs`. We can
   call `assemble_glb_with_loadout*`, `skin_to_glb`, `resolve_loadout_meshes`,
   `query_animation_controller_source`, `DecomposedExport`, `ExportOptions`. Anything
   else needs a small upstreamable `pub` widening in our submodule branch.
5. **Primary-state transforms are not in the clips** (whitepaper §15.1). Landing
   gear "deployed" vs "retracted" full travel, canopy slide, wing fold are driven
   by Mannequin + vehicle C++ in the game. The clips carry secondary articulation.
   `ExportOptions::apply_default_animation_pose` bakes the `landing_gear_extend`
   pose into the rest pose. The viewer should expose "snap first / snap last /
   play" exactly as the Blender addon does and not promise more.
6. **Materials in GLB are PBR approximations.** Layered/tint-palette materials are
   flattened to colours + textures; decals, POM and glass become glTF extensions.
   For Unreal we read the `*.materials.json` sidecars
   (shader family, texture slots with semantic roles, palette routing, public
   params) and build Material Instances, not the GLB materials.
7. **Coordinate conventions.** Source is CryEngine right-handed Y-up on disk with
   `xyzw` quaternions; GLB wraps everything under a `CryEngine_Z_up` node. Unreal is
   left-handed Z-up, X forward, centimetres. The UE importer owns that mapping
   (Interchange handles glTF → UE if we import GLB; our own mesh builder must do
   the swap + ×100 scale itself).

## Reusable assets for our agents

- Formats reference: `vendor/StarBreaker/docs/star-citizen-animation-formats-whitepaper.md`
  (IVO, CHR, SKIN, NMC, CDF, chrparams, DBA/CAF, compression, axis mapping).
- Export contract: `vendor/StarBreaker/docs/decomposed-export-contract.md`.
- Interiors: `vendor/StarBreaker/docs/socpak-structure-export-guide.md`.
- Lighting units: `vendor/StarBreaker/docs/star-citizen-lighting-research.md`.
- Reference for entity search / localisation / companion-file resolution:
  `vendor/StarBreaker/app/src-tauri/src/{commands,state,datacore_commands}.rs`
  (the upstream Tauri app; we do not build one).
- Upstream engineering rules worth inheriting: `vendor/StarBreaker/AGENTS.md`
  (root-cause fixes, no per-asset hard-coding, `//!` module headers, sequential
  cargo builds across agents, debug profile for iteration).
- MCP server (`mcp/`) exposes `search_entities`, `entity_loadout`, `p4k_read`,
  `dba_dump`, `mannequin_dump`, `image_preview`, … — build once and point
  `.mcp.json` at it so agents can research game data without shelling out.

## Test entities

| Entity | Why |
| --- | --- |
| `AEGS_Gladius` | small, fast (5 s), 42 skins, landing gear + canopy clips |
| `RSI_Scorpius` | the whitepaper's worked example: 33‑bone gear rig, wings, canopy, asymmetric keys |
| `DRAK_Cutlass_Black` | interior socpak, lights, doors/ramps (interior clips keyed per entity) |
| `masculinedefault.chf` (via `chf to-glb`) | soft-skinned character path, face clips (later milestone) |

## Upstream status

The rest of this document is the state of 2026-10-15. This section is kept up to date by the sync (WP-D1, "The StarBreaker
sync").

- **Upstream's changes with us:** the pin holds all of upstream's `main` at `1ce32d1b` (0.4.0, 2026-12-20) since 2026-12-27.
  What it brings that the viewer does not use yet: shader graphs translated from the game's shaders (an export option, off
  here: a quarter more time for a Gladius and 1.5 % more data), light probes and fog. The viewer imports interior decal
  projectors using Unreal's DBuffer. StarBreaker exports their shader-declared material defaults with graph translation off.
- **Our changes upstream:**

| Pull request | Subject | State |
| --- | --- | --- |
| [#54](https://github.com/diogotr7/StarBreaker/pull/54) | Decomposed GLB export, animation catalogue, lights, collision, interior doors, player kit | merged 2026-11-13 |
| [#81](https://github.com/diogotr7/StarBreaker/pull/81) | The text of elements in converted binary XML | open since 2026-12-27 |
| [#82](https://github.com/diogotr7/StarBreaker/pull/82) | An entry of the enclosing loadout wins over the class's default on the same port | open since 2026-12-27 |
| [#83](https://github.com/diogotr7/StarBreaker/pull/83) | An item exported by itself keeps its default geometry | open since 2026-12-27 |
| [#84](https://github.com/diogotr7/StarBreaker/pull/84) | Smoothness of normal maps with a separate alpha file, whatever their name | open since 2026-12-27 |
| [#85](https://github.com/diogotr7/StarBreaker/pull/85) | The opacity that a material's pass uses, in its sidecar | open since 2026-12-27 |
| [#86](https://github.com/diogotr7/StarBreaker/pull/86) | The colour of every light state, with its temperature | open since 2026-12-27 |
| [#87](https://github.com/diogotr7/StarBreaker/pull/87) | Loose aim poses in the character catalogue and its clip export | open since 2026-12-27 |
| [#88](https://github.com/diogotr7/StarBreaker/pull/88) | Filters with `**` find every file they describe | open since 2026-12-27 |
| [#89](https://github.com/diogotr7/StarBreaker/pull/89) | Panel layout applies the size limits of styles and of the other axis | open since 2026-12-27 |

- **Other people's fixes, in our fork** (since 2026-12-28, `scviewer/community-fixes`): from their open pull requests, which
  upstream has not answered, and from upstream's unmerged `feature/shaders`. Taken over or rewritten; the commits name the
  sources:

| From | What it corrects |
| --- | --- |
| [#63](https://github.com/diogotr7/StarBreaker/pull/63) | A ship's paints: those given as `materialVariants` (the 300i had none), only the ones its paint port accepts, each with its own palette; hull parts wear the equipped paint; ports of large records |
| [#67](https://github.com/diogotr7/StarBreaker/pull/67) | A paint that names only a palette draws with its own geometry's material |
| [#69](https://github.com/diogotr7/StarBreaker/pull/69) | An entity's own material and palette (`SGeometryResourceParams.Material`), a worn backpack's for one |
| [#64](https://github.com/diogotr7/StarBreaker/pull/64) | `p4k list --crc` |
| [#75](https://github.com/diogotr7/StarBreaker/pull/75) | References of the converted XML whose index has more than 16 bits |
| [#80](https://github.com/diogotr7/StarBreaker/pull/80) | The shader cache in an archive of version 2 |
| `feature/shaders` | Interior parts that share a geometry and not a material; ports read without the records they refer to; parts placed by a character definition |
| the fork of fleetyards | A mesh's second block of materials; texture coordinates that are not numbers |
| our own, on top of these | An attached part's look: the ship's where the part's record says so (`follows_root_look`), its own under single paints (`paint_looks`); interior parts that share a mesh with other material slots |

What we have beyond upstream (about 24,000 lines) goes there by subject: archive and loadout corrections; material slots,
attachment frames and lights; interiors and their interactions; Mannequin and player kits; sound; the screens of panels.
