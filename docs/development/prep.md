# Prep and the archive cache

For looking up, by a task that prepares scenarios or changes what a package or a prepared level contains.

## Planet ground

Use `scviewer kit --planet-ground --key <key.json> <kit-folder>` for soil, scree, bedrock and a resolved sand surface. The default kit command still exports the valley kit. The `uc-planet` example `ground_maps <pieces> <map-folder> <seed> <body-id> <radius-m> <level> [sea-mm]` writes six equiangular BGRA faces for the colour and world-normal maps, `edge.txt`, and the body's orbit key in `key.txt`. Submerged texels use the sea palette and radial normals. The sea level defaults to zero. Level 10 gives 1,024 texels per side.

Run the game editor with `-run=SCPreparePlanetGround -Kit=<kit-folder> -Orbit=<map-folder>`. It requires `key.txt` (refusing in one line when missing or malformed), stores that digest on `T_PlanetOrbitColour` and `T_PlanetOrbitNormal` as `UUCPlanetOrbitKey` asset user data, and writes the near instance `MI_SC_PlanetGround`, its body-texture child `MI_SC_PlanetGroundBody`, the two orbit arrays, the mid-distance relief volume and the layer textures to `/Game/SC/Planet`. Pass `game/Content/SC/Planet` as `-PlanetContent` when staging a map that needs it. Both instances use the plugin's `MI_SC_Ground_TwoSided` and the `MF_SC_PlanetFace` lookup. The colour table is `crates/uc-planet/planet_palette.json`, shared with the Rust painter.

`MF_SC_PlanetFace` returns `UVFace` for the array lookup and `UVdx` and `UVdy` for its mip gradients. The gradients project the direction's derivatives onto the pixel's own face, with a zero slice component.

## Scenarios

