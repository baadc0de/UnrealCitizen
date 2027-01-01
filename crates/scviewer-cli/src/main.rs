//! Thin verification CLI for the UI-independent viewer core.
mod kit;
mod member;
mod valley;
use anyhow::{Context, Result, bail, ensure};
use clap::{Args, Parser, Subcommand, ValueEnum};
use scviewer_core::{DecomposedOptions, GlbOptions, Materials, Session};
use std::{path::PathBuf, time::Instant};

#[derive(Parser)]
#[command(version, about)]
struct Cli {
    #[arg(long, global = true)]
    p4k: Option<PathBuf>,
    #[arg(long, global = true, default_value = "./cache/")]
    cache: PathBuf,
    #[arg(long, global = true)]
    no_cache: bool,
    #[command(subcommand)]
    command: Command,
}
#[derive(Subcommand)]
enum Command {
    /// Bake a generated valley from a climate kit without opening the archive.
    Valley {
        #[arg(long)]
        kit: PathBuf,
        #[arg(long)]
        key: PathBuf,
        #[arg(long)]
        id: String,
        out: PathBuf,
    },
    Player {
        #[command(subcommand)]
        command: PlayerCommand,
    },
    Lights {
        entity: String,
    },
    Clips {
        entity: String,
    },
    /// One DataCore record as JSON: `Type.Name`, a bare record name or a GUID.
    Record {
        name_or_guid: String,
    },
    /// A DataCore struct's declared fields (one line each: name, declared type), or with `--enum` an enumeration's
    /// values.
    Schema {
        name: String,
        #[arg(long = "enum")]
        enumeration: bool,
    },
    /// An archive file as text XML (binary CryXML converted): `Data/Libs/Particles/Gadgets/tractor_beam.xml`.
    P4kXml {
        path: String,
    },
    /// Inspect a file in Data.p4k or a member of a nested ZIP/SOCpak.
    P4kMember(member::Options),
    /// Print a native unsigned 16-bit elevation window as CSV around a body-frame position.
    PlanetGrid(member::Grid),
    /// Export plant, rock and ground assets for a climate point (--key) or a whole body (--body).
    Kit(kit::Options),
    /// A particle effect with its emitters as JSON: `<GUID>|<library>.<effect>` (GUID optional).
    Effect {
        reference: String,
    },
    /// A MaterialEffects FXLib entry as JSON: `<FXLib>:<effect>`, e.g. `sc_ships_surface_impacts:Metal_Small`.
    MaterialEffect {
        library_and_effect: String,
    },
    /// The viewer's pick lists (environments, vehicles) as JSON, chosen from game data (WP-O1-3)
    Catalog,
    Search {
        q: String,
        #[arg(long, default_value_t = 20)]
        limit: usize,
    },
    Glb {
        entity: String,
        out: PathBuf,
        #[command(flatten)]
        opts: Options,
    },
    Decomposed {
        entity: String,
        out_root: PathBuf,
        #[command(flatten)]
        opts: Options,
    },
    DecomposedTar {
        entity: String,
        out: PathBuf,
        #[command(flatten)]
        opts: Options,
    },
    /// A game environment (object container, e.g. a hangar `.socpak` path) as a decomposed package tar, through
    /// the same cached export the viewer uses.
    EnvironmentTar {
        socpak: String,
        out: PathBuf,
        #[command(flatten)]
        opts: Options,
    },
    /// Build a canonical simulation pack (v2) from a vehicle record (its vehicle, flight, quantum and interior sections)
    /// or an environment SOCpak (its environment and interior sections).
    SimPack {
        source: String,
        out: PathBuf,
    },
    /// Build the actor pack (WP-F8 §3.5): the `actor` section of an entity class (`Player`).
    ActorPack {
        class: String,
        out: PathBuf,
    },
    /// Build the route's `world` section (WP-F3) from a route file (`game/Config/World/phase1-route.json`).
    WorldPack {
        #[arg(long)]
        route: PathBuf,
        /// Also write each route terrain body's elevation map as a `terrain` section (WP-F3 PR 2).
        #[arg(long)]
        terrain: bool,
        out: PathBuf,
    },
    /// An environment's authored pads (WP-F10 §6 step 7): every LandingArea in every SOC of every mount of the
    /// socpak's own hierarchy, one line `<mount> <guid> <attached 0|1> [local=<t_um>;<quat> [mount=<t_um>;<quat>]]`
    /// (a fixed pad's own pose in its mount's frame, and the mount's placement where the hierarchy gives it); with
    /// `--pack`, the environment pack checked against them (`FAIL` lines, exit 1; a fixed pad whose mount placement is
    /// not given is not witnessed, a failure). A fixed pad's line ends with `floor_drop_mm=<mm|none>`, the authored
    /// floor under it (owner decision 2026-12-01, `scviewer_core::pad_floor`), followed by one `floor <pad> drop_mm=…
    /// named=<0|1> rule=… origin_um=… geometry=… id=…` line per candidate placement. With `--floor-witness`, the
    /// contact gate's PIE floor traces judged against those floors (`floor-witness …` lines, `FAIL` lines, exit 1).
    /// Last line `pads=<n> archive=<build>`.
    PadSet {
        socpak: String,
        /// The environment pack to check (exactly one Pad pose per authored pad, fixed pads at their authored pose).
        #[arg(long)]
        pack: Option<PathBuf>,
        /// The contact gate's Unreal outcomes (`pad_floor`): each fixed pad's trace must hit the named authored floor
        /// within 2 cm of `pad plane − floor_drop`.
        #[arg(long)]
        floor_witness: Option<PathBuf>,
    },
    /// WP-F8 §8 (note i29): the prepared start of a `Seat` pose (its full pose id) on a vehicle pack for an actor pack,
    /// archive-free. Every start resolves the seat exactly and requires its exit route (its `interior` seat row); a
    /// standing start (`--mode standing`) or a seated start's `--exit-witness` also derives the exit end on the vehicle's
    /// own deck (the initial support query, the first tick executed, the facing). Last line `player_start seat=<id>
    /// mode=<seated|standing> pose=<n>`, followed for a derived exit by ` feet_mm=<x>,<y>,<z> facing_udeg=<n>
    /// support=<object>,<endpoint>,<triangle>`; a refusal names the seat and exits 1.
    ScenarioStart {
        #[arg(long)]
        vehicle: PathBuf,
        #[arg(long)]
        actor: PathBuf,
        #[arg(long)]
        seat: String,
        /// `seated` (the default: the player starts in the seat) or `standing` (a walker at its exit end).
        #[arg(long, default_value = "seated")]
        mode: String,
        /// A seated start whose exit is derived on the vehicle's own deck as a witness.
        #[arg(long)]
        exit_witness: bool,
    },
    /// Check a prepared scenario record's packs (WP-F10 §4), archive-free: one line per failure, exit 1 on any.
    ScenarioVerify {
        /// The scenario id the record must be for.
        #[arg(long)]
        scenario: String,
        /// The record (`Content/SCPrepared/<id>.json` or its candidate).
        #[arg(long)]
        record: PathBuf,
        /// The game's `Content/` directory pack paths are relative to (default: the record's grandparent).
        #[arg(long)]
        content: Option<PathBuf>,
        /// The `name` of the route file the definition's `world` names (the caller reads it from that file): required
        /// for a record with a world, whose section id must equal it exactly.
        #[arg(long)]
        route_name: Option<String>,
        /// The route file itself (WP-F10 PR 2): its `terrain` list is the set of terrain sections the world pack must
        /// hold when the record's definition has `terrain_mesh` (its `name` must equal `--route-name`).
        #[arg(long)]
        route: Option<PathBuf>,
        /// The configured actor class (`[UnrealCitizen.Prepare] ActorClass`): the record's actor section id must equal it
        /// (WP-F8 §3.5; the prep step's deep check passes it).
        #[arg(long)]
        actor_class: Option<String>,
    },
    /// The Hurston surface mesh (WP-F10 §7), archive-free: the elevation map of the body above `--frame` (a structured
    /// path below the system root, JSON as in the scenario definition), `(2n+1)²` vertices around the frame origin's
    /// texel, in the frame's coordinates, written as binary glTF. Last line `<out> <bytes> bytes <blake3 of the glb>
    /// vertices=<n> triangles=<n> bundle=<the pack's digest>`. `--basis-witness` writes the three-marker basis witness
    /// (pack +X, +Y, +Z at 1 m) with the same writer instead.
    TerrainMesh {
        #[arg(long, required_unless_present = "basis_witness")]
        pack: Option<PathBuf>,
        #[arg(long, required_unless_present = "basis_witness")]
        frame: Option<String>,
        #[arg(long, required_unless_present = "basis_witness")]
        texels: Option<u32>,
        #[arg(long, conflicts_with_all = ["pack", "frame", "texels"])]
        basis_witness: bool,
        out: PathBuf,
    },
    /// The world link between two frames of a pack's world section (WP-F10 §7's editor check), archive-free:
    /// `p_from = t + R p_to` composed by the terrain mesh's library, one JSON line (`translation_um`, `rotation` rows,
    /// `quaternion_xyzw`). `--from` must be an ancestor of `--to`; both structured paths below the system root.
    WorldLink {
        #[arg(long)]
        pack: PathBuf,
        #[arg(long)]
        from: String,
        #[arg(long)]
        to: String,
    },
    /// BLAKE3 of files, one line `<lowercase hex> <path>` each (archive-free; WP-F10's writer identity).
    Digest {
        #[arg(required = true)]
        files: Vec<PathBuf>,
    },
    /// Print one part of a pack as JSON, archive-free (WP-F10's acceptance witnesses read it): `world`, the world
    /// section as decoded; `pads`, the environment section's id and its `Pad` poses (id, initial transform: origin in
    /// pack millimetres, axes in parts per million).
    PackJson {
        pack: PathBuf,
        #[arg(long, value_parser = ["world", "pads"])]
        part: String,
    },
    /// Concatenate simulation packs into one, in argument order; the same (kind, id) twice is refused.
    SimPackMerge {
        out: PathBuf,
        #[arg(required = true)]
        inputs: Vec<PathBuf>,
    },
    Validate {
        dir: PathBuf,
    },
    Ls {
        dir: String,
    },
}
#[derive(Subcommand)]
enum PlayerCommand {
    Export {
        out: PathBuf,
        #[arg(long, default_value = "male", value_parser = ["male", "female"])]
        gender: String,
        #[arg(long)]
        loadout: Option<String>,
        /// Keep only these loadout weapons (entity class names; repeat or comma-separate). Default: every weapon.
        #[arg(long = "weapon", value_delimiter = ',')]
        weapons: Vec<String>,
        /// Put each kept weapon's default attachments (e.g. magazines) into the wearer's empty ports.
        #[arg(long)]
        spare_attachments: bool,
        /// Include translated material shader graphs in the kit.
        #[arg(long)]
        shader_graphs: bool,
    },
    Loadouts {
        #[arg(long, default_value = "male", value_parser = ["male", "female"])]
        gender: String,
    },
    Clips {
        out: PathBuf,
        #[arg(long, default_value = "male", value_parser = ["male", "female"])]
        gender: String,
        #[arg(required = true)]
        clips: Vec<String>,
    },
}
#[derive(Clone, Copy, ValueEnum)]
enum MaterialArg {
    Textures,
    Colors,
    None,
}
#[derive(Args)]
struct Options {
    /// Include translated material shader graphs in a decomposed export.
    #[arg(long)]
    shader_graphs: bool,
    #[arg(long, default_value_t = GlbOptions::default().lod)]
    lod: u32,
    #[arg(long, default_value_t = GlbOptions::default().mip)]
    mip: u32,
    #[arg(long, value_enum, default_value = "textures")]
    materials: MaterialArg,
    #[arg(long)]
    no_attachments: bool,
    #[arg(long)]
    no_interior: bool,
    #[arg(long)]
    no_lights: bool,
    #[arg(long)]
    no_animations: bool,
    #[arg(long)]
    shields: bool,
    #[arg(long, action = clap::ArgAction::Set)]
    apply_default_pose: Option<bool>,
    /// Bake the default animation's final pose into the bundled GLB.
    #[arg(long, conflicts_with = "apply_default_pose")]
    default_pose: bool,
    /// Ordered default-pose tag candidates; repeat to override upstream defaults.
    #[arg(long = "default-animation-tag")]
    default_animation_tags: Vec<String>,
}
impl Options {
    fn options(&self, decomposed: bool) -> GlbOptions {
        GlbOptions {
            shader_graphs: self.shader_graphs,
            lod: self.lod,
            mip: self.mip,
            materials: match self.materials {
                MaterialArg::Textures => Materials::Textures,
                MaterialArg::Colors => Materials::Colors,
                MaterialArg::None => Materials::None,
            },
            attachments: !self.no_attachments,
            interior: !self.no_interior,
            lights: !self.no_lights,
            shields: self.shields,
            include_animations: !self.no_animations,
            apply_default_pose: self.default_pose || self.apply_default_pose.unwrap_or(!decomposed),
            default_animation_tags: if self.default_animation_tags.is_empty() {
                GlbOptions::default().default_animation_tags
            } else {
                self.default_animation_tags.clone()
            },
        }
    }
}
pub(crate) fn main() -> Result<()> {
    let started = Instant::now();
    let cli = Cli::parse();
    if let Command::P4kMember(options) = &cli.command {
        return options.run(cli.p4k.as_deref());
    }
    if let Command::PlanetGrid(grid) = &cli.command {
        return grid.run(cli.p4k.as_deref());
    }
    if let Command::SimPackMerge { out, inputs } = &cli.command {
        // No archive: the inputs are packs the writer already produced.
        use scviewer_core::sim_pack::{self, uc_pack::Bundle};
        let destination = sim_pack::destination(out, &cli.cache)?;
        let parts = inputs
            .iter()
            .map(|p| {
                let bytes = std::fs::read(p).with_context(|| format!("reading {}", p.display()))?;
                Ok(Bundle::decode(&bytes).with_context(|| p.display().to_string())?.0)
            })
            .collect::<Result<Vec<_>>>()?;
        let pack = Bundle::merge(parts)?;
        // The rules' cross-section checks (WP-F3 §6): a world section's environments and landing pads must resolve.
        scviewer_core::world_pack::check_bundle(&pack)?;
        let (digest, size) = sim_pack::publish(&destination, &cli.cache, &pack)?;
        println!("{}", pack.summary()?);
        println!("{} {size} bytes {digest} sections={}", destination.display(), pack.sections.len());
        return Ok(());
    }
    if let Command::PackJson { pack, part } = &cli.command {
        use scviewer_core::sim_pack::uc_pack::{Body, Bundle, PoseKind};
        let bytes = std::fs::read(pack).with_context(|| format!("reading {}", pack.display()))?;
        let (bundle, digest) = Bundle::decode(&bytes).with_context(|| pack.display().to_string())?;
        let value = match part.as_str() {
            "world" => {
                let worlds: Vec<_> = bundle.sections.iter().filter_map(|s| if let Body::World(w) = &s.body { Some((s, w)) } else { None }).collect();
                let [(section, world)] = worlds.as_slice() else { bail!("{}: {} world sections, not one", pack.display(), worlds.len()) };
                serde_json::json!({ "digest": digest.to_hex().as_str(), "id": section.id, "world": world })
            }
            _ => {
                let envs: Vec<_> = bundle.sections.iter().filter(|s| matches!(s.body, Body::Environment(_))).collect();
                let [section] = envs.as_slice() else { bail!("{}: {} environment sections, not one", pack.display(), envs.len()) };
                let contact = section.body.contact().expect("an environment section is a contact pack");
                let pads: Vec<_> = contact.poses.iter().filter(|p| p.kind == PoseKind::Pad).map(|p| serde_json::json!({ "id": p.id, "initial": p.initial })).collect();
                serde_json::json!({ "digest": digest.to_hex().as_str(), "id": section.id, "pads": pads })
            }
        };
        println!("{}", serde_json::to_string(&value)?);
        return Ok(());
    }
    if let Command::TerrainMesh { pack, frame, texels, basis_witness, out } = &cli.command {
        // No archive: the bundle's world and terrain sections.
        use scviewer_core::sim_pack::uc_pack::Bundle;
        use scviewer_core::terrain_mesh as tm;
        let (bytes, detail) = if *basis_witness {
            (tm::basis_witness()?, "basis_witness=1".to_owned())
        } else {
            let (pack, frame, texels) = (pack.as_ref().unwrap(), frame.as_deref().unwrap(), texels.unwrap());
            let input = std::fs::read(pack).with_context(|| format!("reading {}", pack.display()))?;
            let (bundle, digest) = Bundle::decode(&input).with_context(|| pack.display().to_string())?;
            let path = tm::parse_frame(frame)?;
            let patch = tm::patch(&bundle, &path, texels)?;
            let i = &patch.info;
            let [x, y, z] = i.centre_vertex_m;
            let [ox, oy, oz] = i.frame_origin_body_m;
            println!(
                "terrain body={} size={}x{} radius_um={} texels={} centre={},{} sample={} height_um={} centre_vertex_m={x:.6},{y:.6},{z:.6} centre_distance_m={:.6} frame_origin_body_m={ox:.6},{oy:.6},{oz:.6}",
                i.body_id, i.width, i.height, i.radius_um, i.texels, i.centre.0, i.centre.1, i.centre_sample, i.centre_height_um,
                i.centre_distance_m
            );
            (
                tm::glb(&patch)?,
                format!("vertices={} triangles={} bundle={}", patch.positions_m.len(), patch.triangles.len(), digest.to_hex()),
            )
        };
        if let Some(parent) = out.parent().filter(|p| !p.as_os_str().is_empty()) {
            std::fs::create_dir_all(parent)?;
        }
        // Published whole: written beside the destination, then moved over it.
        let partial = out.with_extension("glb.partial");
        std::fs::write(&partial, &bytes).with_context(|| format!("writing {}", partial.display()))?;
        std::fs::rename(&partial, out).with_context(|| format!("moving {} to {}", partial.display(), out.display()))?;
        println!("{} {} bytes {} {detail}", out.display(), bytes.len(), blake3::hash(&bytes).to_hex());
        return Ok(());
    }
    if let Command::WorldLink { pack, from, to } = &cli.command {
        use scviewer_core::sim_pack::uc_pack::Bundle;
        use scviewer_core::terrain_mesh as tm;
        let input = std::fs::read(pack).with_context(|| format!("reading {}", pack.display()))?;
        let (bundle, digest) = Bundle::decode(&input).with_context(|| pack.display().to_string())?;
        let world = tm::world_of(&bundle)?;
        let (a, b) = (tm::frame_index(world, &tm::parse_frame(from)?)?, tm::frame_index(world, &tm::parse_frame(to)?)?);
        let l = tm::link(world, a, b)?;
        println!(
            "{}",
            serde_json::json!({ "bundle": digest.to_hex().as_str(), "from": a, "to": b, "translation_um": l.t_um, "rotation": l.r, "quaternion_xyzw": l.quaternion() })
        );
        return Ok(());
    }
    if let Command::Valley { kit, key, id, out } = &cli.command {
        return valley::write(kit, key, id, out, &cli.cache);
    }
    if let Command::Digest { files } = &cli.command {
        for f in files {
            let bytes = std::fs::read(f).with_context(|| format!("reading {}", f.display()))?;
            println!("{} {}", blake3::hash(&bytes).to_hex(), f.display());
        }
        return Ok(());
    }
    if let Command::ScenarioStart { vehicle, actor, seat, mode, exit_witness } = &cli.command {
        let read = |p: &std::path::Path| -> Result<scviewer_core::sim_pack::uc_pack::Bundle> {
            let bytes = std::fs::read(p).with_context(|| format!("reading {}", p.display()))?;
            Ok(scviewer_core::sim_pack::uc_pack::Bundle::decode(&bytes).with_context(|| format!("decoding {}", p.display()))?.0)
        };
        let standing = match mode.as_str() {
            "seated" => false,
            "standing" => true,
            other => anyhow::bail!("--mode {other:?} is neither seated nor standing"),
        };
        anyhow::ensure!(!(standing && *exit_witness), "--exit-witness applies to a seated start (a standing start derives its exit)");
        let (vehicle, actor) = (read(vehicle)?, read(actor)?);
        let pose = scviewer_core::scenario_verify::seated_start(&vehicle, &actor, seat)?;
        let mut line = format!("player_start seat={seat} mode={mode} pose={pose}");
        if standing || *exit_witness {
            let s = scviewer_core::scenario_verify::prepared_start(&vehicle, &actor, seat)?;
            line += &format!(
                " feet_mm={},{},{} facing_udeg={} support={},{},{}",
                s.feet_mm[0], s.feet_mm[1], s.feet_mm[2], s.facing_udeg, s.support[0], s.support[1], s.support[2]
            );
        }
        println!("{line}");
        return Ok(());
    }
    if let Command::ScenarioVerify { scenario, record, content, route_name, route, actor_class } = &cli.command {
        // No archive: the record and the packs it names.
        let text = std::fs::read_to_string(record).with_context(|| format!("reading {}", record.display()))?;
        let parsed: scviewer_core::scenario_verify::Record =
            serde_json::from_str(&text).with_context(|| format!("parsing {}", record.display()))?;
        let content = match content {
            Some(c) => c.clone(),
            None => record
                .parent()
                .and_then(std::path::Path::parent)
                .map(std::path::Path::to_path_buf)
                .context("the record has no Content/ grandparent; pass --content")?,
        };
        // The route file's terrain list (PR 2); its name must be the one given.
        let route = match route {
            Some(file) => {
                let text = std::fs::read_to_string(file).with_context(|| format!("reading {}", file.display()))?;
                let parsed = scviewer_core::world_pack::Route::parse(&text)?;
                ensure!(
                    route_name.as_deref() == Some(parsed.name.as_str()),
                    "--route {} is named {:?}, --route-name says {:?}",
                    file.display(),
                    parsed.name,
                    route_name
                );
                Some(parsed)
            }
            None => None,
        };
        let mut failures = scviewer_core::scenario_verify::verify_with_terrain(
            scenario,
            route_name.as_deref(),
            route.as_ref().map(|r| r.terrain.as_slice()),
            &parsed,
            &content,
        );
        if let Some(class) = actor_class {
            failures.extend(scviewer_core::scenario_verify::actor_class_failures(&parsed, &content, class));
        }
        for f in &failures {
            println!("FAIL {f}");
        }
        ensure!(failures.is_empty(), "{} pack check(s) failed for scenario {scenario}", failures.len());
        println!("OK scenario={scenario} environments={} vehicles={} bundle={}", parsed.environments.len(), parsed.vehicles.len(), parsed.bundle.is_some());
        return Ok(());
    }
    if let Command::Validate { dir } = &cli.command {
        let report = scviewer_core::validate_decomposed_export(dir)?;
        println!("{report:#?}");
        ensure!(report.is_valid, "decomposed validation failed");
        return Ok(());
    }
    let session = Session::open(
        cli.p4k.as_deref(),
        if cli.no_cache { None } else { Some(&cli.cache) },
    )?;
    match cli.command {
        Command::Player { command } => match command {
            PlayerCommand::Export { out, gender, loadout, weapons, spare_attachments, shader_graphs } => write(
                &out,
                &session.export_player_with_shader_graphs(
                    &scviewer_core::PlayerRequest {
                        gender,
                        loadout,
                        weapons: (!weapons.is_empty()).then_some(weapons),
                        spare_attachments,
                    },
                    shader_graphs,
                    None,
                )?,
            )?,
            PlayerCommand::Loadouts { gender } => println!(
                "{}",
                serde_json::to_string_pretty(&session.player_loadouts(&gender)?)?
            ),
            PlayerCommand::Clips { out, gender, clips } => write(
                &out,
                &session.export_player_clips(&scviewer_core::PlayerClipsRequest { gender, clips }, None)?,
            )?,
        },
        Command::Lights { entity } => {
            let entity = resolve_entity(&session, &entity)?;
            let catalogue = session.lights(&entity)?;
            eprintln!(
                "{}: {} lights, {} MultiLight ports",
                catalogue.entity,
                catalogue.lights.len(),
                catalogue.ports.len()
            );
            println!("{}", serde_json::to_string_pretty(&catalogue)?);
        }
        Command::Clips { entity } => {
            let entity = resolve_entity(&session, &entity)?;
            let call_started = Instant::now();
            let catalogue = session.clip_catalogue(&entity)?;
            eprintln!(
                "{}: {} clips, {} skeletons; catalogue {:.3} ms",
                catalogue.entity,
                catalogue.clips.len(),
                catalogue.skeletons.len(),
                call_started.elapsed().as_secs_f64() * 1000.0
            );
            println!("{}", serde_json::to_string_pretty(&catalogue)?);
        }
        Command::Record { name_or_guid } => {
            println!("{}", serde_json::to_string_pretty(&session.datacore_record(&name_or_guid)?)?);
        }
        Command::Schema { name, enumeration } => {
            if enumeration {
                for v in session.datacore_enum(&name)? {
                    println!("{v}");
                }
            } else {
                for f in session.datacore_schema(&name)? {
                    println!("{} {}", f.name, f.ty);
                }
            }
        }
        Command::P4kXml { path } => print!("{}", session.p4k_read_xml(&path)?),
        Command::Kit(options) => return kit::run(&session, options),
        Command::P4kMember(_) | Command::PlanetGrid(_) => unreachable!("archive-only command handled before session creation"),
        Command::Effect { reference } => {
            println!("{}", serde_json::to_string_pretty(&session.particle_effect(&reference)?)?);
        }
        Command::MaterialEffect { library_and_effect } => {
            println!("{}", serde_json::to_string_pretty(&session.material_effect(&library_and_effect)?)?);
        }
        Command::Catalog => {
            println!("{}", serde_json::to_string_pretty(&session.viewer_catalog()?)?);
        }
        Command::Search { q, limit } => {
            for hit in session.search_entities(&q, limit) {
                println!(
                    "{}\t{}\t{}\t{}",
                    hit.name,
                    hit.guid,
                    hit.category,
                    hit.display_name.as_deref().unwrap_or("")
                );
            }
        }
        Command::Ls { dir } => {
            for entry in session.list_dir(&dir) {
                println!(
                    "{}\t{}\t{}",
                    if entry.is_dir { "dir" } else { "file" },
                    entry.size,
                    entry.path
                );
            }
        }
        Command::Glb { entity, out, opts } => write(
            &out,
            &session.export_entity_glb(
                &resolve_entity(&session, &entity)?,
                &opts.options(false),
                None,
            )?,
        )?,
        Command::Decomposed {
            entity,
            out_root,
            opts,
        } => {
            let result = session.export_entity_decomposed(
                &resolve_entity(&session, &entity)?,
                &out_root,
                &DecomposedOptions {
                    geometry: opts.options(true),
                },
                None,
            )?;
            println!(
                "{} files written to {}",
                result.files.len(),
                out_root.display()
            );
        }
        Command::DecomposedTar { entity, out, opts } => write(
            &out,
            &session.export_entity_decomposed_mem(
                &resolve_entity(&session, &entity)?,
                &DecomposedOptions {
                    geometry: opts.options(true),
                },
                None,
            )?,
        )?,
        Command::EnvironmentTar { socpak, out, opts } => write(
            &out,
            &session
                .export_environment_decomposed_mem_cached(
                    &socpak,
                    &DecomposedOptions {
                        geometry: opts.options(true),
                    },
                    None,
                )?
                .value,
        )?,
        Command::SimPack { source, out } => {
            use scviewer_core::sim_pack::{
                self,
                uc_pack::{Body, interior::Owner},
            };

            let destination = sim_pack::destination(&out, &cli.cache)?;
            let (pack, omitted_seats) = sim_pack::export_pack_with_notices(&session, &source)?;
            let (digest, size) = sim_pack::publish(&destination, &cli.cache, &pack)?;
            println!("{}", pack.summary()?);
            for notice in omitted_seats {
                println!("{notice}");
            }
            if pack.sections.iter().any(|section| {
                matches!(&section.body, Body::Interior(interior)
                    if interior.owner() == Some(Owner::Vehicle) && interior.seats.is_empty())
            }) {
                println!("{source}: no usable seats in simulation pack");
            }
            // Prep reads the digest and archive build from the last line (WP-F10 §3).
            println!(
                "{} {size} bytes {digest} sections={} archive={}",
                destination.display(),
                pack.sections.len(),
                session.build_id()
            );
        }
        Command::ActorPack { class, out } => {
            let destination = scviewer_core::sim_pack::destination(&out, &cli.cache)?;
            let pack = scviewer_core::actor_data::export_pack(&session, &class)?;
            let (digest, size) = scviewer_core::sim_pack::publish(&destination, &cli.cache, &pack)?;
            // As sim-pack: the summary, then "<path> <bytes> bytes <digest> sections=<n> archive=<build>" last.
            println!("{}", pack.summary()?);
            println!(
                "{} {size} bytes {digest} sections={} archive={}",
                destination.display(),
                pack.sections.len(),
                session.build_id()
            );
        }
        Command::WorldPack { route, terrain, out } => {
            let destination = scviewer_core::sim_pack::destination(&out, &cli.cache)?;
            let bytes = std::fs::read(&route).with_context(|| format!("reading {}", route.display()))?;
            // The exact route bytes this run parsed (WP-F10 §4): prep compares it with the file it asked for.
            let route_digest = blake3::hash(&bytes);
            let text = String::from_utf8(bytes).with_context(|| format!("{} is not UTF-8", route.display()))?;
            let route = scviewer_core::world_pack::Route::parse(&text)?;
            let pack = scviewer_core::world_pack::export_world(&session, &route, terrain)?;
            let (digest, size) = scviewer_core::sim_pack::publish(&destination, &cli.cache, &pack)?;
            // As sim-pack, with the route's digest: "<path> <bytes> bytes <digest> sections=<n> archive=<build>
            // route=<blake3>" last.
            println!("{}", pack.summary()?);
            println!(
                "{} {size} bytes {digest} sections={} archive={} route={route_digest}",
                destination.display(),
                pack.sections.len(),
                session.build_id()
            );
        }
        Command::PadSet { socpak, pack, floor_witness } => {
            let (pads, floors) = scviewer_core::pad_set::from_archive_with_floors(&session, &socpak)?;
            // The archive's build first as well, so a run that fails below still names it (the contact gate binds it to
            // the record, review r2); the last line repeats it.
            println!("archive={}", session.build_id());
            for pad in &pads {
                match floors.iter().find(|f| f.pad == pad.id()) {
                    Some(floor) => {
                        println!("{} {}", pad.line()?, floor.token());
                        for line in floor.lines() {
                            println!("{line}");
                        }
                    }
                    None => println!("{}", pad.line()?),
                }
            }
            if let Some(pack) = pack {
                let failures = scviewer_core::pad_set::check_file(&pads, &pack)?;
                for f in &failures {
                    println!("FAIL {f}");
                }
                ensure!(failures.is_empty(), "{} pad check(s) failed for {socpak}", failures.len());
            }
            if let Some(path) = floor_witness {
                let text = std::fs::read_to_string(&path).with_context(|| format!("reading {}", path.display()))?;
                let unreal: serde_json::Value = serde_json::from_str(&text).with_context(|| format!("{} is not JSON", path.display()))?;
                let traces = scviewer_core::pad_floor::traces(&unreal)?;
                let (lines, failures) = scviewer_core::pad_floor::witness(&pads, &floors, &traces);
                for l in &lines {
                    println!("{l}");
                }
                for f in &failures {
                    println!("FAIL {f}");
                }
                ensure!(failures.is_empty(), "the floor witness failed at {} pad(s) of {socpak}", failures.len());
            }
            // Last: the build of the archive this run read (prep refuses another).
            println!("pads={} archive={}", pads.len(), session.build_id());
        }
        Command::SimPackMerge { .. }
        | Command::ScenarioVerify { .. }
        | Command::ScenarioStart { .. }
        | Command::PackJson { .. }
        | Command::TerrainMesh { .. }
        | Command::WorldLink { .. }
        | Command::Digest { .. }
        | Command::Valley { .. } => unreachable!(),
        Command::Validate { .. } => unreachable!(),
    }
    // The last operation's status first (the established "cache: hit|miss (<ms> ms)" line), then every cached
    // operation's count: a command that missed and then hit (a vehicle's package, then its clips) shows misses=1.
    let (hits, misses) = session.cache_counts();
    // And what its writes evicted to stay under the cap, the cap in effect with its source (the user's
    // SCVIEWER_CACHE_CAP_GB, the run's stated need, the need the cache recorded, the default) and what the run's pinned
    // entries exceed it by. Last, why: one reason per miss (absent, evicted, key differs, removed, corrupt) and one
    // note per adopted file, so a miss explains itself in the log that shows it (prep copies it to SC_PREPARE_CHILD).
    let stats = session.cache_stats().ok();
    eprintln!(
        "{}",
        cache_line(
            session.cache_status(),
            started.elapsed().as_secs_f64() * 1000.0,
            (hits, misses),
            stats.as_ref(),
            &session.cache_events()
        )
    );
    Ok(())
}
/// `cache: hit|miss (<ms> ms) hits=<h> misses=<m> evicted_mb=<e> cap_gb=<c> cap_source=<s> over_cap_mb=<o> why="<…>"`.
/// The fields up to `evicted_mb` are the established ones; `why` is last because it holds spaces.
fn cache_line(
    status: scviewer_core::CacheStatus,
    milliseconds: f64,
    (hits, misses): (u32, u32),
    stats: Option<&scviewer_core::CacheStats>,
    events: &[String],
) -> String {
    const MB: u64 = 1024 * 1024;
    let mut line = format!(
        "cache: {} ({milliseconds:.1} ms) hits={hits} misses={misses} evicted_mb={}",
        match status {
            scviewer_core::CacheStatus::Hit => "hit",
            scviewer_core::CacheStatus::Miss => "miss",
        },
        stats.map_or(0, |s| s.evicted_bytes / MB)
    );
    if let Some(stats) = stats.filter(|s| s.enabled) {
        line += &format!(
            " cap_gb={} cap_source={} over_cap_mb={}",
            stats.cap_bytes / (1024 * MB),
            stats.cap_source.as_str(),
            stats.over_cap_bytes.div_ceil(MB)
        );
    }
    if !events.is_empty() {
        line += &format!(" why=\"{}\"", events.join("; ").replace('"', "'"));
    }
    line
}
fn write(path: &std::path::Path, bytes: &[u8]) -> Result<()> {
    if let Some(parent) = path.parent().filter(|p| !p.as_os_str().is_empty()) {
        std::fs::create_dir_all(parent)?;
    }
    std::fs::write(path, bytes)?;
    println!("{} bytes written to {}", bytes.len(), path.display());
    Ok(())
}

