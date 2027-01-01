//! The `interior` section's writer (WP-F8 §3.2): a vehicle's or an environment's walkable interior, beside its contact
//! section, every value converted once (row F8-1, `crate::actor_data::convert`), roles found by component and record
//! type, never by an asset name.
//! - **Grid.** A vehicle's `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`; read by the client's grid
//!   code, `StarCitizen.exe 4.10.201.48085 sub_142785270`, `sub_142987550`): gravity (record `(x, y, z)` → pack
//!   `(y, x, z)`, µm/s²) and `inheritGravity`, over the whole frame. An environment's: the container's own physics grid,
//!   **exactly as the world pack's extractor returns it** (`crate::world_pack::container_grid`, finding r10-5), a sphere
//!   refused (spherical grids are bodies').
//! - **Apertures**, one row per contact aperture: the landing gear `gear`; a runtime door (`sim_pack`'s `doors`: the
//!   runtime's classification, complete outcomes, the single door rule's ticks, playable ends, authored lock and
//!   start) `door` with its origin (its placement's translation, or the integer centre of its closed triangles' AABB for
//!   a root-owned door); anything else `other`.
//! - **Vehicle parts** (Read: the Unreal runtime's `SCVehicleLifts.cpp`, `SCLift.cpp`, `SCExploration.cpp`,
//!   `SCLadderRecords.cpp`, `SCLadderRuntime.cpp`, `SCSeatRuntime.cpp`): lifts from `interiors[].lifts[]` with their
//!   gate (door riders), landing doors, gateways (doors an operator's link drives), carriage objects and AABB, and call
//!   sources (links that request a stop, with the gateway verbs of the same press); proximity sensors (the enclosing
//!   pack AABB of the trigger's eight corners); item-port door links; ladders (`ladder.definition`, `ladder.motion`, the
//!   player clips' root motion); seats (body-timed actions by the played-clip rule, rig-timed Retract and Deploy by the
//!   door playback rule, the exit end at the seat attachment's initial state).
//!
//! Every refusal names the part, the value and the rule. The report lines (`build`) are the archive test's printout.
use crate::Session;
use crate::actor_data::convert;
use crate::sim_pack::{CloseMode, Exported, Model, SeatPlayback};
use anyhow::{Context, Result, bail, ensure};
use glam::{DMat3, DMat4 as M, DQuat as Q, DVec3 as V};
use serde_json::Value as J;
use std::collections::{BTreeMap, BTreeSet};
use uc_pack::interior::{
    ApertureRow, CallSource, DoorVerb, Gateway, Grid, GridBox, Interior, LADDER_CLIPS, Ladder, LadderClip, LadderEnd, Lift,
    Link, Owner, Seat, Sensor, Stop, role,
};
use uc_rules::flight::rotation::Quat;

/// The player body whose clips the ladder and seat durations and root motion come from (Declared, WP-F8 §12: the
/// player class is not gendered; the scenarios' first-person body is the male one).
pub const PLAYER_CLIP_GENDER: &str = "male";

fn arr(v: &J) -> &[J] {
    v.as_array().map(Vec::as_slice).unwrap_or_default()
}

/// A vehicle's grid from its `EntityClassDefinition` record.
pub fn vehicle_grid(record: &J) -> Result<Grid> {
    let name = record["__record_name"].as_str().unwrap_or("?").to_owned();
    let vehicle = record["Components"]
        .as_array()
        .and_then(|c| c.iter().find(|c| c["__type"] == "VehicleComponentParams"))
        .with_context(|| format!("{name}: no VehicleComponentParams"))?;
    let ctx = format!("{name}.VehicleComponentParams.physicsGrid");
    let grid = vehicle.get("physicsGrid").filter(|g| !g.is_null()).with_context(|| format!("{ctx}: missing"))?;
    let g = |axis: &str| -> Result<i64> {
        let v = grid["gravity"][axis].as_f64().with_context(|| format!("{ctx}.gravity.{axis} is not a number"))?;
        convert::exact(v, 6, &format!("{ctx}.gravity.{axis}"))
    };
    let inherit = grid["inheritGravity"].as_bool().with_context(|| format!("{ctx}.inheritGravity is not a boolean"))?;
    Ok(Grid { gravity_um_s2: [g("y")?, g("x")?, g("z")?], inherit, extent: None })
}

/// An environment's grid as the world pack's extractor returns it: whole frame or box, a sphere refused; `None` without one.
pub fn environment_grid(session: &Session, socpak: &str) -> Result<Option<Grid>> {
    let Some(g) = crate::world_pack::container_grid(session, socpak)? else { return Ok(None) };
    from_world_grid(&g, socpak).map(Some)
}

/// The `interior` grid of a world-pack grid: the same values, unconverted; a sphere refused by name.
pub fn from_world_grid(g: &uc_pack::world::Grid, what: &str) -> Result<Grid> {
    let extent = match g.extent {
        uc_pack::world::Extent::WholeFrame => None,
        uc_pack::world::Extent::Box { min_um, max_um } => Some(GridBox { min_um, max_um }),
        uc_pack::world::Extent::Sphere { radius_um } => {
            bail!("{what}: its grid is a sphere (radius {radius_um} µm); an environment's interior grid is a whole frame or a box")
        }
    };
    Ok(Grid { gravity_um_s2: g.gravity_um_s2, inherit: g.inherit_gravity, extent })
}

/// `x = m × 2^e` exactly for a finite `f32`.
fn parts(x: f32) -> (u128, i32) {
    let bits = x.abs().to_bits();
    let (exp, frac) = ((bits >> 23) & 0xff, u128::from(bits & 0x7f_ffff));
    if exp == 0 { (frac, -149) } else { (frac | 1 << 23, exp as i32 - 150) }
}
/// `⌈num × 2^e ÷ den⌉` for non-negative integers, `None` when it does not fit.
fn ceil_scaled(num: u128, e: i32, den: u128) -> Option<u64> {
    if num == 0 {
        return Some(0);
    }
    if e >= 0 {
        u64::try_from(num.checked_shl(e as u32).filter(|v| v >> e == num)?.div_ceil(den)).ok()
    } else {
        let shift = (-e) as u32;
        if shift > 100 {
            return Some(1);
        }
        let d = den.checked_shl(shift)?;
        u64::try_from(num.div_ceil(d)).ok()
    }
}
/// A duration in seconds (a DataCore `f32`) as ticks, rounded up exactly (`⌈60 x⌉`); negative refused.
pub fn ticks_up(x: f64, what: &str) -> Result<u32> {
    let f = x as f32;
    ensure!(f.is_finite() && f64::from(f) == x, "{what} = {x} is not a finite f32");
    ensure!(f >= 0., "{what} = {x} s is negative; the field is a magnitude (WP-F8 §3.3)");
    let (m, e) = parts(f);
    let t = ceil_scaled(60 * m, e, 1).with_context(|| format!("{what} = {x} s does not fit a tick count"))?;
    u32::try_from(t).map_err(|_| anyhow::anyhow!("{what} = {x} s does not fit a tick count"))
}
/// WP-F8 §3.3's played-clip rule: a body clip of `D` seconds (binary32) at action speed `s` (binary32, > 0) ends on the
/// first tick `k` with `k ÷ 60 · s ≥ D`, so `⌈60 D ÷ s⌉`, exact rational from both binary32 values.
pub fn played_ticks(d: f32, s: f32, what: &str) -> Result<u32> {
    ensure!(s.is_finite() && s > 0., "{what}: action speed {s} is not positive; a played clip needs speed > 0 (WP-F8 §3.3)");
    ensure!(d.is_finite() && d > 0., "{what}: duration {d} s is not positive");
    let (md, ed) = parts(d);
    let (ms, es) = parts(s);
    let t = ceil_scaled(60 * md, ed - es, ms).with_context(|| format!("{what}: {d} s at speed {s} does not fit a tick count"))?;
    u32::try_from(t).map_err(|_| anyhow::anyhow!("{what}: {d} s at speed {s} does not fit a tick count"))
}

/// The `interior` section of an exported source and its omitted-seat notices.
pub(crate) fn interior(session: &Session, source: &str, ex: &mut Exported) -> Result<(Interior, Vec<String>)> {
    let built = build(session, source, ex)?;
    Ok((built.interior, built.omitted_seats))
}
/// The `interior` section of a source with the archive test's report lines (WP-F8 §3.5).
pub fn interior_report(session: &Session, source: &str) -> Result<(Interior, Vec<String>)> {
    let mut ex = crate::sim_pack::export_model(session, source)?;
    let built = build(session, source, &mut ex)?;
    Ok((built.interior, built.report))
}

struct InteriorBuild {
    interior: Interior,
    omitted_seats: Vec<String>,
    report: Vec<String>,
}

