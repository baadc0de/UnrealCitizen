//! The `flight` section (WP-F2, `docs/work-packages/WP-F2-flight-data.md`): a ship's flight, aerodynamic and quantum
//! records read from DataCore and its vehicle XML, joined through the hull's default loadout as WP-N3 did
//! (`docs/pu/data-inventory.md` §1–2). Nothing is defaulted: a missing record field is an error naming the ship and
//! the path. Values become fixed-point integers (round half away from zero from the record's value widened to f64);
//! record vectors `(x, y, z)` (X right, Y forward, Z up) are stored in the pack frame as `(y, x, z)`.
//!
//! Flight schema 2 (WP-F5 §5.2): every other leaf the client's flight model reads from the controller, its aero
//! surfaces, fitted thrusters and afterburner capacitor records, as `f32` bits ([`JsonSource`] under
//! `uc_pack::flight::ext`'s paths). Thruster fuel burn authored in micro units is converted to standard units. The Z rows are checked here and not stored: `modifiers` and
//! `modifiersLegacy` must be the zero reference, each thruster's `gimbalInteractionStateOverrides` empty
//! (`flight_inventory.rs`).
use crate::Session;
use anyhow::{Context, Result, bail, ensure};
use serde_json::Value as J;
use starbreaker_cryxml::Element;
use std::collections::{BTreeMap, BTreeSet, VecDeque};
use uc_pack::flight::ext::{FlightExt, IfcsExt, Leaves, List, Source, SurfaceExt, ThrusterExt};
use uc_pack::flight::{
    Aero, AeroSurface, Afterburner, Direction, Flight, Ifcs, Quantum, QuantumProfile, Thruster,
};

/// What [`JsonSource`] resolves a record reference with (the session, or a test's table).
pub trait Records {
    fn record(&self, guid: &str) -> Result<J>;
}
impl Records for Session {
    fn record(&self, guid: &str) -> Result<J> {
        self.datacore_record(guid)
    }
}

/// A DataCore record's JSON as flight schema 2's [`Source`]: each value at its `.`-separated path, or an error naming
/// the context and the path. A floating value must be an `f32` widened exactly (the record's own bits) and finite;
/// DataCore's JSON writes a non-finite float as `null`, which reads as missing.
pub struct JsonSource<'a, R: Records> {
    pub records: &'a R,
    pub root: J,
    pub ctx: String,
}
impl<'a, R: Records> JsonSource<'a, R> {
    pub fn new(records: &'a R, root: J, ctx: impl Into<String>) -> Self {
        JsonSource { records, root, ctx: ctx.into() }
    }
    fn at(&self, path: &str) -> Result<&J> {
        at(&self.root, path, &self.ctx)
    }
    fn bits(&self, v: &J, path: &str) -> Result<u32> {
        let x = v.as_f64().with_context(|| format!("{}: {path} is not a number", self.ctx))?;
        let f = x as f32;
        ensure!(f.is_finite() && f64::from(f) == x, "{}: {path} = {x} is not a finite f32", self.ctx);
        Ok(f.to_bits())
    }
}
impl<R: Records> Source for JsonSource<'_, R> {
    fn scalar(&mut self, path: &str) -> Result<u32> {
        let v = self.at(path)?;
        self.bits(v, path)
    }
    fn vector<const N: usize>(&mut self, path: &str) -> Result<[u32; N]> {
        let v = self.at(path)?;
        let mut out = [0; N];
        for (i, axis) in ["x", "y", "z"].into_iter().take(N).enumerate() {
            let c = v.get(axis).filter(|c| !c.is_null()).with_context(|| format!("{}: missing {path}.{axis}", self.ctx))?;
            out[i] = self.bits(c, &format!("{path}.{axis}"))?;
        }
        Ok(out)
    }
    fn int(&mut self, path: &str) -> Result<i64> {
        self.at(path)?.as_i64().with_context(|| format!("{}: {path} is not an integer", self.ctx))
    }
    fn flag(&mut self, path: &str) -> Result<bool> {
        self.at(path)?.as_bool().with_context(|| format!("{}: {path} is not a boolean", self.ctx))
    }
    fn flags(&mut self, path: &str) -> Result<Vec<bool>> {
        let ctx = &self.ctx;
        self.at(path)?
            .as_array()
            .with_context(|| format!("{ctx}: {path} is not a list"))?
            .iter()
            .map(|b| b.as_bool().with_context(|| format!("{ctx}: {path} holds a non-boolean")))
            .collect()
    }
    fn text(&mut self, path: &str) -> Result<String> {
        Ok(self.at(path)?.as_str().with_context(|| format!("{}: {path} is not text", self.ctx))?.to_owned())
    }
    fn curve(&mut self, path: &str) -> Result<(bool, Vec<[u32; 2]>)> {
        let c = self.at(path)?;
        let lut = at(c, "useLUT", &format!("{}: {path}", self.ctx))?
            .as_bool()
            .with_context(|| format!("{}: {path}.useLUT is not a boolean", self.ctx))?;
        let points = at(c, "points", &format!("{}: {path}", self.ctx))?
            .as_array()
            .with_context(|| format!("{}: {path}.points is not a list", self.ctx))?
            .iter()
            .enumerate()
            .map(|(i, p)| {
                let at = |axis: &str| -> Result<u32> {
                    let v = p.get(axis).filter(|v| !v.is_null()).with_context(|| format!("{}: missing {path}.points[{i}].{axis}", self.ctx))?;
                    self.bits(v, &format!("{path}.points[{i}].{axis}"))
                };
                Ok([at("x")?, at("y")?])
            })
            .collect::<Result<Vec<_>>>()?;
        Ok((lut, points))
    }
    fn reference(&mut self, path: &str) -> Result<(String, Box<Self>)> {
        let guid = self.text(path)?;
        ensure!(!zero_guid(&guid), "{}: {path} is the zero reference", self.ctx);
        let record = self.records.record(&guid).with_context(|| format!("{}: {path} {guid} does not resolve", self.ctx))?;
        let ctx = format!("{}: {path} {guid}", self.ctx);
        Ok((guid, Box::new(JsonSource::new(self.records, record, ctx))))
    }
}

