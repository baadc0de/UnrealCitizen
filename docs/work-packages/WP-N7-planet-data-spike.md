# WP-N7 — Planet data spike (StarBreaker)

**Goal:** find how Star Citizen reads planet and moon data from `Data.p4k` and its object containers, by extending
StarBreaker, far enough to say whether a landable surface (heights, materials, placement) and the body's frame,
gravity and atmosphere can be derived from the game data. Phase 0 of D20, after WP-N3. Phase 0 itself runs on
synthetic planet data (owner, 2026-11-29); this spike decides what replaces it.

## Inputs

- `vendor/StarBreaker/crates/starbreaker-3d/src/socpak.rs`: `PlanetAreaEntity` (`:1417`) and `LandingArea` (`:1410`) are
  on the non-visual skip list today.
- WP-N3's inventory (`docs/pu/data-inventory.md`): the chosen body's records and containers.
- StarBreaker rules: `vendor/StarBreaker/AGENTS.md`; patches on a `scviewer/<topic>` branch in the submodule, upstreamed
  through WP-D1.

## Rules

- Read the files the game ships; no memory reading, injection or debugging of the running game.
- Archives and generated game-derived exports (dumps, height grids, images) stay in `./out/` and never enter git.
  Written findings and cited record names, paths and values in documentation are allowed (as in WP-N3).

## Scope

1. Identify the planet-related entities, records and files for one body: what `PlanetAreaEntity` references, which
   files hold height or terrain data, material and ecosystem data, and the body's radius, rotation, gravity and
   atmosphere.
2. Prototype readers in StarBreaker for what is found (behind tests), enough to dump a height sample grid for one region.
3. A written result in `docs/pu/planet-data.md`: what is readable, what is procedural or shader-side and not in the
   archive, and a recommendation: game-derived surface, partial reconstruction, or an invented surface declared as such
   (the owner decides the last two).

## Verification

A height sample grid for one region of the chosen body dumped from the archive, with the commands to reproduce it, or a
documented reason why the data is not in the archive.

[Spike results and reproduction commands](../pu/planet-data.md) include the Lorville elevation grid, its registration against shipped positions and the limits on touchdown accuracy.
