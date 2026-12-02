# Simulation pack v2

A pack is a bundle of typed sections (v2, WP-F2: `docs/work-packages/WP-F2-flight-data.md`). A `vehicle` or `environment` section describes one ship or one environment in its own X-forward, Y-right, Z-up frame; the Rust writer bakes the decomposed package's mesh and instance transforms into that frame. A `flight` section carries a ship's typed flight, aerodynamic and quantum records. The writer produces one pack per asset: an environment's has its contact section; a ship's has its contact section and then its flight section, under the same id. `sim-pack-merge` joins packs into one for a session that holds several. Queries need neither the archive nor Unreal.

## Produce and replay

Run these commands from the repository root. The scenario supplies both asset identifiers.

```powershell
$s = Get-Content game/Config/Scenarios/c2_hangar.json -Raw | ConvertFrom-Json
cargo run --locked -p scviewer-cli --bin scviewer -- sim-pack $s.vehicle out/n6/c2.ucpack
cargo run --locked -p scviewer-cli --bin scviewer -- sim-pack $s.environment out/n6/c2_hangar.ucpack
cargo run --locked -p uc-bot -- --pack out/n6/c2.ucpack
cargo run --locked -p uc-bot -- --pack out/n6/c2_hangar.ucpack
cargo run --locked -p uc-bot -- --landing out/n6/c2.ucpack out/n6/c2_hangar.ucpack
```

The writer accepts the existing global `--p4k`, `--cache` and `--no-cache` options. Output must be a file under `./out/` or the selected cache. Publication replaces the destination after the complete pack has been encoded and written. The writer prints one `section=<kind> schema=<n> id=<source> section_digest=<digest> …` line per section, then `<path> <bytes> bytes <digest> sections=<n>` last; the prep step reads that last line's digest. `sim-pack-merge` prints the same way.

`cargo run --locked -p scviewer-cli --bin scviewer -- sim-pack-merge out/n6/c2_scenario.ucpack out/n6/c2.ucpack out/n6/c2_hangar.ucpack` concatenates packs in argument order (no archive needed). The same `(kind, id)` twice is refused. `uc-bot --landing` and `--contact-gate` take a pack's one vehicle section and one environment section, so a merged pack can be passed for both arguments; a pack with several sections of the wanted kind is refused rather than one being picked. When the merged pack has a `world` section, `sim-pack-merge` then runs the rules' cross-section validation (`uc_rules::content::bundle_frames`, WP-F3 §6) and refuses the merge if a named environment is missing or bound twice, or a landing area's pad is not exactly one `Pad` pose of its frame's environment.

### World pack (WP-F3)

```powershell
cargo run --locked -p scviewer-cli --bin scviewer -- world-pack --route game/Config/World/phase1-route.json --terrain out/f3/phase1-world.ucpack
cargo run --locked -p scviewer-cli --bin scviewer -- sim-pack Data/ObjectContainers/PU/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak out/f3/rs_ext_hur-l1.ucpack
# … one sim-pack per environment the route's frames bind (both instanced hangars too), then:
cargo run --locked -p scviewer-cli --bin scviewer -- sim-pack-merge out/f3/phase1.ucpack out/f3/phase1-world.ucpack out/f3/rs_ext_hur-l1.ucpack …
```