- **Prep** (`-run=SCPrepare`) re-runs the pack writer for every pack of a scenario: re-prep **only the scenarios whose
  packs or record a change can alter**, after the last change that can alter them (a later fix that changes a pack or
  a record means prepping again; the final checks must see the head's artifacts). A warm archive cache makes a pack
  seconds (the large hangar 5–9 s, `c2_hangar` 36 s warm against 262 s cold); a miss costs one to five minutes per
  source (hangars 1–1.5 min, the C2 3 min, the rest stop 3–5 min), and each source is exported twice, once with the editor's
  options and once with the writer's (no materials, no lights; sharing one package is held back, see
  `sim_pack::export_model`). Packages are 0.9–4.5 GB for ships and hangars and 13.3 GB for the rest stop;
  `phase1_route` needs about 45 GB of cache for both variants. **Memory** (private commit, measured 2026-12-27):
  an export of the rest stop takes 26 GB, of a hangar 8 GB; the editor 43 GB while it imports the rest stop and about 7 GB
  between two levels, which it unloads after each save (`SC_PREPARE unloaded … editor_commit_mb=<after> (<before> …)
  peak_editor_commit_mb=…`). A prep with the rest stop therefore wants 45 GB beside what else runs: no other editor and no
  heavy build with it. An editor that is much larger after an unload holds something it should not.
  - **Layout.** The archive cache is `cache/v2/` of the repository root (`CACHE_LAYOUT_DIR`): its `manifest.json`,
    the packages and indexes with their sidecars, and `pins/`. A checkout of `main` before the WP-H pipeline pass
    keeps its own files at the top of `cache/` and never looks into `v2/`, so the two can share a `cache/` without
    serving or evicting each other's entries. Nothing is migrated: the first prep on `v2` is cold. The top-level
    `*.tar`, `*.bin` and `manifest.json` of the old layout can be deleted by hand once no older checkout uses that
    cache (the UE-side `cache/processed/` is another cache and stays).
  - **Outcome lines.** Each child's `SC_PREPARE_CHILD` line ends with
    `cache=hit(…)|miss(hits=<h>,misses=<m>,evicted_mb=<e>) why="<reason per miss>"`, the editor's own exports print
    `SC_PREPARE exported … cache=hit|miss evicted_mb=<e> why="…"`, and the run starts with `SC_PREPARE cache dir=…
    cap_gb=… need_gb=… override_gb=… pin_since=…`. A miss says why: `absent`, `evicted (<MB>, <s> ago, under a cap of
    <n> GiB)`, `key differs: <the parts of the key that differ, cached and wanted>`, `removed` (the file deleted behind
    the cache's back) or `corrupt: …`. A warm prep is all hits with `evicted_mb=0`; anything else that costs later
    (an eviction, pinned entries over the cap, a cap below prep's need) is an `SC_PREPARE_WARN` line.
  - **Key.** `CACHE_FORMAT_VERSION`, the exporter identity, the archive build, the entity and the export options. The
    identity (`EXPORTER_VERSION`, `crates/scviewer-core/build.rs`) is the vendored exporter's revision; when its tree
    is dirty, a hash of its changes (the diff and the untracked files), so every further edit is a new key; and a hash
    of the scviewer-core sources that shape cached bytes (`exporter_identity.rs`'s `CACHED_BYTES_SOURCES`: the package
    export, the tar, thrusters and the DataCore records they read, engine textures and the render fixture they embed
    (`StarEngineRender.json`), options, player, catalogue, index; a test holds the list closed over the helpers and the
    `include_str!`/`include_bytes!` files they use). A dirty tree is hashed byte for byte, and a build whose git cannot
    list the dirty changes fails rather than name them `dirty=true`. An edit to one of those makes the
    next prep cold; rebuilding the rest of the writer keeps the cache (measured). `CACHE_FORMAT_VERSION` is bumped for
    what that list cannot see: a consumer-visible format change, or a change in a helper outside it.
  - **Cap.** A write evicts least recently used entries down to the cap: the user's `SCVIEWER_CACHE_CAP_GB` when set
    (it overrides everything), else what prep states it needs (`[UnrealCitizen.Prepare] CacheCapGb` in
    `game/Config/DefaultGame.ini`, 48: the largest scenario's packages), else the need the last prep recorded in the
    cache's `manifest.json` (so a test or the viewer run later does not trim the cache to its own default), else
    20 GiB. Prep pins what its run uses (its editor session and its children), and the pin is on record in the cache,
    one file per process outside the manifest (`cache/v2/pins/<pid>-<start>.json`: process id, process start time,
    since when): no writer and no explicit eviction (`sc_cache_evict`, even to zero), in whichever process, removes an
    entry a live run has used, whatever the cap. A pin goes only when its process has exited or its id names another
    process; one whose process cannot be queried is kept, and an unreadable pin record holds everything while its
    process may run. A lost or broken `manifest.json` loses no pin, and while a pin holds the entries recovered from
    disk count as just used. Uses are stamped by the cache's own clock, which never runs backwards, so setting the
    system clock back makes nothing evictable. Entries pinned beyond the cap are kept
    and reported (`over_cap_mb`). The browser index is named by format, build and exporter identity
    (`entities.v<N>.<build>.<identity>.bin`): two checkouts of different identities sharing a cache keep one each.
  - **Copying a cache.** Every published file has a sidecar beside it (`<name>.meta`: its key, size and SHA-256,
    written once the file is complete). Copy a package **with its sidecar** into another checkout's `cache/v2/` and it
    is adopted at its first lookup (reported as `adopted …`) or listed at the next write, with or without a
    `manifest.json`. A file without a sidecar that vouches for it (none, another key's, other bytes: a copy still in
    progress, a renamed file, a publication interrupted before its sidecar) is refused, reported (`unverified: …`)
    and deleted at the next lookup, write, eviction or manifest rebuild.
  Run prep from the checkout it prepares (the cache is `./cache/v2` of the repository root; the writer's children are
  given the editor's cache directory, and `--no-cache` when the editor has none, `-SCCacheDir=none`).