fn zero_guid(guid: &str) -> bool {
    guid.chars().all(|c| c == '0' || c == '-')
}

/// The Z rows (WP-F5 §5.2): checked at extraction and not stored.
fn zero_reference(v: &J, path: &str, ctx: &str) -> Result<()> {
    let guid = text(v, path, ctx)?;
    if !zero_guid(guid) {
        bail!("{ctx}: {path} is {guid}, not the zero reference: its record is not understood (WP-F5 §5.2, Z)");
    }
    Ok(())
}
fn empty_array(v: &J, path: &str, ctx: &str) -> Result<()> {
    let a = at(v, path, ctx)?.as_array().with_context(|| format!("{ctx}: {path} is not a list"))?;
    if !a.is_empty() {
        bail!("{ctx}: {path} holds {} elements; its element type is not classified (WP-F5 §5.2, Z)", a.len());
    }
    Ok(())
}

/// Flight schema 2's extension from the controller's `IFCSParams`, its aero surfaces in schema 1's order and the fitted
/// thrusters' `SCItemThrusterParams` in schema 1's order. Exposed for the writer's synthetic tests.
pub fn extension<R: Records>(records: &R, ifcs: &J, thrusters: &[J], ctx: &str) -> Result<FlightExt> {
    use crate::flight_inventory::{AERO_SURFACE, IFCS, RecordType, THRUSTER, check_instance};
    zero_reference(ifcs, "modifiers", ctx)?;
    zero_reference(ifcs, "modifiersLegacy", ctx)?;
    let controller = IfcsExt::extract(&mut JsonSource::new(records, ifcs.clone(), ctx), "")?;
    let surface_records = at(ifcs, "aeroSurfaces", ctx)?
        .as_array()
        .with_context(|| format!("{ctx}: aeroSurfaces is not a list"))?;
    let surfaces = surface_records
        .iter()
        .enumerate()
        .map(|(i, s)| SurfaceExt::extract(&mut JsonSource::new(records, s.clone(), format!("{ctx}: aeroSurfaces[{i}]")), ""))
        .collect::<Result<Vec<_>>>()?;
    // Every record is the layout its inventory names (WP-F5 §5.2; code review r1): each container, polymorphic members
    // included, holds the concrete type its row expands, so a member of another type is refused rather than read
    // through a leaf the two types share; and every row is present.
    let layouts = |t: &RecordType, record: &J, what: &str| -> Result<()> {
        let problems = check_instance(t, record);
        ensure!(problems.is_empty(), "{what}: {}", problems.join("; "));
        Ok(())
    };
    layouts(&IFCS, ifcs, ctx)?;
    for (i, s) in surface_records.iter().enumerate() {
        layouts(&AERO_SURFACE, s, &format!("{ctx}: aeroSurfaces[{i}]"))?;
    }
    let thruster_ext = thrusters
        .iter()
        .enumerate()
        .map(|(i, t)| {
            let tctx = format!("{ctx}: thruster {i}");
            empty_array(t, "gimbalInteractionStateOverrides", &tctx)?;
            let mut source = JsonSource::new(records, t.clone(), tctx);
            if let Some(fuel) = source.root.get_mut("fuelBurnRatePer10KNewtonRN").filter(|fuel| fuel["__type"] == "SMicroResourceUnit") {
                let micro = fuel["microResourceUnits"].as_i64()
                    .and_then(|n| i32::try_from(n).ok()).filter(|n| *n >= 0)
                    .with_context(|| format!("{}: fuelBurnRatePer10KNewtonRN.microResourceUnits must be a non-negative Int32", source.ctx))?;
                // The pack's unit is standard resources. One standard unit is a million micro units
                // (StarCitizen.exe 4.10.201.48085 sub_1427a7190).
                let standard = (f64::from(micro) / 1e6) as f32;
                *fuel = serde_json::json!({ "__type": "SStandardResourceUnit", "standardResourceUnits": f64::from(standard) });
            }
            let ext = ThrusterExt::extract(&mut source, "")?;
            layouts(&THRUSTER, &source.root, &source.ctx)?;
            Ok(ext)
        })
        .collect::<Result<Vec<_>>>()?;
    Ok(FlightExt { ifcs: controller, surfaces: List(surfaces), thrusters: List(thruster_ext) })
}