`world-pack` (`crates/scviewer-core/src/world_pack.rs`) writes one `world` section whose id is the route file's `name`, and prints like `sim-pack`. It takes the same global options and output rule. The route file (`game/Config/World/*.json`, tracked) selects by identity only: each kept frame's structured path from the system root (container segments by `@entityName`, an instanced-interior gateway as an entity segment by `EntityCryGUID`), its pinned GUID and `@starMapRecord`, its stated kind and the environment section it binds; the `StarMapObjectType` GUID → kind table; the landing areas with their environment, pinned mount and GUID; and the quantum destinations (frame and record only: the extractor decides each marker and its provenance: a single marker entity in the frame container's own SOCs, a `QuantumTravelMarker` or one that references the record, is the marker at its position; else the frame origin, Sourced only when the record is the frame placement's own and its map type is not on its parent's surface, else the declared fallback with its reason; several marker entities are an error). The extractor never branches on an asset name, and a path that does not resolve exactly once, a pinned GUID that differs, or a map type that contradicts the stated kind is an error. A container segment is matched among the inline children nested under its parent in the parent's manifest and the children of the parent's own socpak manifest; the system root's segment is the root manifest's `@name`. Frames are written depth first, children in source order; each frame's parent is its nearest kept ancestor, and an unkept container between them (Lorville's `lorville_sp_ext`) is composed into the link exactly in integers, one factor per placement; an unkept container with a physics grid, a `starMapRecord` or body evidence (an ALE) is refused, and the route must keep it (an environment binding belongs to the kept frame that binds it). An entity segment is spelled as the archive spells the GUID, and two entries that resolve to one placement are refused. A landing area's pinned mount `interior/<i>:<name>` is resolved as node `i` of the environment writer's own SOC hierarchy and must be spelled as the writer spells it; its pad must be one LandingArea among that node's SOCs, and the pad id is that mount and the GUID as authored. The conversions, matching, ordering and composition are `uc_rules::placement`, and the XML traversal is `uc-world-walk`; `uc-conformance`'s world witness runs both over a synthetic tree on both targets. An interior's link ends with the gateway join, the declared identity. The extractor reads the archive's members and records directly (about 2 s with a warm index); the environment sections come from `sim-pack` (Green Glade's exterior takes about 3 minutes uncached). The archive gate is `cargo test -p scviewer-core --test world_pack -- --ignored --nocapture`.

## From the prep step (N6b)

`UnrealCitizenEditor -run=SCPrepare -Scenario=<name>` writes the scenario's packs after its levels (WP-F10, record format 35, `docs/work-packages/WP-F10-scenario.md` §3, §6). It resolves the archive once (the path the Rust session opened, auto-discovery included, `sc_archive_path`) and one writer: `cargo build --locked -p scviewer-cli` once, then that `target/debug/scviewer.exe` for every child, or the executable `-SimPackCli=<scviewer.exe>` names. The writer's BLAKE3 is the record's `provenance.writer`. Every archive-reading child gets `--p4k <the resolved archive>` and prints `archive=<build>`; prep refuses a child of another build before it writes the record. The packs, always regenerated, in the record's order:
- `sim-pack <source>` per environment (the section id is the route's own spelling of the environment when the scenario has a `world`, else the definition's) and per vehicle (the archive's bare class name);
- with a `world`: `world-pack --route <file>` (adding `--terrain` exactly when the definition has `terrain_mesh`, WP-F10 PR 2; its `route=<blake3>` must equal the requested file's), then `sim-pack-merge` of the world pack, each environment pack and each vehicle pack, in that order, into the scenario bundle;
- with `terrain_mesh` (PR 2): `terrain-mesh` on the bundle (below), the glb imported as one static mesh into the terrain level.

Each is written under `./out/sim-packs/<name>/`, its trailer checked against the printed digest with UE's `FBlake3` (`FUCPrepared::SimPackDigest`), then moved to `Content/SCPacks/<name>/` (`env-<i>.ucpack`, `vehicle-<i>.ucpack`, `world.ucpack`, `bundle.ucpack`; gitignored, not staged in a packaged game until F9). The record names each pack by its path relative to `Content/` and its digest (`environments[i].pack_digest`, `vehicles[i].pack_digest`, `world.pack_digest`, `bundle.digest` with `bundle.inputs`, the merged digests in order); every reader resolves a pack from the record, never by deriving a file name. The singular `vehicle_pack_digest` and `environment_pack_digest` are the pilot ship's and the start environment's. The same archive and writer give the same digests (reproducibility in `viewer/verification/WP-F10.md`). Prep logs each child's wall time and its own peak working set (`SC_PREPARE_CHILD … peak_child_mb=`). The codec exists only in Rust; C++ reads only the magic and the trailer.

**`scenario-verify`** (archive-free): `scviewer scenario-verify --scenario <id> --record <Content/SCPrepared/<id>.json> [--route-name <name>] [--route <file>]` checks a format-35 record's packs: the record's own id is `<id>` and every pack path is the one its place determines for that id; every pack exists, its trailer is valid and its digest is the recorded one; each input holds exactly its sections (an environment pack one `environment` section under the route's id, a vehicle pack the `vehicle` and `flight` sections under its record name, the world pack the route's `world` section, whose id must equal `--route-name` exactly: the `name` the caller reads from the route file the definition names, required for a record with a world and refused without one; from WP-F10 PR 2, exactly the `terrain` sections of the route's terrain bodies, in the route's order, when the record's definition has `terrain_mesh`, read from the route file `--route` names (its `name` must equal `--route-name`; required then), and none otherwise; `terrain_level` present exactly with `terrain_mesh`, its `frame` the definition's); the bundle's sections are its inputs' in `inputs` order and pass `check_bundle`; each placement's landing area names exactly one world landing area in the placement's environment, whose pad is the recorded `pad` and one `Pad` pose of that environment's section. It prints one `FAIL <reason>` line per failure and exits non-zero, else `OK scenario=<id> …`. Prep runs it on the candidate record before publishing, and `-run=SCPrepare -Check` on the published one (Problem(Deep)), both with `--route-name` read from the route file and `--route` the file itself when the scenario has a `world`.

**`terrain-mesh`** (archive-free, WP-F10 §7): `scviewer terrain-mesh --pack <bundle.ucpack> --frame <path> --texels <n> <out.glb>`
writes the presentation mesh of a body's elevation map around a world frame as binary glTF (`scviewer-core`
`terrain_mesh`). `--frame` is the frame's structured path below the system root as JSON, the definition's form
(`[{"kind": "Container", "name": …, "occurrence": 0}, …]`, unknown keys refused); the command prepends the world
section's root segment and matches segment by segment. The frame's parent chain (itself included) must reach exactly one
`Body` frame with a `terrain` section; the radius is that body's `terrain_radius_um`. The centre is the texel containing
the frame origin's direction (`uc_rules::terrain::texel`); the `(2n+1)²` vertices (`n` 1 to 64) are the texel centres'
exact inverse projection (`λ = 2π(c + ½)/W`, `φ = π(½ − (r + ½)/H)`, Cry `(cos φ cos λ, cos φ sin λ, sin φ)`, `K`) at
`R + height_um(sample)`; a window whose rows leave `[0, H)` is refused (it would reach a pole); columns wrap for the sample
and stay unwrapped for the geometry, so the patch is contiguous across the seam. Vertices are composed into the frame in
`f64` from the world links' exact `i64` translations and canonical quaternions, `p_frame = R_totalᵀ (p_body − T_total)`,
then written as `p_gltf = C⁻¹ p_pack = (p_y, p_z, −p_x)` metres in `f32` (`C = canonical()`, so the environments'
importer maps pack metres to the level's centimetres on the same axes), two triangles per quad (diagonal `(c, r)`–`(c+1,
r+1)`) wound counter-clockwise from outside the body in glTF coordinates, per-vertex normals averaged from the adjacent faces.
The glb depends on the bundle's `world` and `terrain` sections only. Its lines: `terrain body=… size=WxH radius_um=…
texels=… centre=c,r sample=… height_um=… centre_vertex_m=x,y,z centre_distance_m=… frame_origin_body_m=…`, then
`<out> <bytes> bytes <blake3 of the glb> vertices=<n> triangles=<n> bundle=<the pack's digest>`. `--basis-witness <out.glb>`
writes the three-marker basis witness (pack `+X`, `+Y`, `+Z` at 1 m) with the same writer. Lorville (`phase1_route`,
`n` = 16): 33 × 33 vertices, centre texel (700, 313), sample 30,245, 866.341344 m above the 1,000 km sphere; the archive
gate is `cargo test -p scviewer-core --test terrain_mesh -- --ignored --nocapture`. **Not collision:** F7's clearance
samples the `terrain` section through `uc_rules::terrain`.

Prep (step 5) runs it with the writer and the scenario's bundle, imports the glb into the terrain level
(`FUCPrepared::TerrainLevelPath`, from the frame's canonical form and `texels`) as one static mesh through the
environments' importer (`FSCMeshImporter::Derive`, `FSCMeshes::Instantiate`), and stamps the level, besides its format,
build and save id, with `mesh=` (the imported glb's BLAKE3), `bundle=`, `frame=`, `texels=` and `writer=`; the record's
`terrain_level` is `{level, frame, mesh_digest}`. `Problem(Deep)` refuses a writer whose BLAKE3 is not
`provenance.writer` before any child runs (nothing is regenerated by it), then compares the stamp with the record and
regenerates the glb, which must hash to `mesh_digest`.

**`world-link`** (archive-free): `scviewer world-link --pack <pack> --from <path> --to <path>` prints the link
`p_from = t + R p_to` between two world frames composed by the same library (one JSON line: `translation_um`, `rotation`
rows, `quaternion_xyzw`); WP-F10's editor check places an environment level on the terrain level with it.
**`digest`**: `scviewer digest <file>…` prints each file's BLAKE3 (`package_showcase.ps1 -SimPackCli` compares a terrain
record's writer with it).

**`pad-set`**: `scviewer [--p4k <archive>] pad-set <socpak> [--pack <env.ucpack>] [--floor-witness <unreal.json>]` enumerates every `LandingArea` entity in every SOC of every mount of the environment's own hierarchy, as `interior/<i>:<name>`, GUID and whether it is attached (`ParentEntityCryGUID` and `AttachmentTarget`), with a fixed pad's own authored pose in its mount's frame (`local=<t_um>;<quat>`) and, where the hierarchy gives it, its mount's placement (`mount=…`). A fixed pad's line ends with `floor_drop_mm=<mm|none>`, the authored floor under it (owner decision 2026-12-01, `scviewer-core` `pad_floor`: of the SOCs' placed geometry, IncludedObjects brushes and CryXML entities with a geometry resource, the placements whose origin lies at most 1 mm above and at most 1 m below the pad plane and whose model bounds, read from the archive and placed by their transform, contain the pad origin's horizontal position, or, without bounds, whose origin lies within the pad's `dimensions` x/y extent; the highest is the floor, `floor_drop_mm` the pad plane's height above its origin), followed by one `floor <pad> drop_mm=… named=<0|1> rule=<bounds|pad-extent [reason]> origin_um=<x,y,z> geometry=<path> id=<mount>/<member>#<index> or <mount>/<entity>` line per candidate. With `--pack` it requires exactly one `Pad` pose per expected pair and no other, and fixed pads within 2 cm, 0.1° and 2 cm at the unit-axis endpoints of the authored pose composed with that placement; a fixed pad whose mount placement the hierarchy does not give is not witnessed, a failure (the pack's own frame is never the reference). With `--floor-witness` (the contact gate's Unreal outcomes, `pad_floor`: per traced pad `hit`, `below_plane_cm`, `component`, its `tags` and the hit placement's origin `placement_mm`) each expected fixed pad must have exactly one trace that hit within 2 cm of `pad plane − floor_drop` on a named floor placement (a tag naming its geometry, the hit instance's origin within 2 cm of the placement's); a pad without an authored floor, or a stray trace, fails (`floor-witness …` and `FAIL` lines, exit 1). The observed pose witness, the pad's `local=` pose composed with the environment actor or the imported sub-container in the saved level, is `UnrealCitizen.Prepare.Witnesses`; its last line is `pads=<n> archive=<build>`. Prep runs it on every environment of a scenario with a `world` before publishing (the structural pad check).

**`pack-json`** (archive-free): `scviewer pack-json <pack> --part world|pads` prints the world section as decoded, or an
environment section's id and its `Pad` poses (id; initial transform: origin in pack millimetres, axes in ppm), as one
JSON line with the pack's digest. WP-F10's gateway witness and the contact gate's floor witness read it.

## Wire contract

The first eight bytes are `55 43 50 41 43 4b 00 02` (container version 2). The last 32 bytes are BLAKE3 over all preceding bytes, including the version: the **pack digest**, the session's content identity. Everything between uses fixed-width, little-endian bincode 1 encoding. Structures concatenate their fields in declaration order. Integers have their declared width, enum discriminants use u32, an option uses a one-byte 0/1 tag, and strings and sequences begin with a u64 byte or element count. Strings are UTF-8.

The payload is a sequence of sections (at least one). A section is `kind: u32, schema: u32, id: string, payload: bytes`; its payload is that kind's structure at that schema version in the same encoding, decoded completely. `(kind, id)` is unique in a pack, and section order is part of the pack digest. A **section digest** is BLAKE3 of the section's encoding (kind, schema, id and payload), independent of its neighbours.

| Kind | Code | Schema | Payload |
|---|---:|---:|---|
| `vehicle` | 1 | 1 | a contact frame (below) of a ship; id: the entity class as given to the writer |
| `environment` | 2 | 1 | a contact frame of an environment; id: the `.socpak` path as given |
| `flight` | 3 | 2 (1 still decodes) | a ship's flight records (`uc_pack::flight::Flight`, below); schema 2 (WP-F5 §5.2) appends every other flight-model leaf of the ship records as raw `f32` bits; id: the entity class, as its `vehicle` section's |
| `world` | 4 | 2 (1 still decodes) | the route's frames, bodies, landing areas and quantum destinations (`uc_pack::world::World`, WP-F3 §2); schema 2 (WP-F5 §4.3) adds each body's atmosphere height, base temperature and pressure falloff; id: the route file's `name`; at most one per pack |

Versioning: the container version changes only with the container's layout. A new kind, or a new layout of a kind, is a new `(kind, schema)` pair (WP-F3 added `world`; its PR 2 adds `terrain`; WP-F5 adds `world` schema 2 and `flight` schema 2). A reader may know several schemas of one kind (`Kind::schemas`); `Kind::schema` is only the writer's current one. **A decoded `Section` keeps the schema its wire form named** (`Section::schema`), set after the decoder checked the pair is known, and every requirement is checked against that field, never against `Kind::schema()`, so an old section is never labelled as the new one. `Section::new` writes the current schema.

A world section (WP-F3, `crates/uc-pack/src/world.rs`) is in the contact sections' basis. Placements are `i64` micrometres parsed exactly from the containers' decimal strings, and orientations F4's canonical quaternion. Placement identities are structured paths (per segment its kind, container by `@entityName` or entity by `EntityCryGUID`, its name verbatim and its occurrence; the first segment is the system root manifest's `@name`); `path_id` gives their injective text form. Every value whose unit, epoch or meaning prep had to decide is an `Interpreted` value: the raw evidence (a decimal, or a DataCore float's bits), the field's interpretation model, the result rounded once exactly, and its provenance (sourced or declared) with a note; decode recomputes the result and refuses a model the field does not allow. Frame links, grid extents and frame kinds carry their provenance the same way. A landing area names its environment section, the pinned mount and the pad's GUID; the pad id must be `mount/GUID`. Cross-section references (environments, pads, a frame binding its landing area's environment) are checked when a session's content is built (`uc_rules::content::bundle_frames`, which first runs the section's own validation, so a bundle that did not come from the decoder is refused rather than indexed out of range). `Content::new` always derives the frames from the bundle; caller-given frames exist only in uc-rules' unit tests (`cfg(test)`), and integration tests give theirs as a world section.

**World schema 2** (WP-F5 §4.3) appends three `Interpreted` fields to each body: `atmosphere_height` (`Kilometres`, factor 10⁹, to µm; the ALE's `atmoParams.General.AtmoHeight`), `base_temperature` (`Kelvin`, factor 1,000, to mK; the atmosphere state template's temperature) and `pressure_linear_falloff` (`Fraction`, to ppm; `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` from the body pivot's component override when it sets the field, else from the pivot's entity class, the note naming which). The surface gravity and decay altitude (m/s² and m, by the client's body law) and the surface pressure (atmospheres, by its density law) are Sourced. Humidity, the gases and the optical heights stay recorded. The rules (`uc_rules::content::bundle_frames`) refuse a world section of schema 1, naming the section and its schema, and admit each body by WP-F5's bounds (`uc_rules::environment::BodyRule::admit`).

A terrain section (WP-F3 PR 2, `crates/uc-pack/src/terrain.rs`, written by `world-pack --terrain` for each body the route's `terrain` list names) holds one body's elevation map: the body frame's path (the section id is its canonical form, so one terrain per body), the width and height, the raw `u16` samples row-major from the north pole, `negative_offset` (ppm) and `scale_h` (µm) as `Interpreted` values from the ALE's `fNegativeOffsetWorld` and `fScaleH`, and the projection, N7's containing texel, declared. The map is the `.dds` the terrain material's elevation slot (`TexSlot8`) names, one tightly packed 16-bit red plane. `uc_rules::terrain` samples it: the direction through `K⁻¹` into the body's Cry axes, `u = atan2(y, x)/2π mod 1`, `v = 0.5 − atan2(z, hypot(x, y))/π` in `f64` through `libm`, the containing texel (column wrapped, row clamped), and the height `round_half_away((sample × 10⁶ − negative_offset × 65,535) × scale_h ÷ (65,535 × 10⁶))` µm exactly. `bundle_frames` requires the body path to name a body frame of the world section.

A flight section (WP-F2, `crates/uc-pack/src/flight.rs`, written by `crates/scviewer-core/src/flight_data.rs`) holds:
- the hull and its fitted flight controller, the root part mass and `maxBoundingBoxSize`;
- the IFCS speeds, both angular-rate sets, the authored motion limits, and both afterburner sets with all eight of their multiplier triples (linear acceleration and speed, each sign; angular acceleration and velocity; linear and angular time to full acceleration). Their ramp and capacitor fields are schema 2's (below);
- one thruster per port the vehicle XML types as a thruster and the default loadout fits: its item, group, both capacities, the authored flags and their axes;
- the aerodynamic coefficients and every aero surface;
- the fitted quantum drive's normal and spline profiles, its disconnect range, and the quantum tank's capacity.

**Flight schema 2** (WP-F5 §5.2, owner decision 2026-12-01) is schema 1's payload unchanged followed by an extension (`uc_pack::flight::ext::FlightExt`): the flight controller's `IFCSParams` leaves that schema 1 lacks, then one entry per schema-1 aero surface and per thruster, in their order. It carries every leaf of `IFCSParams`, `AeroSurface`, `SCItemThrusterParams` and the `CapacitorAssignmentInputOutputDef` records the afterburner references that the client's flight model reads and that is not in schema 1: those the reference model's aerodynamics use (U: the maximum pitch and yaw lift and drag coefficients, the landing gear's, `liftInducedDragReductionFactor`, the five lift and drag curves) and every other one, carried unused (C). The classification of every path, with its declared source type and unit or reason, is `crates/scviewer-core/src/flight_inventory.rs`; X paths (effects, animation names, localisation keys, the exhaust's backwash, signatures, the pilot's intoxication reference) are not carried, Z paths (`modifiers`, `modifiersLegacy`, `gimbalInteractionStateOverrides`) are checked empty at extraction. Encoding: a floating leaf is the record's `f32` bits as `u32` (never pre-quantised; triples and pairs in record order, not mapped to the pack frame), a flag a `u8` (0 or 1), an enumeration a `u32` code into the committed `EMotionProcessorLimiterType` table, an integer an `i64`, a curve a flag (`useLUT`), a `u32` point count (at most 63) and each point's `(x, y)` bits, a name a string, a list a `u32` count then its items, a capacitor reference its GUID text then its curve. The decoder refuses non-finite bits, a negative value where the leaf is non-negative (−0 allowed), a flag other than 0 or 1, a code at or beyond its table, more than 63 curve points and an integer out of range; the same `Section::validate` runs on encode and at in-memory admission. A schema-2 section carries `afterburnerNew` in schema 1's fields (DataCore declares it by value). The reference and substitute models require `(flight, 2)`.

Roles are found by the items' authored `AttachDef.Type` (`FlightController`, `QuantumDrive`, `QuantumFuelTank`), never by name. A fitted item that cannot be read is an error, unless the vehicle XML declares its port for item types that are none of the roles' (the Golem's pilot `SeatDashboard`); a thruster-typed port whose fitted item has no thruster parameters is an error too. Flag tokens are read in either case (the C2 authors `-y retro`).

Values are fixed-point integers in the units their field names state (mm/s, mm/s², µdeg/s, µdeg/s², g, mN, mm, ppm, µs, µSCU), rounded half away from zero from the record value widened to f64. Vectors are in the pack frame: a record vector `(x, y, z)` (X right, Y forward, Z up) is stored as `(y, x, z)`, and an angular triple as its magnitudes about pack X, Y and Z. Fields named `_record` keep the record's order: the bounding box, whose axis convention is not established (beside the hulls' extents the C2's and the Golem's resemble forward-first, the Gladius's right-first: suggestive only), and the aero-surface orientation angles, whose rotation order is not established. Aero-surface offsets are in the pack frame. A missing field is an error naming the ship and the path. The loader verifies the version, checksum, complete payload, every section's `(kind, schema)` and references; it refuses an unknown pair and a v1 file, since nothing in a pack may be skipped.

A contact frame contains the frame name, ordered collision objects, apertures, poses and support points; its layout is v1's pack unchanged. Each triangle holds three points, each point three i32 millimetre coordinates. Object and triangle ordinals break simultaneous-hit ties. An object records its source instance, node and physics part, its layer, its closed or static triangles and, where available, the aperture index and open triangles. The hull's enclosing axis-aligned sweep box is derived from its quantized vertices. Pose translations use millimetres and basis columns use signed parts per million. A moving pose includes both endpoints and its controlling aperture. The top-level pose is the local frame origin.

The v2 session ABI appends `create_with_pack` and advertises `UC_CAP_PACK`. Supply the pack bytes and set `UcConfig.pack_digest` to the independently configured content digest. Creation checks that digest and the rules identity and owns the decoded content (every section) for the life of the session. Existing toy sessions still use `create`. Checkpoints carry the configured content identity.

## Contact sources

- Root vehicle CryPhysics shapes supply hull contact. Child items and interior placements supply the deck layer, which includes walls, stairs, equipment and moving surfaces. The writer traverses GLB scene nodes, resolves loadout parents and helper frames, and applies container transforms. SOC bone attachments and landing areas can ride animated elevator frames.
- The exporter has already classified CryPhysics shapes. Interaction, tires-only, grid-volume and no-surface shapes, SDFs and damage records are excluded from pawn obstacles. All physics part indices are eligible. Assets with no physics records use the instanced render triangles as P3's fallback, tagged `#render`. The separate root physics-grid proxy supplies closed membership volumes. The primitive tessellation uses P3's 16 radial segments and four rings per hemisphere.
- DataCore's landing system supplies each spring attachment, offset, orientation and target length. The support point represents its target-length endpoint in the authored helper frame. Spring compression under load is a separate simulation decision. Seat poses use the seat attachment bone. Pads come from the placed `LandingArea` SOC records of the source hierarchy, including their instance dimensions when exported by the game.
- Doors and ramps use authored transition or open/close tags, clip ownership and node channels. The pack bakes first/last open keys for a reversible transition, or the final states of separate open and close clips. Frame and seat attachment helpers inherit their controlling aperture. A nested independently driven door uses its parent's initial pose. A missing open endpoint leaves rest collision in use and the probe reports an unresolved aperture.
- Vehicle-wide clip apertures (N6b) are named `<root entity>/<fragment>`. A clip binds every instance's nodes by exact, case-sensitive name, as the game hashes bones. Where a name has several source skeletons, the variant is the one whose path best matches the receiving asset's path (`FSCAnimImporter::ProvenanceScore`). A node keyed by such a clip follows its aperture; an unkeyed node rides its parent. A door instance keeps its own aperture.
  - **Landing gear** (`<root>/Landing_Gear`): open is every clip whose `Landing_Gear` fragment carries `Compress`, merged by name as the importer merges clips, at its last keys and layered in order. Closed is the rest pose. That is how the prep step presents a parked ship (`ASCVehicle::RestOnLandingGear`), so it starts open.
  - **The root's own doors and panels** (`<root>/<fragment>`, for example the Golem's entry door and component panels): the root's clips carry no owner in the decomposed scene. For each fragment with an `Open` tag, open is that clip's last keys. Closed is a separate `Close` clip's last keys, or the same clip's first keys when it carries both tags (played backwards). They start closed.
- A door clip tagged both `Open` and `Close` closes at its first keys, not its last (the Golem's weapon racks).
- An empty seat rests as the seat runtime presents it (`SCSeatRuntime`): its `SeatState` fragment played to `Deploy` when its entrance's `enter.skip_state` is `SkipDeploy`, else to `Retract`. The entrances come from the seat access records, matched by port path. The clips are chosen as `ASCVehicle::PlayFragmentAt` chooses them (`motion::fragment_play`): the `SeatState` fragment only, the tag in its tags or fragment tags, a positive option weight, clips binding the seat, no aliases, and the seat's own clips when it has any. The runtime draws one option by weight from an actor-local stream, which a pack cannot reproduce, so the heaviest option is taken (ties by key). Each clip ends where its speed takes it: the last keys, or the first when played backwards.

## LIVE 4.10.2 Windows witnesses

v2 packs (WP-F2). A ship's pack holds its `vehicle` and `flight` sections; an environment's holds one section. The contact content equals N6b's; the digests change with the container. The flight sections decode to the same section lines on Windows and Arch (`viewer/verification/WP-F2.md`).

| Asset | Bytes | Pack digest | Section digests (vehicle / flight) | Hull / deck / grid triangles | Apertures with endpoints |
| --- | ---: | --- | --- | --- | ---: |
| CRUS_Starlifter_C2 | 3,080,576 | `27415aacc2be95abb6a5ff3719764f0798ce186315b1bdf2be7837226da912cf` | `96d7022e9eab838bb8698e125e7a40fc32a6793f8a17ae8498cad4c7310378e9` / `b51301d504af9fa449b73f5afbc80ae92e30951a993d542cc88666a6f682724a` | 3,950 / 60,381 / 946 | 28 of 46 |
| DRAK_Golem | 468,754 | `81f69f5adf39b2b67ad0d35be054735df0498bdbc97f59c83c13f51da7152e49` | `f1982fc147e9b3828509c8e1e0d7a156d2ad13933eb72a115da61e2a74d98c04` / `0c5c0e18785b40f815679bf4b14e5db2dd6ae9108c0d835328786b2f42bc71aa` | 7,518 / 3,294 / 12 | 10 of 11 |
| AEGS_Gladius | 4,701,703 | `a7438e5377bd847cc59b4ef51acaee217a9847d905109242bd44d1429a64908b` | `bf5ae272a7d8d610b78d0f61058cf1cccf720920d65ed1693430efc34221dc19` / `7394fe29b3df47b92a7ec8d0e3af78e526d9b4703adf4a0c4b8c903e6bb9f131` | 2,368 / 66,992 / 68 | — |
| golem_showcase environment | 5,208,756 | `70fc7b3661b7706d141e0d802ad1720253f129c96cd3b9496b4c22936fe2d49d` | `9bbe0f79eff364725905e27dc347cf3a648d4da9a3cdf67eb1835ab6f925d2f6` | 0 / 112,012 / 0 | 10 of 10 |
| c2_hangar environment | 17,058,120 | `9af03a292238e982d75c27a4acf0f7a579e53199daa9c23b5e17a65786818eff` | `78d35d0aef74143ff70263fa26116aa4438a391ee95cc39b3ff4cf287b7b0f6b` | 0 / 361,188 / 0 | 17 of 17 |
| c2_hangar merged (WP-F2 PR 1: the C2's contact-only pack, then the hangar) | 20,132,092 | `54484dc8693c8f5c12ea022012547538c736c2e7f356a77342606a752299d565` | the two above | — | — |

v1 packs (N6a, N6b), for the record:

| Asset | Bytes | Content digest | Hull / deck / grid triangles | Apertures with endpoints |
| --- | ---: | --- | --- | ---: |
| CRUS_Starlifter_C2 (N6b) | 3,073,970 | `ed09a612fabca303b8488726db55ad3cb9cdb2206f19bc2c079c605caaded2a6` | 3,950 / 60,381 / 946 | 28 of 46 |
| CRUS_Starlifter_C2 (N6a) | 2,988,089 | `30ef3b07719ee7d1e02e7063119ac9ca1e3986341ec515f20a9fe0b1ce32a2bc` | 3,950 / 60,381 / 946 | 27 of 45 |
| DRAK_Golem (N6b) | 463,287 | `1fa6aeb5029ec6ffa5aaabb5e3920b7a9481922232f8217884ad1fc9ef1c85a6` | 7,518 / 3,294 / 12 | 10 of 11 |
| golem_showcase environment | 5,208,642 | `ca1d2c09efe73bc90c1ebd8d2b10fac05a4869923b554f6649d604477fc128e2` | 0 / 112,012 / 0 | 10 of 10 |
| c2_hangar environment | 17,058,007 | `cd353faddfab8e17cf143e4a87eb080ffbebfc62d0287ce498be1913ccbb7bc0` | 0 / 361,188 / 0 | 17 of 17 |

The rear ramp stopped the closed-state capsule after 434 mm. The open-state sweep cleared the same segment. The paired hull sweep cleared the hangar while all three gear rays hit the ship elevator deck. Front, left and right travel measured 219, 204 and 204 mm. The pad-origin probe and the three gear probes start at different positions and can legitimately hit different objects.

## Scripted comparison

`uc-rules::contact` casts a fixed-orientation box using continuous separating-axis intervals. An upright capsule cast finds the minimum squared distance from its moving axis to a triangle, then brackets the first radius crossing. Faces are two-sided. Initial contact has zero travel. A two-sided ray measures support clearance and skips coplanar surfaces. Walking checks whether the starting feet-to-head axis intersects or lies inside a grid volume, then includes the root hull only when outside. Calculations use scalar f64 and pinned libm, with integer distances and normals quantized to parts per million in the report.

`uc-bot --pack` selects probes from actual pack faces, prints the start and end in millimetres, object/triangle, normal, travelled distance and blocked result, and repeats aperture probes at both endpoints. Its box half-extents are (50,50,100) mm. Its general capsule has a 50 mm radius and 100 mm half-segment. The aperture probe uses 20 and 40 mm. These are comparison inputs. `--landing` aligns the ship to each pad pose and sweeps its hull box and each target-length gear point over a two-metre descent, starting with the lowest point one metre above the pad origin. Its aggregate decision requires an upward-facing hit for every point within that stroke.

`scripts/check_determinism.ps1` checks the synthetic witnesses and compares the ordered pack identities and probe reports on both platforms alongside the existing replay corpus. For a live run in Arch, run the script first, copy the two Windows-generated files into Linux, and use the mirrored workspace with the same build flags.

```bash
cd ~/uc
export CARGO_TARGET_DIR=~/uc-target CARGO_ENCODED_RUSTFLAGS=-Ctarget-cpu=x86-64
flags=(--locked --no-default-features --target x86_64-unknown-linux-gnu)
cargo run -q "${flags[@]}" -p uc-bot -- --pack ~/c2.ucpack
cargo run -q "${flags[@]}" -p uc-bot -- --pack ~/c2_hangar.ucpack
cargo run -q "${flags[@]}" -p uc-bot -- --landing ~/c2.ucpack ~/c2_hangar.ucpack
```

The ignored `scviewer-core` integration test reads the installed archive. Run `cargo test --locked -p scviewer-core --test sim_pack -- --ignored --nocapture` on Windows. Contact frames expose the open and closed endpoints.

## Contact gate (N6b)

`scripts/contact_gate.ps1 -Scenario c2_hangar [-Environment <i>] [-ScenarioRecord <record>]` runs the gate against the packs the record names: `environments[i].pack` (default the start environment) and the pilot ship's vehicle pack (WP-F10 §5). The PIE test runs the same record (`-ScenarioRecord=`, a prep's candidate or the published record) and loads `environments[i].level`; before any probe it requires each frame's streaming level to have loaded the record's package. Each run records the environment's source, level, level digest and the pad queries covered (`environment.txt`). Its steps:
1. `uc-bot --contact-gate VEHICLE ENVIRONMENT` (`uc_conformance::gate`) builds a deterministic script from pack data alone and prints the script with the rules' outcomes as one JSON document. The script covers deck drops, along-ship and hull sweeps, every aperture with endpoints at both endpoints, the most walkable aperture's deck with a stepwise walk, pad descents with gear support decisions, pad drops and seeded random sweeps.
2. The script runs on Windows and in Arch, and the two outputs must be byte-identical. A pack with one flipped byte must be rejected on both.
3. `UnrealCitizen.Contact.Gate` runs the same queries through Unreal collision in one PIE client of the prepared scenario (`-Scenario=<name> -UCContactRules=… -UCContactOut=…`). The doors are played to each query group's endpoints through the game's door path.
4. `uc-bot --contact-compare VEHICLE ENVIRONMENT RULES UNREAL` applies the tolerances registered in `viewer/verification/WP-N6.md`.

Pack millimetres map to the frame actor's local centimetres. Unreal queries the primitives that block `ECC_Pawn` in the frame's actor tree. Rider pawns and other vehicles are excluded, and part actors attached to the frame are included. `SCHullCollision` primitives form the hull set.

**Coverage.** Unreal reports, per query group, the apertures whose state it cannot establish. These are:
- apertures with no door and no clip of their own;
- doors that did not play;
- doors still mismatched after the retries;
- doors whose driving clip layer has not stopped at its end;
- a clip aperture wanted closed. A clip aperture is only ever checked as presented, never posed.

Unreal also reports the collision boxes of its doors that have no pack aperture. Queries meeting any of these are counted *uncovered*, itemized, and kept out of the comparison.

The outcomes carry the run id and the script's pack digests. The comparison refuses outcomes for another script. `contact_gate.ps1` requires a fresh output directory and a successful editor run.

**Boundary witnesses.** A discrete difference counts as a boundary case only if one perturbation within 2 mm (shape grown or shrunk, end moved, probe moved across) makes the rules' first contact match Unreal's:
- no contact, where Unreal missed;
- otherwise Unreal's contact: the object at Unreal's contact point, the separation within 2 mm plus the perturbation's own 2 mm, and the normal within its limit.

The report prints each witness.
