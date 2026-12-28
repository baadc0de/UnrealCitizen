# WP-N7 — Planet materials and ground cover spike (StarBreaker)

**Goal:** find how Star Citizen stores **planet surface materials and ground cover** in `Data.p4k` and its object
containers, by extending StarBreaker, far enough to say which of them could serve UnrealCitizen's system generator as
asset kits. Phase 0 of D20, after WP-N3.

**Narrowed by the owner (2026-11-29, D23).** Systems and bodies are generated (`docs/05-game-direction.md` §5). This
spike does **not** reconstruct Star Citizen's planets, moons or systems: no height or terrain grids, no body radius,
rotation, gravity or atmosphere, no frames, orbits, landing areas or object-container layout of real locations. Phase 0
runs on synthetic planet data, which becomes the first step toward the generator.

**First pass: accepted as a reference** (owner, 2026-11-29). The Hurston spike near Lorville (`docs/pu/planet-data.md`,
#78) reconstructed nothing. The game generates its surfaces at run time: a procedural evaluator
works from a seed over authored layers (a coarse global elevation map, ecosystem tiles, ground layers, local modifiers),
and no metre-scale surface is stored. Its Lorville elevation sample shows what a planet in Star Citizen's style looks
like and is a fine reference for UnrealCitizen's generator. **It is not used directly.** That pass already identifies
the material and ecosystem chain (the `PlanetTerrain` material, the 16 `.eco` ecosystems, ground layers, object
presets), so the remaining scope below starts from it.

**Second pass** (2026-12-28): the scope below, answered in [`docs/pu/planet-materials.md`](../pu/planet-materials.md) with
one biome of Hurston, `savanna_dry_trees_01`; `starbreaker planet list` and `planet export` are its tools.

## Inputs

- `vendor/StarBreaker/crates/starbreaker-3d/src/socpak.rs`: `PlanetAreaEntity` (`:1417`) is on the non-visual skip list
  today; follow it only as far as it leads to material and ground-cover data.
- WP-N3's inventory (`docs/pu/data-inventory.md`): a body's records, used only to find one example biome.
- StarBreaker rules: `vendor/StarBreaker/AGENTS.md`; patches on a `scviewer/<topic>` branch in the submodule, upstreamed
  through WP-D1.

## Rules

- Read the files the game ships; no memory reading, injection or debugging of the running game.
- Archives and generated game-derived exports (textures, meshes, dumps, images) stay in `./out/` and never enter git.
  Written findings and cited record names, paths and values in documentation are allowed (as in WP-N3).
- Whether any of these assets may be used under the generator is an owner decision (`docs/05-game-direction.md` §11);
  this spike only says what exists and what reuse would take.

## Scope

1. **Surface materials:** the terrain material layers and their textures and parameters (how layers blend, what drives
   them: slope, altitude, moisture or masks), and how they map to the existing material import (WP-U2, Substrate).
2. **Ground cover:** the ecosystem or biome sets (vegetation, rocks and other scatter), their meshes, and the placement
   rules and parameters (density, scale, slope and altitude limits, clustering) stated independently of any one body.
3. Prototype readers in StarBreaker for what is found (behind tests), enough to export one biome's material set and
   ground-cover kit.
4. A written result in `docs/pu/planet-materials.md`: what is readable, what is procedural or shader-side and not in the
   archive, and what a generator would need to drive each kit (inputs it must produce, e.g. slope, altitude, biome id).

## Verification

One biome's surface material set and ground-cover kit exported from the archive into `./out/` and shown in the viewer or
listed with its parameters, with the commands to reproduce it, or a documented reason why the data is not in the
archive.

First pass (#78, under the original brief, whose verification was a height sample grid for one region): [spike results
and reproduction commands](../pu/planet-data.md), including the Lorville elevation grid, its registration against
shipped positions and the limits on touchdown accuracy. Its tools (`scviewer p4k-member`, `scviewer planet-grid` and
the StarBreaker elevation reader) stay available for reference.