/// The value at a `.`-separated path, or an error naming the ship, the record and the path.
pub(crate) fn at<'a>(v: &'a J, path: &str, ctx: &str) -> Result<&'a J> {
    let mut cur = v;
    for key in path.split('.') {
        cur = cur
            .get(key)
            .filter(|x| !x.is_null())
            .with_context(|| format!("{ctx}: missing {path}"))?;
    }
    Ok(cur)
}
fn num(v: &J, path: &str, ctx: &str) -> Result<f64> {
    at(v, path, ctx)?
        .as_f64()
        .with_context(|| format!("{ctx}: {path} is not a number"))
}
fn text<'a>(v: &'a J, path: &str, ctx: &str) -> Result<&'a str> {
    at(v, path, ctx)?
        .as_str()
        .with_context(|| format!("{ctx}: {path} is not text"))
}
/// `value × scale`, rounded half away from zero (`f64::round`), as an exact integer.
fn fixed(value: f64, scale: f64, what: &str) -> Result<i64> {
    let q = (value * scale).round();
    ensure!(
        q.is_finite() && q.abs() < 9.0e18,
        "{what}: {value} out of range"
    );
    Ok(q as i64)
}
pub(crate) fn scaled(v: &J, path: &str, scale: f64, ctx: &str) -> Result<i64> {
    fixed(num(v, path, ctx)?, scale, &format!("{ctx}: {path}"))
}
/// A record `Vec3` in record order.
fn vec3(v: &J, path: &str, scale: f64, ctx: &str) -> Result<[i64; 3]> {
    let o = at(v, path, ctx)?;
    Ok([
        scaled(o, "x", scale, &format!("{ctx}: {path}"))?,
        scaled(o, "y", scale, &format!("{ctx}: {path}"))?,
        scaled(o, "z", scale, &format!("{ctx}: {path}"))?,
    ])
}
/// A record `Vec3` mapped to the pack frame: `(x, y, z)` → `(y, x, z)`.
fn pack3(v: &J, path: &str, scale: f64, ctx: &str) -> Result<[i64; 3]> {
    let [x, y, z] = vec3(v, path, scale, ctx)?;
    Ok([y, x, z])
}
pub(crate) fn component<'a>(record: &'a J, kind: &str, ctx: &str) -> Result<&'a J> {
    record["Components"]
        .as_array()
        .and_then(|c| c.iter().find(|c| c["__type"] == kind))
        .with_context(|| format!("{ctx}: no {kind} component"))
}
pub(crate) fn record_name(record: &J) -> String {
    record["__record_name"]
        .as_str()
        .unwrap_or_default()
        .trim_start_matches("EntityClassDefinition.")
        .to_owned()
}

