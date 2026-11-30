//! The `flight` section (WP-F2, `docs/work-packages/WP-F2-flight-data.md`): a ship's flight, aerodynamic and quantum
//! records read from DataCore and its vehicle XML, joined through the hull's default loadout as WP-N3 did
//! (`docs/pu/data-inventory.md` §1–2). Nothing is defaulted: a missing record field is an error naming the ship and
//! the path. Values become fixed-point integers (round half away from zero from the record's value widened to f64);
//! record vectors `(x, y, z)` (X right, Y forward, Z up) are stored in the pack frame as `(y, x, z)`.
use crate::Session;
use anyhow::{Context, Result, ensure};
use serde_json::Value as J;
use std::collections::BTreeMap;
use uc_pack::flight::{
    Aero, AeroSurface, Afterburner, Direction, Flight, Ifcs, Quantum, QuantumProfile, Thruster,
};

/// The value at a `.`-separated path, or an error naming the ship, the record and the path.
fn at<'a>(v: &'a J, path: &str, ctx: &str) -> Result<&'a J> {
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
fn scaled(v: &J, path: &str, scale: f64, ctx: &str) -> Result<i64> {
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
fn component<'a>(record: &'a J, kind: &str, ctx: &str) -> Result<&'a J> {
    record["Components"]
        .as_array()
        .and_then(|c| c.iter().find(|c| c["__type"] == kind))
        .with_context(|| format!("{ctx}: no {kind} component"))
}
fn record_name(record: &J) -> String {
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
fn thruster(port: &str, flags: &str, item: &J, ctx: &str) -> Result<Thruster> {
    let ctx = format!("{ctx}: thruster port {port}");
    let t = component(item, "SCItemThrusterParams", &ctx)?;
    // Tokens are authored in either case (the C2's `-y retro`, the Golem's `-Y retro`).
    let lower = flags.to_ascii_lowercase();
    let tokens: Vec<&str> = lower.split_whitespace().collect();
    Ok(Thruster {
        port: port.to_owned(),
        item: record_name(item),
        group: text(t, "thrusterType", &ctx)?.to_owned(),
        capacity_mn: scaled(t, "thrustCapacity", 1000., &ctx)?,
        capacity_new_mn: scaled(t, "thrustCapacityNew", 1000., &ctx)?,
        flags: flags.to_owned(),
        axes: tokens.iter().filter_map(|t| direction(t)).collect(),
        retro: tokens.contains(&"retro"),
        main_rear: tokens.contains(&"main") && tokens.contains(&"rear"),
    })
}
fn profile(p: &J, ctx: &str) -> Result<QuantumProfile> {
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

/// The loadout entry's item record: `entityClassName`, or its `entityClassReference` GUID when the name is empty.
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
    session
        .datacore_record(&id)
        .map(Some)
        .with_context(|| format!("{ctx}: loadout item {id}"))
}

/// The flight section of the ship whose hull record is `EntityClassDefinition.<hull>`.
pub fn flight(session: &Session, hull: &str) -> Result<Flight> {
    let ctx = hull;
    let record = session.datacore_record(&format!("EntityClassDefinition.{hull}"))?;
    let vehicle = component(&record, "VehicleComponentParams", ctx)?;
    let definition = text(vehicle, "vehicleDefinition", ctx)?;
    let xml_path = format!("Data/{definition}");
    let xml = session
        .p4k_read_xml(&xml_path)
        .with_context(|| format!("{ctx}: vehicle XML {xml_path}"))?;
    let doc = roxmltree::Document::parse(xml.trim_start_matches('\u{feff}'))
        .with_context(|| format!("{ctx}: parsing {xml_path}"))?;
    // The root part: the first Part under Vehicle/Parts, as N3 read its mass.
    let root = doc
        .root_element()
        .children()
        .find(|n| n.has_tag_name("Parts"))
        .and_then(|p| p.children().find(|n| n.has_tag_name("Part")))
        .with_context(|| format!("{ctx}: {xml_path} has no Vehicle/Parts/Part"))?;
    let mass: f64 = root
        .attribute("mass")
        .with_context(|| format!("{ctx}: root part has no mass"))?
        .parse()
        .with_context(|| format!("{ctx}: root part mass"))?;
    // Every port's accepted item types, and the ports whose types name a thruster with their authored flags.
    let mut accepts = BTreeMap::<String, Vec<String>>::new();
    let mut ports = BTreeMap::new();
    for part in doc.descendants().filter(|n| n.has_tag_name("Part")) {
        let (Some(port), Some(name)) = (
            part.children().find(|n| n.has_tag_name("ItemPort")),
            part.attribute("name"),
        ) else {
            continue;
        };
        let types: Vec<String> = port
            .descendants()
            .filter(|n| n.has_tag_name("Type"))
            .filter_map(|n| n.attribute("type").map(str::to_owned))
            .collect();
        if types.iter().any(|t| t.contains("Thruster")) {
            ports.insert(name.to_owned(), port.attribute("flags").unwrap_or_default().to_owned());
        }
        accepts.insert(name.to_owned(), types);
    }
    // A port could hold a flight role when the vehicle XML does not declare its types, or declares one of the roles'.
    let role_port = |port: &str| {
        accepts.get(port).is_none_or(|types| {
            types.is_empty()
                || types.iter().any(|t| {
                    t.contains("Thruster")
                        || matches!(t.as_str(), "FlightController" | "QuantumDrive" | "QuantumFuelTank")
                })
        })
    };
    // The default loadout, by port name.
    let loadout = component(&record, "SEntityComponentDefaultLoadoutParams", ctx)?;
    let entries = at(loadout, "loadout.entries", ctx)?
        .as_array()
        .with_context(|| format!("{ctx}: loadout.entries is not a list"))?;
    // Fitted items by the authored item type (`SAttachableComponentParams.AttachDef.Type`), never by asset name.
    let mut by_port = BTreeMap::<&str, J>::new();
    let mut controller = None;
    let mut drive = None;
    let mut tank = None;
    for entry in entries {
        let port = entry["itemPortName"].as_str().unwrap_or_default();
        // An item that does not read (the Golem's pilot dashboard exceeds the record reader's size limit) is passed
        // over only on a port the vehicle XML declares for other item types (`SeatDashboard`); anywhere it could be a
        // controller, drive, tank or thruster it is an error, so no fitted role goes unseen.
        let item = match fitted(session, entry, ctx) {
            Ok(Some(item)) => item,
            Ok(None) => continue,
            Err(e) if role_port(port) => return Err(e),
            Err(_) => continue,
        };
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
        if let Some((slot, what)) = slot {
            ensure!(slot.is_none(), "{ctx}: several {what}s fitted");
            *slot = Some(item.clone());
        }
        by_port.insert(port, item);
    }
    // Thrusters as N3 joined them (Appendix A): each port the vehicle XML types as a thruster and its default loadout
    // entry. A port the loadout leaves empty has no thruster; a fitted item without thruster parameters is an error.
    let mut thrusters = Vec::new();
    for (port, flags) in &ports {
        let Some(item) = by_port.get(port.as_str()) else {
            continue;
        };
        thrusters.push(thruster(port, flags, item, ctx)?);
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
    })
}