fn build(session: &Session, source: &str, ex: &mut Exported) -> Result<InteriorBuild> {
    let pack = match &mut ex.section.body {
        uc_pack::Body::Vehicle(p) | uc_pack::Body::Environment(p) => p,
        _ => bail!("{source}: not a contact section"),
    };
    let vehicle = !ex.environment;
    let mut report = vec![];
    let grid = if vehicle {
        let name = format!("EntityClassDefinition.{}", source.trim_start_matches("EntityClassDefinition."));
        let record = session
            .datacore_components(&name, &["VehicleComponentParams"])?
            .with_context(|| format!("no DataCore record {name}"))?;
        Some(vehicle_grid(&record)?)
    } else {
        environment_grid(session, source)?
    };
    report.push(format!("grid {grid:?}"));
    let mut parts = Parts::new(&ex.model, &ex.scene, pack, vehicle, &mut report)?;
    let omitted_seats = if vehicle {
        let clips = parts.player_clip_names();
        let player = if clips.is_empty() { PlayerClips::default() } else { PlayerClips::export(session, &clips)? };
        parts.lifts()?;
        parts.sensors()?;
        parts.links()?;
        parts.ladders(&player)?;
        parts.seats(&player)?
    } else {
        vec![]
    };
    let mut interior = Interior {
        owner: if vehicle { Owner::Vehicle.code() } else { Owner::Environment.code() },
        grid,
        apertures: parts.apertures,
        lifts: parts.lifts,
        sensors: parts.sensors,
        links: parts.links,
        ladders: parts.ladders,
        seats: parts.seats,
        provenance: vec![],
    };
    let mut provenance = vec![];
    if interior.grid.is_some() {
        provenance.push(if vehicle { "VehicleComponentParams.physicsGrid".to_owned() } else { format!("{source}: container physics grid (world_pack::container_grid)") });
    }
    provenance.extend(parts.provenance);
    interior.provenance = provenance;
    ensure!(
        interior.provenance.len() == interior.provenance_rows().len(),
        "{source}: interior provenance {} rows for {} (writer bug)",
        interior.provenance.len(),
        interior.provenance_rows().len()
    );
    if vehicle {
        retain_usable_seat_poses(pack, &mut interior.seats);
    }
    interior.validate().with_context(|| format!("{source}: its interior section"))?;
    report.push(format!("summary {}", interior.summary()));
    Ok(InteriorBuild { interior, omitted_seats, report })
}

/// Seat rows are in contact pose order. Keep the corresponding poses and update their ordinals.
fn retain_usable_seat_poses(pack: &mut uc_pack::Pack, seats: &mut [Seat]) {
    let mut before = 0;
    let mut after = 0;
    let mut rows = seats.iter_mut().peekable();
    pack.poses.retain(|pose| {
        let keep = if pose.kind != uc_pack::PoseKind::Seat {
            true
        } else if rows.peek().is_some_and(|seat| seat.pose == before) {
            rows.next().unwrap().pose = after;
            true
        } else {
            false
        };
        before += 1;
        after += u32::from(keep);
        keep
    });
    debug_assert!(rows.next().is_none());
}

/// A link of an interaction endpoint (`FSCInteractionLink`).
#[derive(Clone, Debug)]
struct EndLink {
    source_slot: String,
    target: String,
    target_slot: String,
}
/// `FSCInteractionNetwork::DoorVerb`: 1 open, 2 close, 3 toggle.
fn door_verb(slot: &str) -> Option<u8> {
    match slot {
        "Open" | "OpenSelf" | "OpenTrigger" => Some(1),
        "Close" | "CloseSelf" | "CloseTrigger" => Some(2),
        "Toggle" => Some(3),
        _ => None,
    }
}
/// `FSCInteractionNetwork::StopSlot`: the stop a carriage slot requests.
fn stop_slot(slot: &str) -> Option<usize> {
    ["From Elevator call ", "Request descent from ", "Request ascent from "]
        .iter()
        .find_map(|p| slot.strip_prefix(p))
        .filter(|n| !n.is_empty() && n.bytes().all(|b| b.is_ascii_digit()))
        .and_then(|n| n.parse().ok())
}

/// A player clip's timing and root motion (the exporter's index record, `starbreaker-3d` `character/player/clips.rs`).
#[derive(Clone, Debug)]
struct PlayerClip {
    duration: f32,
    /// Root motion start and end in the clip's native axes (CryEngine: +Y forward, +Z up), metres, quaternion `wxyz`.
    start: (V, Q),
    end: (V, Q),
}
#[derive(Default)]
struct PlayerClips {
    clips: BTreeMap<String, PlayerClip>,
    missing: BTreeMap<String, String>,
}
impl PlayerClips {
    fn export(session: &Session, names: &BTreeSet<String>) -> Result<Self> {
        let request = crate::PlayerClipsRequest { gender: PLAYER_CLIP_GENDER.to_owned(), clips: names.iter().cloned().collect() };
        let bytes = session.export_player_clips(&request, None)?;
        let mut scene = None;
        for entry in tar::Archive::new(bytes.as_slice()).entries()? {
            let mut entry = entry?;
            let path = entry.path()?.to_string_lossy().replace('\\', "/");
            if path.ends_with("/scene.json") {
                let mut s = String::new();
                std::io::Read::read_to_string(&mut entry, &mut s)?;
                scene = Some(serde_json::from_str::<J>(&s)?);
            }
        }
        let scene = scene.context("player clips: no scene.json")?;
        let mut out = PlayerClips::default();
        for m in arr(&scene["player_clips"]["missing"]) {
            out.missing.insert(m["name"].as_str().unwrap_or_default().to_ascii_lowercase(), m["reason"].as_str().unwrap_or_default().to_owned());
        }
        for c in arr(&scene["root_entity"]["animations"]) {
            let Some(name) = c["name"].as_str() else { continue };
            let fps = c["fps"].as_f64().unwrap_or(0.);
            let frames = c["frame_count"].as_f64().unwrap_or(0.);
            // `FSCPlayerClip::Parse` (`SCPlayerAnimator.cpp:144`): the exported duration when positive, else frames ÷ fps.
            let duration = match c["duration"].as_f64().map(|d| d as f32) {
                Some(d) if d > 0. => d,
                _ if fps > 0. => (frames / fps) as f32,
                _ => 0.,
            };
            let end = |k: &str| -> Option<(V, Q)> {
                let r = &c["root_motion"][k];
                let p: [f64; 3] = serde_json::from_value(r["position"].clone()).ok()?;
                let [w, x, y, z]: [f64; 4] = serde_json::from_value(r["rotation"].clone()).ok()?;
                Some((V::from_array(p), Q::from_xyzw(x, y, z, w).normalize()))
            };
            let (Some(start), Some(end)) = (end("start"), end("end")) else { continue };
            out.clips.insert(name.to_ascii_lowercase(), PlayerClip { duration, start, end });
        }
        Ok(out)
    }
    fn get(&self, name: &str, what: &str) -> Result<&PlayerClip> {
        let key = name.to_ascii_lowercase();
        if let Some(c) = self.clips.get(&key) {
            return Ok(c);
        }
        bail!("{what}: player clip {name} was not exported ({})", self.missing.get(&key).map_or("not listed", String::as_str))
    }
}
pub(crate) fn seat_name(v: &J) -> Option<&str> {
    v.as_str().filter(|s| !s.is_empty() && !s.eq_ignore_ascii_case("None"))
}

/// The independent Deploy and Retract flags of one transition (see simulation-pack.md, Seat routes).
#[derive(Clone, Copy)]
pub(crate) struct SeatSkip {
    pub deploy: bool,
    pub retract: bool,
}

impl SeatSkip {
    pub(crate) fn read(value: &J) -> Option<Self> {
        let skip = seat_name(value).unwrap_or_default();
        let both = skip.eq_ignore_ascii_case("SkipBoth");
        let deploy = both || skip.eq_ignore_ascii_case("SkipDeploy");
        let retract = both || skip.eq_ignore_ascii_case("SkipRetract");
        (skip.is_empty() || deploy || retract).then_some(Self { deploy, retract })
    }

    pub(crate) fn rest_tag(self) -> Option<&'static str> {
        match (self.deploy, self.retract) {
            (true, true) => None,
            (true, false) => Some("Deploy"),
            _ => Some("Retract"),
        }
    }
}