/// An axis token of a port's flags (`+X`, `-z`: authored in either case; record frame) as a pack direction.
pub fn direction(token: &str) -> Option<Direction> {
    Some(match token.to_ascii_uppercase().as_str() {
        "+Y" => Direction::PosX,
        "-Y" => Direction::NegX,
        "+X" => Direction::PosY,
        "-X" => Direction::NegY,
        "+Z" => Direction::PosZ,
        "-Z" => Direction::NegZ,
        _ => return None,
    })
}
/// A port's thruster and its `SCItemThrusterParams` (flight schema 2 reads its other leaves).
fn thruster(port: &str, flags: &str, item: &J, ctx: &str) -> Result<(Thruster, J)> {
    let ctx = format!("{ctx}: thruster port {port}");
    let t = component(item, "SCItemThrusterParams", &ctx)?;
    // Tokens are authored in either case (the C2's `-y retro`, the Golem's `-Y retro`).
    let lower = flags.to_ascii_lowercase();
    let tokens: Vec<&str> = lower.split_whitespace().collect();
    Ok((Thruster {
        port: port.to_owned(),
        item: record_name(item),
        group: text(t, "thrusterType", &ctx)?.to_owned(),
        capacity_mn: scaled(t, "thrustCapacity", 1000., &ctx)?,
        capacity_new_mn: scaled(t, "thrustCapacityNew", 1000., &ctx)?,
        flags: flags.to_owned(),
        axes: tokens.iter().filter_map(|t| direction(t)).collect(),
        retro: tokens.contains(&"retro"),
        main_rear: tokens.contains(&"main") && tokens.contains(&"rear"),
    }, t.clone()))
}
/// A drive profile's WP-F2 fields (the `quantum` section mirrors them with this conversion).
pub(crate) fn profile(p: &J, ctx: &str) -> Result<QuantumProfile> {
    Ok(QuantumProfile {
        drive_speed_mm_s: scaled(p, "driveSpeed", 1e3, ctx)?,
        engage_speed_mm_s: scaled(p, "engageSpeed", 1e3, ctx)?,
        stage_one_accel_mm_s2: scaled(p, "stageOneAccelRate", 1e3, ctx)?,
        stage_two_accel_mm_s2: scaled(p, "stageTwoAccelRate", 1e3, ctx)?,
        spool_up_us: scaled(p, "spoolUpTime", 1e6, ctx)?,
        cooldown_us: scaled(p, "cooldownTime", 1e6, ctx)?,
        calibration_delay_us: scaled(p, "calibrationDelayInSeconds", 1e6, ctx)?,
    })
}
fn afterburner(a: &J, ctx: &str) -> Result<Afterburner> {
    Ok(Afterburner {
        accel_positive_ppm: pack3(a, "afterburnAccelMultiplierPositive", 1e6, ctx)?,
        accel_negative_ppm: pack3(a, "afterburnAccelMultiplierNegative", 1e6, ctx)?,
        speed_positive_ppm: pack3(a, "afterburnLinSpeedMultiplierPositive", 1e6, ctx)?,
        speed_negative_ppm: pack3(a, "afterburnLinSpeedMultiplierNegative", 1e6, ctx)?,
        angular_accel_ppm: pack3(a, "afterburnAngAccelMultiplier", 1e6, ctx)?,
        angular_velocity_ppm: pack3(a, "afterburnAngVelocityMultiplier", 1e6, ctx)?,
        linear_time_to_full_ppm: pack3(a, "afterburnLinTimeToFullAccelerationMultiplier", 1e6, ctx)?,
        angular_time_to_full_ppm: pack3(a, "afterburnAngTimeToFullAccelerationMultiplier", 1e6, ctx)?,
    })
}

