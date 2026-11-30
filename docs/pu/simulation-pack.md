# Simulation pack v1

A pack describes one vehicle or one environment in its own X-forward, Y-right, Z-up frame. The Rust writer bakes the decomposed package's mesh and instance transforms into that frame. Queries need neither the archive nor Unreal.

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

The writer accepts the existing global `--p4k`, `--cache` and `--no-cache` options. Output must be a file under `./out/` or the selected cache. Publication replaces the destination after the complete pack has been encoded and written.

## From the prep step (N6b)

`UnrealCitizenEditor -run=SCPrepare -Scenario=<name>` writes the vehicle's and the environment's packs after their levels. It runs this writer through `cargo run --locked -q -p scviewer-cli --bin scviewer -- sim-pack <source> out/sim-packs/<level>.ucpack` from the repository root. With `-SimPackCli=<scviewer.exe>`, it runs a built CLI instead. It then checks the file's trailer against the digest the writer printed, using UE's `FBlake3` (`FUCPrepared::SimPackDigest`). Finally it moves the pack beside the level's `.umap` as `<level>.ucpack` (`FUCPrepared::SimPackFile`, under the gitignored `Content/SC`). The scenario record `Content/SCPrepared/<name>.json` carries `vehicle_pack_digest` and `environment_pack_digest`. Each prep run writes the packs again: the writer's entity export is not cached, and the same archive and writer give the same digest. The codec exists only in Rust; C++ reads only the magic and the trailer.

## Wire contract

The first eight bytes are `55 43 50 41 43 4b 00 01`. The last 32 bytes are BLAKE3 over all preceding bytes, including the version. The payload between them uses the v1 `uc-pack` schema and fixed-width, little-endian bincode 1 encoding. Structures concatenate their fields in declaration order. Integers have their declared width, enum discriminants use u32, an option uses a one-byte 0/1 tag, and strings and sequences begin with a u64 byte or element count. Strings are UTF-8. Each triangle holds three points, each point three i32 millimetre coordinates. The loader verifies the version, checksum, complete payload and references. Format changes require a new version.

The payload contains the frame name, ordered collision objects, apertures, poses and support points. Object and triangle ordinals break simultaneous-hit ties. An object records its source instance, node and physics part, its layer, its closed or static triangles and, where available, the aperture index and open triangles. The hull's enclosing axis-aligned sweep box is derived from its quantized vertices. Pose translations use millimetres and basis columns use signed parts per million. A moving pose includes both endpoints and its controlling aperture. The top-level pose is the local frame origin.

The v2 session ABI appends `create_with_pack` and advertises `UC_CAP_PACK`. Supply the pack bytes and set `UcConfig.pack_digest` to the independently configured content digest. Creation checks that digest and the rules identity and owns the decoded content for the life of the session. Existing toy sessions still use `create`. Checkpoints carry the configured content identity.

## Contact sources

- Root vehicle CryPhysics shapes supply hull contact. Child items and interior placements supply the deck layer, which includes walls, stairs, equipment and moving surfaces. The writer traverses GLB scene nodes, resolves loadout parents and helper frames, and applies container transforms. SOC bone attachments and landing areas can ride animated elevator frames.
- The exporter has already classified CryPhysics shapes. Interaction, tires-only, grid-volume and no-surface shapes, SDFs and damage records are excluded from pawn obstacles. All physics part indices are eligible. Assets with no physics records use the instanced render triangles as P3's fallback, tagged `#render`. The separate root physics-grid proxy supplies closed membership volumes. The primitive tessellation uses P3's 16 radial segments and four rings per hemisphere.
- DataCore's landing system supplies each spring attachment, offset, orientation and target length. The support point represents its target-length endpoint in the authored helper frame. Spring compression under load is a separate simulation decision. Seat poses use the seat attachment bone. Pads come from the placed `LandingArea` SOC records of the source hierarchy, including their instance dimensions when exported by the game.
- Doors and ramps use authored transition or open/close tags, clip ownership and node channels. The pack bakes first/last open keys for a reversible transition, or the final states of separate open and close clips. Frame and seat attachment helpers inherit their controlling aperture. A nested independently driven door uses its parent's initial pose. A missing open endpoint leaves rest collision in use and the probe reports an unresolved aperture.
- The landing gear is one more aperture (N6b), `<frame>/landing_gear`, when the root animations hold a `Landing_Gear` fragment with a `Deploy` tag. Closed is that reversible clip's first keys (retracted). Open is its last keys with the `Compress` clip's last keys layered over them. That is how the prep step presents a parked ship (`ASCVehicle::RestOnLandingGear`), so the aperture starts open. A vehicle-wide clip binds every instance's nodes by name: bones by exact (case-sensitive) name, as the game hashes them. Where a name has several source skeletons, the variant is the one whose path best matches the receiving asset's path (`FSCAnimImporter::ProvenanceScore`). A door instance keeps its own aperture.

## LIVE 4.10.2 Windows witnesses

| Asset | Bytes | Content digest | Hull / deck / grid triangles | Apertures with endpoints |
| --- | ---: | --- | --- | ---: |
| CRUS_Starlifter_C2 (N6b, with the landing gear) | 5,214,703 | `60066d30b3f8d4accaaaada0dfc5b56d27523627bcacb04bc25b3da93aa25962` | 3,950 / 60,381 / 946 | 28 of 46 |
| CRUS_Starlifter_C2 (N6a) | 2,988,089 | `30ef3b07719ee7d1e02e7063119ac9ca1e3986341ec515f20a9fe0b1ce32a2bc` | 3,950 / 60,381 / 946 | 27 of 45 |
| DRAK_Golem (N6b) | 798,150 | `b0b81c764e15cb50051b0cd459be458e913a9ab357b7f5323bf36b85acaebcc7` | 7,518 / 3,294 / 12 | 4 of 4 |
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

The ignored `scviewer-core` integration test reads the installed archive. Run `cargo test --locked -p scviewer-core --test sim_pack -- --ignored --nocapture` on Windows. V1 exposes the open and closed endpoints.

## Contact gate (N6b)

`scripts/contact_gate.ps1 -Scenario c2_hangar` runs the gate against the prep-written packs. Its steps:
1. `uc-bot --contact-gate VEHICLE ENVIRONMENT` (`uc_conformance::gate`) builds a deterministic script from pack data alone and prints the script with the rules' outcomes as one JSON document. The script covers deck drops, along-ship and hull sweeps, every aperture with endpoints at both endpoints, the most walkable aperture's deck with a stepwise walk, pad descents with gear support decisions, pad drops and seeded random sweeps.
2. The script runs on Windows and in Arch, and the two outputs must be byte-identical. A pack with one flipped byte must be rejected on both.
3. `UnrealCitizen.Contact.Gate` runs the same queries through Unreal collision in one PIE client of the prepared scenario (`-Scenario=<name> -UCContactRules=… -UCContactOut=…`). The doors are played to each query group's endpoints through the game's door path.
4. `uc-bot --contact-compare VEHICLE ENVIRONMENT RULES UNREAL` applies the tolerances registered in `viewer/verification/WP-N6.md`.

Pack millimetres map to the frame actor's local centimetres. Unreal queries the primitives that block `ECC_Pawn` in the frame's actor tree. Rider pawns and other vehicles are excluded, and part actors attached to the frame are included. `SCHullCollision` primitives form the hull set.