/// Read the route shape shared with FSCSeatRuntime. The pack carries one gravity route per seat.
fn usable_entrance(model: &Model, access: &J, e: &J, attachment: &J) -> Option<(SeatSkip, SeatSkip)> {
    let enter = SeatSkip::read(&e["enter"]["skip_state"])?;
    let exit = SeatSkip::read(&e["exit"]["skip_state"])?;
    let bone = seat_name(&attachment["bone"])?;
    let owner = seat_name(&attachment["type"]).unwrap_or("Seat");
    let attached = |k: &str| {
        let step = &e[k]["attachment"];
        seat_name(&step["bone"]).is_none_or(|b| b.eq_ignore_ascii_case(bone))
            && seat_name(&step["type"]).is_none_or(|t| t.eq_ignore_ascii_case(owner))
    };
    let interaction = seat_name(&e["enter"]["interaction"])?;
    seat_name(&e["exit"]["interaction"])?;
    let helpers = model.seat_access_helpers.get(&serde_json::to_string(&access["port_path"]).ok()?)?;
    let point = arr(&access["interaction_points"]).iter().any(|point| {
        point["radius"].as_f64().is_some_and(|r| r > 0.)
            && seat_name(&point["helper_name"]).is_some_and(|name| helpers.contains(&name.to_ascii_lowercase()))
            && point["helper_transform"].is_array()
            && mat(&point["helper_transform"]).is_ok()
            && arr(&point["interactions"]).iter().any(|i| seat_name(&i["name"]).is_some_and(|n| n.eq_ignore_ascii_case(interaction)))
    });
    if !point || !attached("enter") || !attached("exit") {
        return None;
    }
    let gates = arr(&access["seat_access"]["gateways"]);
    let mut conditions = vec![&e["conditions"]];
    for link in arr(&e["linked_gateways"]) {
        let name = seat_name(&link["gateway"])?;
        // A later definition of a name replaces the earlier one.
        let gate = gates.iter().rev().find(|d| seat_name(&d["name"]).is_some_and(|n| n.eq_ignore_ascii_case(name)))?;
        let open = seat_name(&gate["open"]["fragment_tags"])?;
        let close = seat_name(&gate["close"]["fragment_tags"])?;
        let fragment = seat_name(&gate["vehicle_fragment"]).unwrap_or(name);
        let dependency = |key: &str, values: &[&str]| {
            seat_name(&link[key]["dependency"]).is_some_and(|d| values.iter().any(|v| d.eq_ignore_ascii_case(v)))
        };
        let door = model.interactions.iter().find(|i| {
            i.matches_gateway(&model.catalog, &model.rigs[i.rig], fragment, open, close)
        })?;
        let represented = model.door_unit(door).is_some_and(|u| {
            model.aperture_unit.contains(&Some(u)) && model.doors[u].as_ref().is_some_and(|d| d.qualifying.contains(&door.rig))
        });
        if !represented || link["sync_to_entrance"] == true || link["one_way"] == true
            || !dependency("open", &["Never", "Enter", "Exit", "Always"]) || !dependency("close", &["Never"])
        {
            return None;
        }
        conditions.push(&gate["conditions"]);
    }
    let gravity = [true, false].into_iter().any(|idle| {
        conditions.iter().all(|c| c.as_object().into_iter().flatten().all(|(key, value)| {
            let Some(expected) = seat_name(value).filter(|n| !n.eq_ignore_ascii_case("Either")) else { return true };
            let actual = match key.to_ascii_lowercase().as_str() {
                "idle" | "landed" => idle,
                "zero_g" | "in_quantum" | "docked" => false,
                _ => return false,
            };
            expected.eq_ignore_ascii_case(if actual { "True" } else { "False" })
        }))
    });
    gravity.then_some((enter, exit))
}
/// A clip's root displacement and rotation relative to the character root at its start (`ActionRootDelta`,
/// `SCPlayerAnimator.cpp:715`): `t = q_s⁻¹ (p_e − p_s)`, `r = q_s⁻¹ q_e`, in the clip's native axes.
fn root_delta(c: &PlayerClip) -> (V, Q) {
    let inv = c.start.1.inverse();
    (inv * (c.end.0 - c.start.0), (inv * c.end.1).normalize())
}
/// Native CryEngine axes (x right, y forward, z up) into the pack basis's convention `(y, x, z)` (F2), a reflection:
/// vectors swap x and y, rotations become `(w, −y, −x, −z)`.
fn to_pack_vec(v: V) -> V {
    V::new(v.y, v.x, v.z)
}
fn to_pack_rot(q: Q) -> Q {
    Q::from_xyzw(-q.y, -q.x, -q.z, q.w)
}
fn quat(q: Q, what: &str) -> Result<[i32; 4]> {
    Quat::normalise([q.x, q.y, q.z, q.w]).map(|q| q.0).with_context(|| format!("{what}: a degenerate rotation"))
}
fn um(v: f64, what: &str) -> Result<i32> {
    let x = (v * 1e6).round();
    ensure!(x.is_finite() && x.abs() <= f64::from(i32::MAX), "{what}: {v} m does not fit i32 µm");
    Ok(x as i32)
}
fn mm(p: V, what: &str) -> Result<[i32; 3]> {
    let r = (p * 1000.).round();
    ensure!(r.is_finite() && r.abs().max_element() <= f64::from(i32::MAX), "{what}: {p:?} m does not fit i32 mm");
    Ok([r.x as i32, r.y as i32, r.z as i32])
}
/// The nearest rotation of a nearly orthonormal basis (Gram–Schmidt on its columns, x first, then y).
fn ortho(m: DMat3) -> DMat3 {
    let x = m.x_axis.normalize();
    let y = (m.y_axis - x * x.dot(m.y_axis)).normalize();
    DMat3::from_cols(x, y, x.cross(y))
}
fn mat(v: &J) -> Result<M> {
    if v.is_null() {
        return Ok(M::IDENTITY);
    }
    Ok(M::from_cols_array_2d(&serde_json::from_value(v.clone())?))
}