/// The components that the flight and quantum sections read of a hull and of a fitted item.
const HULL_COMPONENTS: [&str; 2] = ["VehicleComponentParams", "SEntityComponentDefaultLoadoutParams"];
const ITEM_COMPONENTS: [&str; 5] =
    ["SAttachableComponentParams", "SCItemThrusterParams", "IFCSParams", "SCItemQuantumDriveParams", "ResourceContainer"];

/// The loadout entry's item (its [`ITEM_COMPONENTS`]): `entityClassName`, or its `entityClassReference` GUID when the name
/// is empty. `None` when the entry names none, or one the game does not have, which it cannot fit (the Javelin's life
/// support, 4.10.2).
fn fitted(session: &Session, entry: &J, ctx: &str) -> Result<Option<J>> {
    let name = entry["entityClassName"].as_str().unwrap_or_default();
    let reference = entry["entityClassReference"].as_str().unwrap_or_default();
    let id = if !name.is_empty() {
        format!("EntityClassDefinition.{name}")
    } else if !reference.is_empty() && reference.chars().any(|c| c != '0' && c != '-') {
        reference.to_owned()
    } else {
        return Ok(None);
    };
    session.datacore_components(&id, &ITEM_COMPONENTS).with_context(|| format!("{ctx}: loadout item {id}"))
}

/// A hull joined to its fitted items as N3 did (`docs/pu/data-inventory.md` §1–2): the hull record, the root part's mass
/// in its vehicle XML (as its modification changes it), its thruster ports with their authored flags, the fitted items
/// at the hull's own ports, and the flight roles found by item type (`SAttachableComponentParams.AttachDef.Type`),
/// never by name. Hull and items hold only the components that the sections need. The `flight` writer and the `quantum`
/// writer (WP-F6 §3, `crate::quantum_data`) read the same join.
#[derive(Clone, Debug)]
pub struct Join {
    pub record: J,
    pub mass: f64,
    /// Thruster ports (the vehicle XML types them as thrusters) → their authored `ItemPort/@flags`.
    pub ports: BTreeMap<String, String>,
    /// The fitted items at the hull's own ports.
    pub by_port: BTreeMap<String, J>,
    pub controller: Option<J>,
    pub drive: Option<J>,
    pub tank: Option<J>,
}

/// The mass of the root part, the first `Part` under `Vehicle/Parts`, as N3 read it. The number at the start of the text
/// counts, as in the game: the Gladius Valiant's (4.10.2) ends in an invisible formatting character.
pub(crate) fn root_mass(file: &Element) -> Result<f64> {
    let root = file.child("Parts").and_then(|p| p.child("Part")).context("no Vehicle/Parts/Part")?;
    let text = root.attribute("mass").context("the root part has no mass")?.trim_start();
    let digits = text.find(|c: char| !matches!(c, '0'..='9' | '.' | '-' | '+' | 'e' | 'E')).unwrap_or(text.len());
    text[..digits].parse().with_context(|| format!("the root part's mass {text:?}"))
}