fn resolve_entity(session: &Session, query: &str) -> Result<String> {
    let hits = session.search_entities(query, usize::MAX);
    hits.iter()
        .find(|hit| hit.name.eq_ignore_ascii_case(query))
        .or_else(|| {
            hits.iter()
                .find(|hit| hit.name.to_lowercase().contains(&query.to_lowercase()))
        })
        .map(|hit| hit.name.clone())
        .ok_or_else(|| anyhow::anyhow!("no entity matching {query:?}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn default_pose_flags_preserve_defaults_and_tag_order() {
        let parse = |args: &[&str]| {
            let cli = Cli::try_parse_from(
                ["scviewer", "glb", "synthetic", "out"]
                    .into_iter()
                    .chain(args.iter().copied()),
            )
            .unwrap();
            let Command::Glb { opts, .. } = cli.command else {
                unreachable!()
            };
            opts.options(false)
        };
        assert_eq!(parse(&["--default-pose"]), GlbOptions::default());
        let custom = parse(&[
            "--default-pose",
            "--default-animation-tag",
            "synthetic_a",
            "--default-animation-tag",
            "synthetic_b",
        ]);
        assert!(custom.apply_default_pose);
        assert_eq!(
            custom.default_animation_tags,
            ["synthetic_a", "synthetic_b"]
        );
        assert!(!parse(&["--apply-default-pose", "false"]).apply_default_pose);
        assert!(
            Cli::try_parse_from([
                "scviewer",
                "glb",
                "synthetic",
                "out",
                "--default-pose",
                "--apply-default-pose",
                "false"
            ])
            .is_err()
        );
    }

    #[test]
    fn cli_defaults_match_the_core_and_ffi_decomposed_contract() {
        // scbridge-ffi independently checks sc_default_options against this
        // same core value; parsing exercises Clap defaults, not a copied struct.
        for command in ["decomposed", "decomposed-tar"] {
            let cli = Cli::try_parse_from(["scviewer", command, "synthetic", "out"]).unwrap();
            let opts = match cli.command {
                Command::Decomposed { opts, .. } | Command::DecomposedTar { opts, .. } => opts,
                _ => unreachable!(),
            };
            assert_eq!(opts.options(true), DecomposedOptions::default().geometry);
            // And the prep package (what the prep commandlet's export asks for) is that same package.
            assert_eq!(opts.options(true), DecomposedOptions::prep().geometry);
        }
    }

    /// The line prep's `RunWriter` parses (`SCPrepareDeep.cpp`): the established fields first, then the cap and why.
    #[test]
    fn the_cache_line_says_the_cap_and_why_a_lookup_missed() {
        use scviewer_core::{CacheStats, CacheStatus, CapSource};
        let stats = CacheStats {
            bytes: 0,
            entries: 0,
            enabled: true,
            cap_bytes: 60 << 30,
            cap_source: CapSource::Override,
            pin_since: Some(1),
            evicted_bytes: 3 << 20,
            over_cap_bytes: 1,
            last_status: CacheStatus::Miss,
        };
        let events = ["miss package DRAK_Golem: absent".to_owned(), "adopted index: \"x\"".to_owned()];
        assert_eq!(
            cache_line(CacheStatus::Miss, 12.34, (1, 2), Some(&stats), &events),
            "cache: miss (12.3 ms) hits=1 misses=2 evicted_mb=3 cap_gb=60 cap_source=override over_cap_mb=1 \
             why=\"miss package DRAK_Golem: absent; adopted index: 'x'\""
        );
        // A hit with nothing to explain, and a session without a cache (--no-cache).
        assert_eq!(
            cache_line(CacheStatus::Hit, 1.0, (2, 0), Some(&CacheStats { evicted_bytes: 0, over_cap_bytes: 0, ..stats }), &[]),
            "cache: hit (1.0 ms) hits=2 misses=0 evicted_mb=0 cap_gb=60 cap_source=override over_cap_mb=0"
        );
        assert_eq!(cache_line(CacheStatus::Miss, 1.0, (0, 1), None, &[]), "cache: miss (1.0 ms) hits=0 misses=1 evicted_mb=0");
    }
}