struct Parts<'m> {
    model: &'m Model,
    scene: &'m J,
    pack: &'m uc_pack::Pack,
    report: &'m mut Vec<String>,
    apertures: Vec<ApertureRow>,
    lifts: Vec<Lift>,
    sensors: Vec<Sensor>,
    links: Vec<Link>,
    ladders: Vec<Ladder>,
    seats: Vec<Seat>,
    provenance: Vec<String>,
    /// (interior, lower-case entity id) → its links.
    endpoints: BTreeMap<(usize, String), Vec<EndLink>>,
    /// Pack aperture → the lift it is carried by (a carriage object's aperture).
    carried: BTreeMap<u32, String>,
}
impl<'m> Parts<'m> {
    fn new(model: &'m Model, scene: &'m J, pack: &'m uc_pack::Pack, vehicle: bool, report: &'m mut Vec<String>) -> Result<Self> {
        let mut p = Parts {
            model,
            scene,
            pack,
            report,
            apertures: vec![],
            lifts: vec![],
            sensors: vec![],
            links: vec![],
            ladders: vec![],
            seats: vec![],
            provenance: vec![],
            endpoints: BTreeMap::new(),
            carried: BTreeMap::new(),
        };
        for (i, container) in arr(&scene["interiors"]).iter().enumerate() {
            for e in arr(&container["placements"]).iter().chain(arr(&container["entities"])) {
                let Some(id) = e["entity_id"].as_str() else { continue };
                let links = arr(&e["interaction_links"])
                    .iter()
                    .map(|l| EndLink {
                        source_slot: l["source_slot"].as_str().unwrap_or_default().to_owned(),
                        target: l["target_entity_id"].as_str().unwrap_or_default().to_ascii_lowercase(),
                        target_slot: l["target_slot"].as_str().unwrap_or_default().to_owned(),
                    })
                    .collect();
                p.endpoints.insert((i, id.to_ascii_lowercase()), links);
            }
        }
        p.aperture_rows(vehicle)?;
        Ok(p)
    }
    /// The closed-endpoint AABB of an aperture's objects, mm.
    fn closed_aabb(&self, a: u32) -> Option<([i32; 3], [i32; 3])> {
        let mut lo = [i32::MAX; 3];
        let mut hi = [i32::MIN; 3];
        for o in self.pack.objects.iter().filter(|o| o.aperture == Some(a)) {
            for v in o.triangles.iter().flatten() {
                for k in 0..3 {
                    lo[k] = lo[k].min(v[k]);
                    hi[k] = hi[k].max(v[k]);
                }
            }
        }
        (lo[0] <= hi[0]).then_some((lo, hi))
    }
    fn aperture_rows(&mut self, vehicle: bool) -> Result<()> {
        let m = self.model;
        for (a, unit) in m.aperture_unit.iter().enumerate() {
            let id = &self.pack.apertures[a].id;
            let (row, prov) = match unit {
                None => (ApertureRow::fixed(role::GEAR), format!("{id}: the landing gear (Landing_Gear Compress)")),
                Some(u) => match &m.doors[*u] {
                    None => {
                        self.report.push(format!("aperture {a} {id} other (no qualifying rig for fragment {:?})", m.units[*u].fragment));
                        (ApertureRow::fixed(role::OTHER), format!("{id}: no runtime door (CollectDoors)"))
                    }
                    Some(d) => {
                        let unit = &m.units[*u];
                        let own = m.instance_unit.contains_key(&unit.id);
                        let origin = if own {
                            m.origins.get(&unit.id).copied().with_context(|| format!("{id}: no origin"))?
                        } else if d.qualifying.len() > 1 {
                            // Several rigs: the runtime's shaft test reads each rig's own location (`SweepLiftLeg`, finding
                            // r23-4), so the row stores the rigs' origin, agreed below on a vehicle with a lift and the least
                            // rig id's elsewhere, never the centre of the closed collision (review round 3, Astra finding 4).
                            m.rigs[d.qualifying[0]].origin_mm
                        } else {
                            // A door without a placement of its own: the integer centre of its closed triangles' AABB
                            // (Declared, WP-F8 §3.2); one with no collision at all, its least qualifying rig's origin.
                            match self.closed_aabb(a as u32) {
                                Some((lo, hi)) => std::array::from_fn(|k| ((i64::from(lo[k]) + i64::from(hi[k])).div_euclid(2)) as i32),
                                None => m.rigs[d.qualifying[0]].origin_mm,
                            }
                        };
                        if vehicle && m.has_lift && d.qualifying.len() > 1 {
                            let origins: Vec<String> = d.qualifying.iter().map(|r| format!("{} {:?}", m.rigs[*r].id, m.rigs[*r].origin_mm)).collect();
                            ensure!(
                                d.qualifying.iter().all(|r| m.rigs[*r].origin_mm == m.rigs[d.qualifying[0]].origin_mm),
                                "{id}: its qualifying rigs have different origins on a vehicle with a lift: {} (WP-F8 §3.2, finding r23-4)",
                                origins.join(", ")
                            );
                        }
                        let row = ApertureRow {
                            role: role::DOOR,
                            open_ticks: d.open_ticks,
                            close_ticks: d.close_ticks,
                            open_play_ticks: d.open_play_ticks,
                            close_play_ticks: d.close_play_ticks,
                            playable: d.playable,
                            initial_locked: d.locked,
                            origin_mm: origin,
                        };
                        self.report.push(format!(
                            "aperture {a} {id} door fragment={} rigs={} ticks open {}/{} close {}/{} playable={} locked={} starts_open={} record={} close_mode={} origin={:?}{}",
                            unit.fragment,
                            d.qualifying.iter().map(|r| m.rigs[*r].id.as_str()).collect::<Vec<_>>().join("+"),
                            d.open_ticks,
                            d.open_play_ticks,
                            d.close_ticks,
                            d.close_play_ticks,
                            d.playable,
                            d.locked,
                            d.starts_open,
                            d.has_record,
                            d.close_mode.name(),
                            origin,
                            m.bind_deviation.get(&(a as u32)).map(|x| format!(" bind_deviation_mm={x:.3}")).unwrap_or_default()
                        ));
                        for line in &d.report {
                            self.report.push(format!("  {line}"));
                        }
                        (row, format!("{id}: {} via {}", unit.fragment, if d.has_record { "SCItemDoorParams" } else { "Mannequin Open/Close" }))
                    }
                },
            };
            self.apertures.push(row);
            self.provenance.push(prov);
        }
        // The runtime's doors against the rows (the role sweep, WP-F8 §3.5): each interaction's rig and fragment.
        for i in &m.interactions {
            let rig = &m.rigs[i.rig];
            let unit = m.door_unit(i);
            let row = unit.and_then(|u| m.aperture_unit.iter().position(|x| *x == Some(u)));
            self.report.push(format!(
                "runtime door rig={} fragment={} joint={} aperture={}",
                rig.id,
                i.fragment,
                i.joint,
                row.map_or("none".to_owned(), |r| format!("{r} ({})", self.pack.apertures[r].id))
            ));
        }
        for s in &m.unrepresentable {
            self.report.push(format!("unrepresentable (an environment door, written other and fixed; note i15): {s}"));
        }
        for s in &m.shared {
            self.report.push(format!("shared rig: {s}"));
        }
        Ok(())
    }
    /// A placed lift door needs door data and the runtime interaction that drives its rig.
    fn placed_lift_door(&self, interior: usize, entity: &str, what: &str) -> Result<Option<u32>> {
        if self.placement_record(interior, entity).is_some_and(|p| p["door"].is_object()) {
            self.rig_door(interior, entity, what)
        } else {
            Ok(None)
        }
    }
    /// A lift link to a meshless shaft door reaches the hull door fitted at the forwarded port.
    fn lift_link_door(&self, interior: usize, entity: &str, what: &str) -> Result<Option<u32>> {
        if self.placement_record(interior, entity).is_some() {
            return self.placed_lift_door(interior, entity, what);
        }
        let Some(shaft) = arr(&self.scene["interiors"][interior]["entities"]).iter().find(|e| {
            e["kind"] == "door" && e["entity_id"].as_str().is_some_and(|id| id.eq_ignore_ascii_case(entity))
        }) else { return Ok(None) };
        let rig = arr(&shaft["item_port_links"]).iter()
            .filter(|link| link["target_slot"].as_str().and_then(door_verb) == Some(1))
            .filter_map(|link| self.port_instance(link["target_port"].as_str()?))
            .find_map(|id| self.model.rigs.iter().position(|r| r.id == id));
        let Some(rig) = rig else { return Ok(None) };
        let what = format!("{what}: shaft door {entity}");
        let aperture = self.aperture_for_rig(rig, &what)?
            .with_context(|| format!("{what}: its hull rig {} has no door aperture", self.model.rigs[rig].id))?;
        Ok(Some(aperture))
    }
    fn port_instance(&self, port: &str) -> Option<&'m str> {
        self.model.ports.iter()
            .find(|(k, _)| serde_json::from_str::<Vec<String>>(k).is_ok_and(|p| p.join("/").eq_ignore_ascii_case(port)))
            .map(|(_, v)| v.as_str())
    }
    /// The door a sensor's linked entity opens (`UpdateDoorSensors`, `SCExploration.cpp:441`): its rig's door interaction
    /// (`DoorForRig`), with or without door data. A rig with more than one door aperture is refused by name.
    fn rig_door(&self, interior: usize, entity: &str, what: &str) -> Result<Option<u32>> {
        let m = self.model;
        let Some(id) = m.placements.get(&(interior, entity.to_ascii_lowercase())) else { return Ok(None) };
        let Some(r) = m.rigs.iter().position(|x| &x.id == id) else { return Ok(None) };
        self.aperture_for_rig(r, what)
    }
    fn aperture_for_rig(&self, r: usize, what: &str) -> Result<Option<u32>> {
        let m = self.model;
        let id = &m.rigs[r].id;
        let doors: Vec<u32> = m
            .aperture_unit
            .iter()
            .enumerate()
            .filter(|(_, u)| u.is_some_and(|u| m.doors[u].as_ref().is_some_and(|d| d.qualifying.contains(&r))))
            .map(|(a, _)| a as u32)
            .collect();
        ensure!(doors.len() <= 1, "{what}: its linked rig {id} qualifies for door apertures {doors:?}, one of which the runtime opens (WP-F8 §3.2, finding r33-5)");
        Ok(doors.first().copied())
    }
    fn placement_record(&self, interior: usize, entity: &str) -> Option<&'m J> {
        arr(&self.scene["interiors"]).get(interior).and_then(|c| {
            arr(&c["placements"]).iter().find(|p| p["entity_id"].as_str().is_some_and(|e| e.eq_ignore_ascii_case(entity)))
        })
    }
    fn lifts(&mut self) -> Result<()> {
        let m = self.model;
        for (i, container) in arr(&self.scene["interiors"]).iter().enumerate() {
            for record in arr(&container["lifts"]) {
                let entity = record["entity_id"].as_str().context("a lift without entity_id")?.to_owned();
                let name = format!("lift {entity} ({})", record["entity_name"].as_str().unwrap_or_default());
                let params = &record["params"];
                let num = |k: &str| params[k].as_f64().with_context(|| format!("{name}: params.{k} missing"));
                let max_speed_um_s = convert::unsigned(num("max_speed")?, 6, &format!("{name}: MaxSpeed"))?;
                let easing_distance_um = convert::unsigned(num("easing_distance")?, 6, &format!("{name}: EasingDistance"))?;
                let open_wait_ticks = ticks_up(num("open_wait_time")?, &format!("{name}: OpenWaitTime"))?;
                let queue_wait_ticks = ticks_up(num("queue_wait_time")?, &format!("{name}: QueueWaitTime"))?;
                let idling_ticks = ticks_up(num("idling_period")?, &format!("{name}: IdlingPeriod"))?;
                // The carriage and its riders: their objects, and the AABB over both endpoints at the rest stop.
                let riders: Vec<String> = arr(&record["riders"]).iter().filter_map(|r| r.as_str().map(str::to_ascii_lowercase)).collect();
                let carriage_ids: BTreeSet<String> = std::iter::once(entity.to_ascii_lowercase())
                    .chain(riders.iter().cloned())
                    .filter_map(|e| m.placements.get(&(i, e)).cloned())
                    .collect();
                let carriage: Vec<u32> = (0..self.pack.objects.len() as u32).filter(|o| carriage_ids.contains(&m.object_instance[*o as usize])).collect();
                ensure!(!carriage.is_empty(), "{name}: its carriage placed no objects");
                let mut lo = [i32::MAX; 3];
                let mut hi = [i32::MIN; 3];
                for &o in &carriage {
                    let obj = &self.pack.objects[o as usize];
                    for v in obj.triangles.iter().chain(obj.open_triangles.iter().flatten()).flatten() {
                        for k in 0..3 {
                            lo[k] = lo[k].min(v[k]);
                            hi[k] = hi[k].max(v[k]);
                        }
                    }
                }
                for &o in &carriage {
                    if let Some(a) = self.pack.objects[o as usize].aperture {
                        self.carried.insert(a, entity.clone());
                    }
                }
                let mut gates = BTreeSet::new();
                for rider in &riders {
                    if let Some(aperture) = self.placed_lift_door(i, rider, &name)? {
                        gates.insert(aperture);
                    }
                }
                let gates: Vec<u32> = gates.into_iter().collect();
                // Stops in chain order; positions container-local metres into the pack.
                let frame = m.containers.get(i).copied().with_context(|| format!("{name}: no container frame"))?;
                let mut stops = vec![];
                let mut nodes = vec![];
                for (s, stop) in arr(&record["stops"]).iter().enumerate() {
                    let p: [f64; 3] = serde_json::from_value(stop["position"].clone()).with_context(|| format!("{name}: stop {s} position"))?;
                    let mut landing_doors = Vec::new();
                    for door in arr(&stop["landing_door_ids"]).iter().filter_map(J::as_str) {
                        if let Some(aperture) = self.placed_lift_door(i, door, &name)? {
                            landing_doors.push(aperture);
                        } else {
                            self.report.push(format!("{name}: stop {s} landing door {door} has no runtime door interaction"));
                        }
                    }
                    stops.push(Stop { position_mm: mm(frame.transform_point3(V::from_array(p)), &format!("{name}: stop {s}"))?, landing_doors });
                    nodes.push(stop["node_entity_id"].as_str().unwrap_or_default().to_ascii_lowercase());
                }
                let rest_node = record["rest_node_id"].as_str().unwrap_or_default().to_ascii_lowercase();
                let rest = nodes.iter().position(|n| *n == rest_node).unwrap_or(0) as u32;
                // Operators: the carriage, its riders, and every endpoint with a link to the carriage or a stop node.
                let lift_ids: BTreeSet<String> = std::iter::once(entity.to_ascii_lowercase()).chain(nodes.iter().cloned()).collect();
                let mut operators: BTreeSet<String> = std::iter::once(entity.to_ascii_lowercase()).chain(riders.iter().cloned()).collect();
                for ((ii, id), links) in &self.endpoints {
                    if *ii == i && links.iter().any(|l| lift_ids.contains(&l.target)) {
                        operators.insert(id.clone());
                    }
                }
                let driven: BTreeSet<u32> = gates.iter().chain(stops.iter().flat_map(|s| &s.landing_doors)).copied().collect();
                let mut gateway_set: BTreeSet<u32> = BTreeSet::new();
                for op in &operators {
                    for l in self.endpoints.get(&(i, op.clone())).map(Vec::as_slice).unwrap_or_default() {
                        if door_verb(&l.target_slot).is_none() {
                            continue;
                        }
                        if let Some(a) = self.lift_link_door(i, &l.target, &name)?
                            && !driven.contains(&a)
                        {
                            gateway_set.insert(a);
                        }
                    }
                }
                // `Arrived at <n>` (the carriage's emission, `SCLift.cpp:388`): the gateways its links close.
                let carriage_links = self.endpoints.get(&(i, entity.to_ascii_lowercase())).cloned().unwrap_or_default();
                let mut gateways = vec![];
                for &a in &gateway_set {
                    let mut arrived = 0u8;
                    for l in &carriage_links {
                        let Some(n) = l.source_slot.strip_prefix("Arrived at ").and_then(|n| n.parse::<u32>().ok()) else { continue };
                        if self.lift_link_door(i, &l.target, &name)? == Some(a) {
                            ensure!(door_verb(&l.target_slot) == Some(2), "{name}: `{}` tells gateway {a} `{}`; only a close on arrival is carried", l.source_slot, l.target_slot);
                            ensure!(n < 8, "{name}: `{}` names stop {n}, beyond the 8 a lift has", l.source_slot);
                            arrived |= 1 << n;
                        }
                    }
                    gateways.push(Gateway { aperture: a, arrived });
                }
                // Call sources: every endpoint link that requests a stop of this lift, with the door verbs of the same press.
                let mut sources: Vec<CallSource> = vec![];
                for ((ii, id), links) in &self.endpoints {
                    if *ii != i {
                        continue;
                    }
                    let mut requested: BTreeMap<&str, BTreeSet<u32>> = BTreeMap::new();
                    for l in links {
                        let stop = if l.target == entity.to_ascii_lowercase() {
                            stop_slot(&l.target_slot)
                        } else if matches!(l.target_slot.as_str(), "AscentRequest" | "DescentRequest") {
                            nodes.iter().position(|n| *n == l.target)
                        } else {
                            None
                        };
                        if let Some(s) = stop {
                            ensure!(s < stops.len(), "{name}: ({id}, {}) requests stop {s} of {}", l.source_slot, stops.len());
                            requested.entry(l.source_slot.as_str()).or_default().insert(s as u32);
                        }
                    }
                    for (interaction, stops_requested) in requested {
                        // The lift queues a stop once even when the press reaches it through several links.
                        ensure!(
                            stops_requested.len() == 1,
                            "{name}: one press ({id}, {interaction}) requests stops {stops_requested:?}; a call source requests one"
                        );
                        let mut verbs = vec![];
                        for l in links.iter().filter(|l| l.source_slot == interaction) {
                            let Some(verb) = door_verb(&l.target_slot) else { continue };
                            let Some(a) = self.lift_link_door(i, &l.target, &name)? else { continue };
                            ensure!(
                                gateway_set.contains(&a),
                                "{name}: call source ({id}, {interaction}) tells door {a} `{}`, which is not one of the lift's gateways (WP-F8 §3.2, a Phase 1 contract)",
                                l.target_slot
                            );
                            verbs.push(DoorVerb { aperture: a, verb });
                        }
                        let source_id = self.entity_id_as_written(i, id);
                        sources.push(CallSource { entity: source_id, interaction: interaction.to_owned(), stop: *stops_requested.first().unwrap(), verbs });
                    }
                }
                sources.sort_by(|a, b| (a.entity.as_bytes(), a.interaction.as_bytes()).cmp(&(b.entity.as_bytes(), b.interaction.as_bytes())));
                for s in &sources {
                    self.report.push(format!("{name}: call source ({}, {}) stop {} verbs {:?}", s.entity, s.interaction, s.stop, s.verbs.iter().map(|v| (v.aperture, v.verb)).collect::<Vec<_>>()));
                }
                self.report.push(format!(
                    "{name}: MaxSpeed {max_speed_um_s} µm/s EasingDistance {easing_distance_um} µm OpenWait {open_wait_ticks} QueueWait {queue_wait_ticks} Idling {idling_ticks} ticks; stops {:?} rest {rest}; gates {gates:?}; gateways {:?}; carriage {} objects AABB {lo:?}..{hi:?}",
                    stops.iter().map(|s| (s.position_mm, s.landing_doors.clone())).collect::<Vec<_>>(),
                    gateways.iter().map(|g| (g.aperture, g.arrived)).collect::<Vec<_>>(),
                    carriage.len()
                ));
                self.lifts.push(Lift {
                    entity: entity.clone(),
                    max_speed_um_s,
                    easing_distance_um,
                    open_wait_ticks,
                    queue_wait_ticks,
                    idling_ticks,
                    carriage,
                    carriage_lo_mm: lo,
                    carriage_hi_mm: hi,
                    gates,
                    stops,
                    gateways,
                    rest,
                    sources,
                });
                self.provenance.push(format!("interiors[{i}].lifts[{entity}] (SCItemElevatorParams, WP-P5 §4)"));
            }
        }
        // A `door` riding a carriage must be one of that lift's gates (finding r22-5).
        for (a, lift) in &self.carried {
            let row = &self.apertures[*a as usize];
            if row.role != role::DOOR {
                continue;
            }
            let l = self.lifts.iter().find(|l| &l.entity == lift).expect("carried by a lift we wrote");
            ensure!(
                l.gates.contains(a),
                "aperture {a} ({}) is a door carried by lift {lift}'s carriage but not one of its gates (WP-F8 §3.2, finding r22-5)",
                self.pack.apertures[*a as usize].id
            );
        }
        Ok(())
    }
    /// An entity id as the data writes it (the call source's entity).
    fn entity_id_as_written(&self, interior: usize, lower: &str) -> String {
        arr(&self.scene["interiors"])
            .get(interior)
            .and_then(|c| arr(&c["placements"]).iter().chain(arr(&c["entities"])).find_map(|e| e["entity_id"].as_str().filter(|x| x.eq_ignore_ascii_case(lower))))
            .unwrap_or(lower)
            .to_owned()
    }
    fn sensors(&mut self) -> Result<()> {
        let m = self.model;
        // A carriage's riders by (interior, entity id): ids are unique within one container only (`SCVehicleLifts.cpp:50`;
        // review round 4, Astra finding 9).
        let riders: BTreeMap<(usize, String), String> = arr(&self.scene["interiors"])
            .iter()
            .enumerate()
            .flat_map(|(i, c)| arr(&c["lifts"]).iter().map(move |l| (i, l)))
            .flat_map(|(i, l)| {
                let e = l["entity_id"].as_str().unwrap_or_default().to_owned();
                std::iter::once(e.to_ascii_lowercase())
                    .chain(arr(&l["riders"]).iter().filter_map(|r| r.as_str().map(str::to_ascii_lowercase)))
                    .map(move |r| ((i, r), e.clone()))
            })
            .collect();
        for (i, container) in arr(&self.scene["interiors"]).iter().enumerate() {
            for s in arr(&container["proximity_sensors"]) {
                let id = s["entity_id"].as_str().unwrap_or_default();
                let what = format!("sensor {id} ({})", s["entity_class"].as_str().unwrap_or_default());
                if s["volume"]["kind"].as_str() != Some("box") {
                    self.report.push(format!("{what}: no box volume, not carried (as the runtime skips it)"));
                    continue;
                }
                let v3 = |k: &str| -> Result<V> { Ok(V::from_array(serde_json::from_value(s["volume"][k].clone()).with_context(|| format!("{what}: volume.{k}"))?)) };
                let (offset, extent) = (v3("offset")?, v3("extent")?.abs());
                // The apertures it opens: its linked entities' doors (`ById.Find(Target) && Linked->Rig`).
                let mut apertures: Vec<u32> = vec![];
                for l in arr(&s["links"]).iter().filter_map(|l| l.as_str()) {
                    apertures.extend(self.rig_door(i, l, &what)?);
                }
                if apertures.is_empty() || extent.min_element() == 0. {
                    self.report.push(format!("{what}: no linked door or an empty box, not carried (as the runtime skips it)"));
                    continue;
                }
                if let Some(lift) = riders.get(&(i, id.to_ascii_lowercase())) {
                    let free: Vec<u32> = apertures.iter().copied().filter(|a| !self.lifts.iter().any(|l| l.gates.contains(a) || l.gateways.iter().any(|g| g.aperture == *a) || l.stops.iter().any(|s| s.landing_doors.contains(a)))).collect();
                    ensure!(free.is_empty(), "{what} rides lift {lift}'s carriage and opens free apertures {free:?} (WP-F8 §3.2, finding r22-5)");
                }
                let frame = m.containers.get(i).copied().context("no container frame")? * mat(&s["transform"])?;
                let mut lo = V::splat(f64::INFINITY);
                let mut hi = V::splat(f64::NEG_INFINITY);
                for c in 0..8 {
                    let corner = offset + V::new(if c & 1 == 0 { -1. } else { 1. }, if c & 2 == 0 { -1. } else { 1. }, if c & 4 == 0 { -1. } else { 1. }) * extent;
                    let p = frame.transform_point3(corner) * 1000.;
                    lo = lo.min(p);
                    hi = hi.max(p);
                }
                let lo_mm = [lo.x.floor() as i32, lo.y.floor() as i32, lo.z.floor() as i32];
                let hi_mm = [hi.x.ceil() as i32, hi.y.ceil() as i32, hi.z.ceil() as i32];
                let exit_delay_ticks = ticks_up(s["exit_delay"].as_f64().unwrap_or(0.), &format!("{what}: exitDelay"))?;
                let axes = DMat3::from_mat4(frame);
                let rotated = (0..3).any(|k| (0..3).filter(|j| axes.col(k)[*j].abs() > 1e-9).count() > 1);
                let exact = 8. * extent.x * extent.y * extent.z * 1e9;
                let stored = f64::from(hi_mm[0] - lo_mm[0]) * f64::from(hi_mm[1] - lo_mm[1]) * f64::from(hi_mm[2] - lo_mm[2]);
                let lift_bound: Vec<u32> = apertures.iter().copied().filter(|a| self.lifts.iter().any(|l| l.gates.contains(a) || l.gateways.iter().any(|g| g.aperture == *a) || l.stops.iter().any(|s| s.landing_doors.contains(a)))).collect();
                self.report.push(format!(
                    "{what}: AABB {lo_mm:?}..{hi_mm:?} mm, apertures {apertures:?}, exit delay {exit_delay_ticks} ticks, rotated={rotated}, volume ratio {:.3}{}",
                    stored / exact,
                    if lift_bound.is_empty() { String::new() } else { format!(", bound to lift-bound apertures {lift_bound:?} (carried, ignored by the rules)") }
                ));
                self.sensors.push(Sensor { lo_mm, hi_mm, apertures, exit_delay_ticks });
                self.provenance.push(format!("interiors[{i}].proximity_sensors[{id}]"));
            }
        }
        Ok(())
    }
    fn links(&mut self) -> Result<()> {
        let m = self.model;
        // Every `door` unit's qualifying rigs; a rig qualifying for two refuses a link that resolves to it.
        let door_units: Vec<(usize, u32)> = m.aperture_unit.iter().enumerate().filter_map(|(a, u)| u.filter(|u| m.doors[*u].is_some()).map(|u| (u, a as u32))).collect();
        let doors_of_rig = |r: usize| -> Vec<u32> { door_units.iter().filter(|(u, _)| m.doors[*u].as_ref().unwrap().qualifying.contains(&r)).map(|(_, a)| *a).collect() };
        let records: BTreeMap<String, &J> = crate::sim_pack::instance_records(self.scene);
        let mut out: Vec<Link> = vec![];
        for &(u, source) in &door_units {
            let d = m.doors[u].as_ref().unwrap();
            for &r in &d.qualifying {
                let rig = &m.rigs[r];
                let Some(record) = records.get(&rig.id) else { continue };
                for l in arr(&record["item_port_links"]) {
                    let (ss, port, ts) = (l["source_slot"].as_str().unwrap_or_default(), l["target_port"].as_str().unwrap_or_default(), l["target_slot"].as_str().unwrap_or_default());
                    let what = format!("door link {} {ss} → port {port} {ts}", self.pack.apertures[source as usize].id);
                    // `CollectDoors` gives a door interaction its rig's links only from a valid door record
                    // (`SCExploration.cpp:177`): a generic door without one sends none; it stays a target (review round 4,
                    // Astra finding 8).
                    if rig.door.is_none() {
                        self.report.push(format!("{what}: dropped (its door has no door record, so the runtime carries no link)"));
                        continue;
                    }
                    let on = match door_verb(ss) {
                        Some(3) | None => {
                            self.report.push(format!("{what}: dropped (a toggle or non-door source slot, as the runtime skips it)"));
                            continue;
                        }
                        Some(v) => v,
                    };
                    let Some(verb) = door_verb(ts) else {
                        self.report.push(format!("{what}: dropped (target slot is no door verb)"));
                        continue;
                    };
                    // The runtime keys a child by its slash-joined port path (`SCCargoRecords::PortKey`) and looks the target
                    // port up as written, an FString key (case-insensitive): a nested port `bay/hatch` included (review round 3,
                    // Astra finding 6).
                    let Some(item) = self.port_instance(port) else {
                        self.report.push(format!("{what}: dropped (no item on that port)"));
                        continue;
                    };
                    let Some(target_rig) = m.rigs.iter().position(|x| x.id == item) else {
                        self.report.push(format!("{what}: dropped (the item {item} has no rig)"));
                        continue;
                    };
                    let targets = doors_of_rig(target_rig);
                    ensure!(targets.len() <= 1, "{what}: the target rig {item} qualifies for door apertures {targets:?} (WP-F8 §3.2, finding r33-5)");
                    let Some(&target) = targets.first() else {
                        self.report.push(format!("{what}: dropped (the item {item} is no door aperture)"));
                        continue;
                    };
                    self.report.push(format!("{what}: {source} on {on} → {target} verb {verb}"));
                    out.push(Link { source, on, target, verb });
                }
            }
        }
        out.sort_by_key(|l| l.source);
        // Targets one order reaches by two paths (§6.2's once-per-order rule).
        let mut graph: BTreeMap<(u32, u8), Vec<u32>> = BTreeMap::new();
        for l in &out {
            graph.entry((l.source, l.on)).or_default().push(l.target);
        }
        for ((s, on), targets) in &graph {
            let mut seen = BTreeSet::new();
            let mut stack = targets.clone();
            while let Some(t) = stack.pop() {
                if !seen.insert(t) {
                    self.report.push(format!("door link: an order {on} on {s} reaches {t} by two paths"));
                    continue;
                }
                stack.extend(graph.get(&(t, *on)).cloned().unwrap_or_default());
            }
        }
        for l in &out {
            self.provenance.push(format!("item_port_links of aperture {} (SInteractionLinkParams.vehicleItemPortInteractionLinks)", l.source));
        }
        self.links = out;
        Ok(())
    }
    fn player_clip_names(&self) -> BTreeSet<String> {
        let mut names = BTreeSet::new();
        for c in arr(&self.scene["interiors"]) {
            for p in arr(&c["placements"]) {
                for a in arr(&p["ladder"]["motion"]["actions"]) {
                    if let Some(n) = a["layers"][0]["animation"].as_str() {
                        names.insert(n.to_ascii_lowercase());
                    }
                }
            }
        }
        for c in arr(&self.scene["children"]) {
            for f in arr(&c["seat"]["user_fragments"]) {
                if f["look_layer"] == true {
                    continue;
                }
                if let Some(l) = arr(&f["layers"]).iter().find(|l| l["layer"].as_f64() == Some(0.))
                    && let Some(n) = l["animation"].as_str()
                {
                    names.insert(n.to_ascii_lowercase());
                }
            }
        }
        names
    }
    fn ladders(&mut self, player: &PlayerClips) -> Result<()> {
        let m = self.model;
        for (i, container) in arr(&self.scene["interiors"]).iter().enumerate() {
            for p in arr(&container["placements"]) {
                let lad = &p["ladder"];
                if !lad.is_object() {
                    continue;
                }
                let entity = p["entity_id"].as_str().context("a ladder without entity_id")?.to_owned();
                let what = format!("ladder {entity}");
                let (def, config) = (&lad["definition"], &lad["motion"]["config"]);
                let walk = &config["animationParams"]["animationOffsets"][0];
                let movement = &config["movementParams"];
                let n = |o: &J, k: &str| o[k].as_f64().with_context(|| format!("{what}: {k} missing"));
                let b = |o: &J, k: &str| o[k].as_bool().unwrap_or(false);
                let len = |o: &J, k: &str| -> Result<u32> { convert::unsigned(n(o, k)?, 6, &format!("{what}: {k}")) };
                let angle = |k: &str| -> Result<u32> {
                    // 0 disables the test (the runtime's ≤ 0); a negative record value is written as 0 (Declared).
                    let v = n(def, k)?;
                    if v <= 0. { Ok(0) } else { convert::unsigned(v, 6, &format!("{what}: {k}")) }
                };
                let end = |at: &str| -> Result<LadderEnd> {
                    let r = &def[format!("autoMountableRadiusParametersAt{at}")];
                    Ok(LadderEnd {
                        radius_walking_um: len(r, "radiusWhenWalking")?,
                        radius_running_um: len(r, "radiusWhenRunning")?,
                        radius_offset_um: len(r, "radiusOffset")?,
                        approach_angle_udeg: angle(&format!("approachAngleAt{at}"))?,
                        facing_angle_udeg: angle(&format!("facingAngleAt{at}"))?,
                        remount_delay_ticks: ticks_up(n(def, &format!("remountDelayAt{at}"))?, &format!("{what}: remountDelayAt{at}"))?,
                    })
                };
                let action = |state: &str| -> Result<(&J, f32)> {
                    let a = arr(&lad["motion"]["actions"]).iter().find(|a| a["state"].as_str() == Some(state)).with_context(|| format!("{what}: no {state} action (a Phase 1 contract: every clip of §3.6)"))?;
                    let layer = &a["layers"][0];
                    Ok((layer, layer["speed"].as_f64().unwrap_or(1.) as f32))
                };
                let (climb_layer, climb_speed) = action("climb")?;
                ensure!(climb_speed == 0., "{what}: its climb loop plays at speed {climb_speed}; the runtime samples it by height (speed 0)");
                let climb = player.get(climb_layer["animation"].as_str().unwrap_or_default(), &format!("{what}: climb"))?;
                let rise = to_pack_vec(root_delta(climb).0).z;
                let mut clips = Vec::with_capacity(9);
                for state in LADDER_CLIPS {
                    let (layer, speed) = action(state)?;
                    let name = layer["animation"].as_str().unwrap_or_default();
                    let c = player.get(name, &format!("{what}: {state}"))?;
                    let (t, r) = root_delta(c);
                    let t = to_pack_vec(t);
                    let duration_ticks = played_ticks(c.duration, speed, &format!("{what}: {state} ({name})"))?;
                    self.report.push(format!("{what}: {state} = {name} D={} s speed={speed} ticks={duration_ticks} Δ={:.3?} m", c.duration, t.to_array()));
                    clips.push(LadderClip {
                        displacement_um: [um(t.x, &what)?, um(t.y, &what)?, um(t.z, &what)?],
                        rotation: quat(to_pack_rot(r), &format!("{what}: {state}"))?,
                        duration_ticks,
                    });
                }
                // Origin at the bottom, axis up, facing: the placement's transform in its container's frame.
                let pose = m.containers.get(i).copied().context("no container frame")? * mat(&p["transform"])?;
                let reflect = M::from_cols(V::Y.extend(0.), V::X.extend(0.), V::Z.extend(0.), glam::DVec4::W);
                let rot = Q::from_mat3(&ortho(DMat3::from_mat4(pose) * DMat3::from_mat4(reflect)));
                let ladder = Ladder {
                    entity: entity.clone(),
                    origin_mm: mm(pose.transform_point3(V::ZERO), &what)?,
                    rotation: quat(rot, &what)?,
                    height_um: len(def, "height")?,
                    auto_mountable: b(def, "autoMountable"),
                    bottom: end("Bottom")?,
                    top: end("Top")?,
                    player_horizontal_offset_um: len(&config["animationParams"], "playerHorizontalOffset")?,
                    mount_climb_from_bottom_um: len(walk, "mountClimbDistanceFromBottom")?,
                    stop_climb_from_bottom_um: len(walk, "stopClimbDistanceFromBottom")?,
                    stop_climb_from_top_back_um: len(walk, "stopClimbDistanceFromTopBack")?,
                    stop_climb_from_top_left_um: len(walk, "stopClimbDistanceFromTopLeft")?,
                    stop_climb_from_top_right_um: len(walk, "stopClimbDistanceFromTopRight")?,
                    exit_back: b(def, "directionAtTopIncludesBack"),
                    exit_left: b(def, "directionAtTopIncludesLeft"),
                    exit_right: b(def, "directionAtTopIncludesRight"),
                    speed_up: len(movement, "movementSpeedUpwards")?,
                    speed_down: len(movement, "movementSpeedDownwards")?,
                    sprint_up_scale: len(movement, "movementSprintUpSpeedScale")?,
                    sprint_down_scale: len(movement, "movementSprintDownSpeedScale")?,
                    acceleration: len(movement, "movementAcceleration")?,
                    inertia_decay_rate: len(movement, "movementInertiaDecayRate")?,
                    ignore_static_collisions: b(def, "userIgnoreStaticCollisions"),
                    travel_ppm: len(walk, "animationTravelDistance")?,
                    climb_rise_um: u32::try_from(um(rise, &what)?).map_err(|_| anyhow::anyhow!("{what}: the climb loop falls ({rise} m)"))?,
                    clips: clips.try_into().expect("nine clips"),
                };
                self.report.push(format!(
                    "{what}: height {} µm, autoMountable {}, exits back/left/right {}/{}/{}, radii bottom {:?} top {:?}, climb rise {} µm over {} ppm rungs, origin {:?}",
                    ladder.height_um, ladder.auto_mountable, ladder.exit_back, ladder.exit_left, ladder.exit_right, ladder.bottom, ladder.top, ladder.climb_rise_um, ladder.travel_ppm, ladder.origin_mm
                ));
                self.ladders.push(ladder);
                self.provenance.push(format!("interiors[{i}].placements[{entity}].ladder (LadderComponentParams, LadderConfig)"));
            }
        }
        Ok(())
    }
    fn seats(&mut self, player: &PlayerClips) -> Result<Vec<String>> {
        let mut omitted = vec![];
        let m = self.model;
        let children = arr(&self.scene["children"]);
        'seat: for (pose_index, pose) in self.pack.poses.iter().enumerate() {
            if pose.kind != uc_pack::PoseKind::Seat {
                continue;
            }
            let what = format!("seat {}", pose.id);
            // The seat instance: `child/<i>:<entity>/<bone>`.
            let child: usize = pose.id.strip_prefix("child/").and_then(|r| r.split(':').next()).and_then(|i| i.parse().ok()).with_context(|| format!("{what}: not a child seat"))?;
            let c = &children[child];
            let seat = &c["seat"];
            let known_role = seat["can_drive"].is_boolean() || c["item_type"].as_str().is_some_and(|kind| {
                ["TurretBase", "UtilityTurret"].iter().any(|ty| kind.eq_ignore_ascii_case(ty))
            });
            if !known_role {
                omitted.push(format!("{what}: omitted (no driver or crew role)"));
                continue;
            }

            let template_free = seat["animation_based_transition"] == true
                && seat["transition_template"].as_str().is_none_or(str::is_empty)
                && seat["control_template"].as_str().is_none_or(str::is_empty);
            let body_fragments = |state: &'static str| arr(&seat["user_fragments"]).iter().filter(move |f| {
                f["look_layer"] != true && seat_name(&f["state"]).is_some_and(|s| s.eq_ignore_ascii_case(state))
            });
            let candidates = children.iter().flat_map(|x| arr(&x["seat_access"]["entrances"]).iter().map(move |e| (x, e)))
                .filter(|(_, e)| e["seat_port_path"] == c["port_path"]);
            let mut reason = "no seat access entrance for its port with a supported gravity route".to_owned();
            'route: for (access, entrance) in candidates {
                let Some((enter, exit)) = usable_entrance(m, access, entrance, &seat["attachment"]) else { continue };
                let tags = |k: &str| -> Vec<String> { entrance[k]["fragment_tags"].as_str().unwrap_or_default().split('+').filter(|t| !t.is_empty()).map(str::to_owned).collect() };
                let (enter_tags, exit_tags) = (tags("enter"), tags("exit"));
                let action = |state: &'static str| -> Option<(String, f32)> {
                    body_fragments(state).find_map(|f| {
                        let query: Vec<&str> = arr(&f["query_frag_tags"]).iter().filter_map(|t| t.as_str()).collect();
                        let path = match state {
                            "Enter" => Some(&enter_tags),
                            "Exit" => Some(&exit_tags),
                            _ => None,
                        };
                        if let Some(p) = path
                            && (query.len() != p.len() + if template_free { 1 } else { 2 }
                                || !p.iter().all(|t| query.iter().any(|q| q.eq_ignore_ascii_case(t))))
                        {
                            return None;
                        }
                        let layer = arr(&f["layers"]).iter().find(|l| l["layer"].as_f64() == Some(0.))?;
                        let animation = layer["animation"].as_str().filter(|a| !a.is_empty() && !a.eq_ignore_ascii_case("None"))?;
                        let speed = layer["speed"].as_f64().unwrap_or(1.) as f32;
                        (speed.is_finite() && speed > 0.).then(|| (animation.to_owned(), speed))
                    })
                };
                // Template-free seats can keep the body still during all four intermediate phases.
                let plays_nothing = |state: &'static str| -> bool {
                    let mut fragments = body_fragments(state).peekable();
                    (template_free && fragments.peek().is_none()) || fragments.any(|f| {
                        let clip = arr(&f["layers"]).iter().find(|l| l["layer"].as_f64() == Some(0.)).and_then(|l| l["animation"].as_str());
                        clip.is_none_or(|a| a.is_empty() || a.eq_ignore_ascii_case("None"))
                    })
                };
                let is_idle = |f: &&J| seat_name(&f["state"]).is_some_and(|s| s.eq_ignore_ascii_case("Idle"));
                let mut idles = arr(&seat["user_fragments"]).iter().filter(is_idle);
                let look_only_idle = idles.clone().any(|f| f["look_layer"] == true)
                    && !idles.any(|f| f["look_layer"] != true);
                let deploy_action = !exit.deploy;
                let retract_action = !enter.retract || deploy_action; // Also undoes Deploy after a blocked exit.
                let needs_idle = !(look_only_idle && action("Select").is_some());
                for (state, needed) in [("Retract", retract_action), ("Idle", needs_idle), ("Deploy", deploy_action)] {
                    if needed && action(state).is_none() && (state == "Idle" || !template_free || !plays_nothing(state)) {
                        reason = format!("no {state} action with a positive speed");
                        continue 'route;
                    }
                }
                let mut body = BTreeMap::new();
                for state in ["Enter", "Select", "Deselect", "Exit"] {
                    if action(state).is_none() && matches!(state, "Select" | "Deselect") && plays_nothing(state) {
                        let still = (V::ZERO, Q::IDENTITY);
                        body.insert(state, (uc_pack::interior::bounds::PLAYED_TICKS.0, "nothing".to_owned(), PlayerClip { duration: 0., start: still, end: still }));
                        continue;
                    }
                    let Some((name, speed)) = action(state) else {
                        reason = format!("no {state} action with a positive speed");
                        continue 'route;
                    };
                    let clip = player.get(&name, &format!("{what}: {state}"))?;
                    body.insert(state, (played_ticks(clip.duration, speed, &format!("{what}: {state} ({name})"))?, name, clip.clone()));
                }
                // Rig-timed: the SeatState fragment's Retract and Deploy on the seat and dashboard rigs at speed 1.
                let seat_rig = m.rigs.iter().position(|r| r.id.starts_with(&format!("child/{child}:")));
                let dash_port = entrance["dashboard_port"].as_str().filter(|d| !d.is_empty()).or(seat["dashboard"]["port"].as_str());
                let dash_rig = dash_port.and_then(|d| {
                    let mut path: Vec<J> = arr(&c["port_path"]).to_vec();
                    path.pop();
                    path.push(J::from(d));
                    m.ports.get(&serde_json::to_string(&path).ok()?).and_then(|id| m.rigs.iter().position(|r| &r.id == id))
                });
                let mut rig_ticks = |tag: &str, plays: bool| -> Result<Option<(u32, String)>> {
                    if !plays && enter.rest_tag() != Some(tag) {
                        return Ok(Some((0, String::new())));
                    }
                    let mut ticks = 0u64;
                    let mut from = vec![];
                    for r in [seat_rig, dash_rig].into_iter().flatten() {
                        match crate::sim_pack::seat_rig_playback(m, r, tag)? {
                            SeatPlayback::Unanimated => {}
                            SeatPlayback::MissingOption => {
                                reason = format!("no SeatState option plays {tag} on rig {}", m.rigs[r].id);
                                return Ok(None);
                            }
                            SeatPlayback::Played { ticks: played, clips } => {
                                ticks = ticks.max(played);
                                from.push(format!("{} [{clips}]", m.rigs[r].id));
                            }
                        }
                    }
                    ensure!(
                        ticks <= u64::from(uc_pack::interior::bounds::DOOR_TICKS),
                        "{what}: {tag} plays {ticks} ticks, beyond the {} a seat's rig-timed action admits (WP-F8 §3.4, implementation note i8)",
                        uc_pack::interior::bounds::DOOR_TICKS
                    );
                    Ok(Some(if plays { (ticks as u32, from.join(", ")) } else { (0, String::new()) }))
                };
                let Some((retract_ticks, retract_from)) = rig_ticks("Retract", retract_action || !exit.retract)? else { continue 'route };
                let Some((deploy_ticks, deploy_from)) = rig_ticks("Deploy", !enter.deploy || deploy_action)? else { continue 'route };
                // Compose the exit at the initial attachment before rounding to micrometres.
                let (t, r) = root_delta(&body["Exit"].2);
                let frame = m.seat_frames.get(&pose.id).copied().with_context(|| format!("{what}: no attachment frame"))?;
                let basis = DMat3::from_mat4(frame);
                let d = to_pack_vec(t);
                let end = frame.transform_point3(V::ZERO) + basis * d;
                let rotation = Q::from_mat3(&ortho(basis)) * to_pack_rot(r);
                let exit_position_um = [um(end.x, &what)?, um(end.y, &what)?, um(end.z, &what)?];
                let row = Seat {
                    pose: pose_index as u32,
                    enter_ticks: body["Enter"].0,
                    retract_ticks,
                    select_ticks: body["Select"].0,
                    deselect_ticks: body["Deselect"].0,
                    deploy_ticks,
                    exit_ticks: body["Exit"].0,
                    exit_position_um,
                    exit_rotation: quat(rotation, &what)?,
                };
                self.report.push(format!(
                    "{what}: entrance {} enter {} ({}) retract {} ({retract_from}) select {} ({}) deselect {} ({}) deploy {} ({deploy_from}) exit {} ({}); exit end {:?} µm",
                    entrance["name"].as_str().unwrap_or_default(),
                    row.enter_ticks,
                    body["Enter"].1,
                    row.retract_ticks,
                    row.select_ticks,
                    body["Select"].1,
                    row.deselect_ticks,
                    body["Deselect"].1,
                    row.deploy_ticks,
                    row.exit_ticks,
                    body["Exit"].1,
                    row.exit_position_um
                ));
                self.seats.push(row);
                self.provenance.push(format!("children[{child}].seat, seat_access {}", entrance["name"].as_str().unwrap_or_default()));
                continue 'seat;
            }
            omitted.push(format!("{what}: omitted ({reason})"));
        }
        let _ = CloseMode::None;
        self.report.extend(omitted.iter().cloned());
        Ok(omitted)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn a_vehicle_grid_is_converted_once_into_the_pack_basis() {
        // The C2's record: (0, 0, −9.8100004196167) m/s², not inheriting.
        let r = json!({ "__record_name": "EntityClassDefinition.Ship", "Components": [{ "__type": "VehicleComponentParams",
            "physicsGrid": { "gravity": { "x": 0.5, "y": -1.25, "z": -9.8100004196167 }, "inheritGravity": false } }] });
        let g = vehicle_grid(&r).unwrap();
        assert_eq!(g.gravity_um_s2, [-1_250_000, 500_000, -9_810_000]);
        assert!(!g.inherit && g.extent.is_none());
        let none = json!({ "__record_name": "x", "Components": [{ "__type": "VehicleComponentParams" }] });
        assert!(format!("{:#}", vehicle_grid(&none).unwrap_err()).contains("physicsGrid: missing"));
    }

    #[test]
    fn an_environment_grid_keeps_the_extractors_values_and_refuses_a_sphere() {
        use uc_pack::world::{Extent, Grid as W, Provenance};
        let w = |extent| W { id: "g".into(), gravity_um_s2: [0, 0, -9_810_000], inherit_gravity: false, extent, extent_provenance: Provenance::Sourced, note: 0 };
        let b = from_world_grid(&w(Extent::Box { min_um: [250, 0, 0], max_um: [3_000_750, 1_001_000, 5] }), "e").unwrap();
        assert_eq!(b.extent, Some(GridBox { min_um: [250, 0, 0], max_um: [3_000_750, 1_001_000, 5] }));
        assert_eq!(from_world_grid(&w(Extent::WholeFrame), "e").unwrap().extent, None);
        let e = from_world_grid(&w(Extent::Sphere { radius_um: 7 }), "env.socpak").unwrap_err().to_string();
        assert!(e.contains("env.socpak: its grid is a sphere"), "{e}");
    }

    /// The runtime's `ActionClock × Speed ≥ Duration` with a binary32 clock advanced by `float(1/60)` a frame
    /// (`SCSeatRuntime.cpp:842`, `:873`): the frame it ends on, for §12's declared one-tick difference.
    fn runtime_frames(d: f32, s: f32) -> u32 {
        let dt = 1.0f32 / 60.0;
        let mut clock = 0f32;
        let mut frame = 0;
        while clock * s < d {
            clock += dt;
            frame += 1;
        }
        frame
    }

    #[test]
    fn played_clip_ticks_are_the_exact_ceiling_one_tick_ahead_of_the_runtimes_float_clock() {
        // A sparse clip with keys at frames 0 and 30 at 30 fps: D = 1 s (WP-F8 §10, finding r36-a5, r37-a2).
        assert_eq!(played_ticks(1.0, 1.0, "t").unwrap(), 60);
        assert_eq!(played_ticks(1.0, 0.5, "t").unwrap(), 120);
        assert_eq!((runtime_frames(1.0, 1.0), runtime_frames(1.0, 0.5)), (61, 121));
        // Position keys to frame 30 and rotation keys to frame 45 at 30 fps: D = 1.5 s, 90 ticks.
        assert_eq!(played_ticks(1.5, 1.0, "t").unwrap(), 90);
        // A binary32 D whose exact 60 D is an integer, and the next binary32 above it.
        assert_eq!(played_ticks(0.75, 1.0, "t").unwrap(), 45);
        assert_eq!(played_ticks(f32::from_bits(0.75f32.to_bits() + 1), 1.0, "t").unwrap(), 46);
        // Speed 0 refused by name.
        assert!(played_ticks(1.0, 0.0, "seat x: Exit").unwrap_err().to_string().contains("not positive"));
    }

    #[test]
    fn seconds_round_up_to_ticks_exactly() {
        assert_eq!(ticks_up(0.5, "t").unwrap(), 30);
        assert_eq!(ticks_up(4.0, "t").unwrap(), 240);
        assert_eq!(ticks_up(f64::from(0.1f32), "t").unwrap(), 7); // 0.100000001490116 s × 60 = 6.0000001 → 7
        assert_eq!(ticks_up(0.0, "t").unwrap(), 0);
        assert!(ticks_up(-1.0, "t").is_err());
    }

    #[test]
    fn stop_slots_and_door_verbs_are_the_networks() {
        assert_eq!(stop_slot("From Elevator call 2"), Some(2));
        assert_eq!(stop_slot("Request descent from 0"), Some(0));
        assert_eq!(stop_slot("From Elevator call x"), None);
        assert_eq!((door_verb("Open"), door_verb("CloseSelf"), door_verb("Toggle"), door_verb("DoorOpen")), (Some(1), Some(2), Some(3), None));
    }
}

#[cfg(test)]
#[path = "interior_data_tests.rs"]
mod writer_tests;