/// The join of the ship whose hull record is `EntityClassDefinition.<hull>`.
pub fn join(session: &Session, hull: &str) -> Result<Join> {
    let ctx = hull;
    let record = session
        .datacore_components(&format!("EntityClassDefinition.{hull}"), &HULL_COMPONENTS)?
        .with_context(|| format!("no DataCore record EntityClassDefinition.{hull}"))?;
    let file = session.vehicle_file(hull)?.with_context(|| format!("{ctx}: the record names no vehicle file"))?;
    let mass = root_mass(&file.root).with_context(|| format!("{ctx}: vehicle file"))?;
    // The ports whose accepted item types name a thruster, with their authored flags.
    let mut ports = BTreeMap::new();
    for part in file.root.descendants().filter(|n| n.tag == "Part") {
        let (Some(port), Some(name)) = (part.child("ItemPort"), part.attribute("name")) else {
            continue;
        };
        let mut types = port.descendants().filter(|n| n.tag == "Type").filter_map(|n| n.attribute("type"));
        if types.any(|t| t.contains("Thruster")) {
            ports.insert(name.to_owned(), port.attribute("flags").unwrap_or_default().to_owned());
        }
    }
    // The hull's default loadout and the nested loadouts authored on its fitted entries.
    let loadout = component(&record, "SEntityComponentDefaultLoadoutParams", ctx)?;
    let entries = at(loadout, "loadout.entries", ctx)?
        .as_array()
        .with_context(|| format!("{ctx}: loadout.entries is not a list"))?;
    // Fitted items by the authored item type (`SAttachableComponentParams.AttachDef.Type`), never by asset name.
    let mut by_port = BTreeMap::<String, J>::new();
    let mut controller = None;
    let mut drive = None;
    let mut tank = None;
    let mut primary_roles = BTreeSet::new();
    let mut pending: VecDeque<(Option<String>, &J)> = entries.iter().map(|entry| (None, entry)).collect();
    while let Some((parent, entry)) = pending.pop_front() {
        let port = entry["itemPortName"].as_str().unwrap_or_default();
        // A hull port removed by a modification takes its whole subtree with it.
        if parent.is_none() && file.absent_ports.contains(port) {
            continue;
        }
        let path = parent.as_ref().map_or_else(|| port.to_owned(), |p| format!("{p}/{port}"));
        let Some(item) = fitted(session, entry, &format!("{ctx}: port {path}"))? else { continue };
        let kind = component(&item, "SAttachableComponentParams", ctx)
            .ok()
            .and_then(|a| a["AttachDef"]["Type"].as_str())
            .unwrap_or_default()
            .to_owned();
        let slot = match kind.as_str() {
            "FlightController" => Some((&mut controller, "flight controller")),
            "QuantumDrive" => Some((&mut drive, "quantum drive")),
            "QuantumFuelTank" => Some((&mut tank, "quantum fuel tank")),
            _ => None,
        };
        // A nested installation only fills a role the hull leaves empty. A primary tank may have auxiliary tanks.
        if let Some((slot, what)) = slot
            && (parent.is_none() || !primary_roles.contains(what))
        {
            ensure!(slot.is_none(), "{ctx}: several {what}s fitted (including port {path})");
            *slot = Some(item.clone());
            if parent.is_none() {
                primary_roles.insert(what);
            }
        }
        if let Some(children) = entry.pointer("/loadout/entries").and_then(J::as_array) {
            pending.extend(children.iter().map(|child| (Some(path.clone()), child)));
        }
        if parent.is_none() {
            by_port.insert(port.to_owned(), item);
        }
    }
    Ok(Join { record, mass, ports, by_port, controller, drive, tank })
}

/// The flight section of the ship whose hull record is `EntityClassDefinition.<hull>`.
pub fn flight(session: &Session, hull: &str) -> Result<Flight> {
    let ctx = hull;
    let Join { record, mass, ports, by_port, controller, drive, tank } = join(session, hull)?;
    let vehicle = component(&record, "VehicleComponentParams", ctx)?;
    // Thrusters as N3 joined them (Appendix A): each port the vehicle XML types as a thruster and its default loadout
    // entry. A port the loadout leaves empty has no thruster; a fitted item without thruster parameters is an error.
    let mut thrusters = Vec::new();
    let mut thruster_params = Vec::new();
    for (port, flags) in &ports {
        let Some(item) = by_port.get(port) else {
            continue;
        };
        let (t, params) = thruster(port, flags, item, ctx)?;
        thrusters.push(t);
        thruster_params.push(params);
    }
    let controller = controller.with_context(|| format!("{ctx}: no flight controller fitted"))?;
    let drive = drive.with_context(|| format!("{ctx}: no quantum drive fitted"))?;
    let tank = tank.with_context(|| format!("{ctx}: no quantum tank fitted"))?;
    let fctx = format!("{ctx}: {}", record_name(&controller));
    let ifcs = component(&controller, "IFCSParams", &fctx)?;
    let aero = at(ifcs, "atmosphericFlightParams.aerodynamicsParams", &fctx)?;
    let surfaces = at(ifcs, "aeroSurfaces", &fctx)?
        .as_array()
        .with_context(|| format!("{fctx}: aeroSurfaces is not a list"))?
        .iter()
        .map(|s| {
            let name = text(s, "name", &fctx)?;
            let sctx = format!("{fctx}: aero surface {name}");
            let size = at(s, "size", &sctx)?;
            Ok(AeroSurface {
                name: name.to_owned(),
                size_mm: [scaled(size, "x", 1e3, &sctx)?, scaled(size, "y", 1e3, &sctx)?],
                offset_mm: pack3(s, "offset", 1e3, &sctx)?,
                orientation_record_udeg: vec3(s, "orientation", 1e6, &sctx)?,
                peak_lift_ppm: scaled(s, "peakLift", 1e6, &sctx)?,
                critical_angle_udeg: scaled(s, "criticalAngle", 1e6, &sctx)?,
                fully_stalled_angle_udeg: scaled(s, "fullyStalledAngle", 1e6, &sctx)?,
                parent_part: s["transformParentPartName"].as_str().unwrap_or_default().to_owned(),
            })
        })
        .collect::<Result<Vec<_>>>()?;
    let qctx = format!("{ctx}: {}", record_name(&drive));
    let q = component(&drive, "SCItemQuantumDriveParams", &qctx)?;
    let tctx = format!("{ctx}: {}", record_name(&tank));
    let container = component(&tank, "ResourceContainer", &tctx)?;
    let new_afterburner = ifcs.get("afterburnerNew").filter(|a| !a.is_null());
    let ext = extension(session, ifcs, &thruster_params, &fctx)?;
    Ok(Flight {
        hull: hull.to_owned(),
        controller: record_name(&controller),
        mass_g: fixed(mass, 1e3, &format!("{ctx}: root part mass"))?,
        bounding_box_record_mm: vec3(vehicle, "maxBoundingBoxSize", 1e3, ctx)?,
        ifcs: Ifcs {
            scm_speed_mm_s: scaled(ifcs, "scmSpeed", 1e3, &fctx)?,
            boost_forward_mm_s: scaled(ifcs, "boostSpeedForward", 1e3, &fctx)?,
            boost_backward_mm_s: scaled(ifcs, "boostSpeedBackward", 1e3, &fctx)?,
            max_speed_mm_s: scaled(ifcs, "maxSpeed", 1e3, &fctx)?,
            max_angular_udeg_s: pack3(ifcs, "maxAngularVelocity", 1e6, &fctx)?,
            profile_angular_udeg_s: pack3(ifcs, "speedProfile.angularVelocity", 1e6, &fctx)?,
            linear_max_accel_mm_s2: scaled(ifcs, "authoredMotionLimits.linearMaxAcceleration", 1e3, &fctx)?,
            rotation_max_accel_udeg_s2: pack3(ifcs, "authoredMotionLimits.rotationMaxAcceleration", 1e6, &fctx)?,
            afterburner: afterburner(at(ifcs, "afterburner", &fctx)?, &format!("{fctx}: afterburner"))?,
            afterburner_new: new_afterburner
                .map(|a| afterburner(a, &format!("{fctx}: afterburnerNew")))
                .transpose()?,
        },
        thrusters,
        aero: Aero {
            base_drag_ppm: scaled(aero, "baseDragCoefficient", 1e6, &fctx)?,
            base_lift_ppm: scaled(aero, "baseLiftCoefficient", 1e6, &fctx)?,
            drag_multiplier_ppm: scaled(ifcs, "dragMultiplier", 1e6, &fctx)?,
            lift_multiplier_ppm: scaled(ifcs, "liftMultiplier", 1e6, &fctx)?,
            control_surface_min_lin_speed_mm_s: scaled(aero, "controlSurfaceMinLinSpeed", 1e3, &fctx)?,
            surfaces,
        },
        quantum: Quantum {
            drive: record_name(&drive),
            tank: record_name(&tank),
            params: profile(at(q, "params", &qctx)?, &format!("{qctx}: params"))?,
            spline: profile(at(q, "splineJumpParams", &qctx)?, &format!("{qctx}: splineJumpParams"))?,
            disconnect_range_mm: scaled(q, "disconnectRange", 1e3, &qctx)?,
            tank_capacity_uscu: scaled(container, "capacity.standardCargoUnits", 1e6, &tctx)?,
        },
        ext: Some(ext),
    })
}


#[cfg(test)]
#[path = "flight_data_tests.rs"]
mod tests;
