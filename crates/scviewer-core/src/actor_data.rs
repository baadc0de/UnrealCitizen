//! The `actor` section's writer (WP-F8 §3.1): one entity class's stances, speeds, inertia, slopes and jump, read from
//! DataCore and converted once (row F8-1, [`convert`]). Roles come from the records the class references, never from a
//! name:
//! - the stance rows from `SActorComponentParams.stancesDataRecord` (`ActorStanceConfig`): for each of five fixed states
//!   the **first** `stanceDimensions[]` row (and for Stand and Crouch the first `stanceSpeeds[]` row) whose
//!   `stateFilter` matches it (§3.1.1; list order is specific-first): Stand `{StanceState Stand, PoseState NoWeapon}`,
//!   StandArmed `{Stand, Weapon, AimStanceState Relaxed}`, Crouch `{Crouch, NoWeapon}`, Ladder `{State Ladder}`, Seated
//!   `{StanceState Seated}`; every other filter must be `Any`, `filterByCharacterType` `Any` or `PlayersOnly` (the
//!   class is the player). A state no row matches, or a filter field this reader does not know, is an error;
//! - the movement modifiers from `movementModifiersRecord` (`baseModifiers.standing` / `.crouched`);
//! - inertia, air control, slopes, mass from the class's `SSCActorPhysicsControllerComponentParams.physType`
//!   (`SEntityActorPhysicsControllerParams`; copied to the physics engine's slots by `StarCitizen.exe 4.10.201.48085
//!   sub_145b7d3b0`);
//! - the jump from `jumpFallLandParams`; the default gait from the `SpeedThrottleComponentParams`' record's
//!   `params.defaultSpeed`, as its index in the enumeration DataCore declares (`SlowWalk` … `FastRun` → gaits 0–4).
//!
//! A missing field is an error naming the record and the path; a negative value for an unsigned field is refused.
use crate::Session;
use anyhow::{Context, Result, bail, ensure};
use serde_json::Value as J;
use uc_pack::actor::{Actor, SPEEDS, STANCES, Stance};

/// Row F8-1: a DataCore `f32` (as its exact widened `f64`) times `10^k`, rounded half away from zero, computed exactly
/// from the binary value (never through a rounded product).
pub mod convert {
    use anyhow::{Result, ensure};
    /// `x × 10^k` rounded half away from zero, exactly; `x` must be an `f32` value.
    pub fn exact(x: f64, k: u32, what: &str) -> Result<i64> {
        let f = x as f32;
        ensure!(f.is_finite() && f64::from(f) == x, "{what} = {x} is not a finite f32");
        if f == 0.0 {
            return Ok(0);
        }
        let bits = f.to_bits();
        let negative = bits >> 31 == 1;
        let exp = ((bits >> 23) & 0xff) as i32;
        let frac = u128::from(bits & 0x7f_ffff);
        // x = m × 2^e with m an integer below 2²⁴.
        let (m, e) = if exp == 0 { (frac, -149) } else { (frac | 1 << 23, exp - 150) };
        let n = m * 10u128.pow(k);
        let q = if e >= 0 {
            ensure!(e < 64, "{what} = {x} is out of range");
            n.checked_shl(e as u32).filter(|v| v >> e == n).ok_or_else(|| anyhow::anyhow!("{what} = {x} is out of range"))?
        } else {
            let s = (-e) as u32;
            if s >= 127 { 0 } else { (n + (1u128 << (s - 1))) >> s }
        };
        ensure!(q <= i64::MAX as u128, "{what} = {x} is out of range");
        Ok(if negative { -(q as i64) } else { q as i64 })
    }
    /// As [`exact`], into a `u32`; a negative or too large value refused (WP-F8 §3.6: magnitudes are unsigned). The sign
    /// is the source value's, read before rounding: a negative value below half a stored unit is refused too (`-0` is
    /// zero).
    pub fn unsigned(x: f64, k: u32, what: &str) -> Result<u32> {
        ensure!(x >= 0. || x.is_nan(), "{what} = {x} is negative; the field is a magnitude (WP-F8 §3.3)");
        let v = exact(x, k, what)?;
        u32::try_from(v).map_err(|_| anyhow::anyhow!("{what} = {x} does not fit the field"))
    }
    /// As [`exact`], into an `i32`.
    pub fn signed(x: f64, k: u32, what: &str) -> Result<i32> {
        let v = exact(x, k, what)?;
        i32::try_from(v).map_err(|_| anyhow::anyhow!("{what} = {x} does not fit the field"))
    }
}

/// The five states of §3.1.1: each the filter values it sets (every other filter is unset, so only `Any` matches it).
pub const STATES: [&[(&str, &str)]; 5] = [
    &[("filterByStanceState", "Stand"), ("filterByPoseState", "NoWeapon")],
    &[("filterByStanceState", "Stand"), ("filterByPoseState", "Weapon"), ("filterByAimStanceState", "Relaxed")],
    &[("filterByStanceState", "Crouch"), ("filterByPoseState", "NoWeapon")],
    &[("filterByState", "Ladder")],
    &[("filterByStanceState", "Seated")],
];
/// `ActorMotionStateFilter`'s filter fields this reader knows (the LIVE 4.10.2 schema); another is an extraction error.
pub const FILTERS: [&str; 14] = [
    "filterByState",
    "filterByMotionSpeed",
    "filterByPoseState",
    "filterByStanceState",
    "filterByAimStanceState",
    "filterByLeanState",
    "filterByHeldItemType",
    "filterByEquippedArmorClass",
    "filterBySkeleton",
    "filterByCharacterType",
    "filterByRestrainedState",
    "filterByPlayerCamera",
    "filterByAimingRestriction",
    "filterByLocomotionSet",
];

/// Whether a row's `stateFilter` matches a state (§3.1.1): each known filter `Any`, or the state's value; the
/// character type `Any` or `PlayersOnly`; an unknown filter field is an error.
pub fn matches(filter: &J, state: &[(&str, &str)], ctx: &str) -> Result<bool> {
    let obj = filter.as_object().with_context(|| format!("{ctx}: stateFilter is not an object"))?;
    for key in obj.keys() {
        ensure!(
            key == "__type" || key == "filterName" || FILTERS.contains(&key.as_str()),
            "{ctx}: unknown stateFilter field {key} (WP-F8 §3.1.1)"
        );
    }
    for f in FILTERS {
        let v = obj.get(f).and_then(J::as_str).with_context(|| format!("{ctx}: stateFilter.{f} is missing"))?;
        let ok = match (f, state.iter().find(|(k, _)| *k == f)) {
            ("filterByCharacterType", None) => v == "Any" || v == "PlayersOnly",
            (_, None) => v == "Any",
            (_, Some((_, want))) => v == "Any" || v == *want,
        };
        if !ok {
            return Ok(false);
        }
    }
    Ok(true)
}

/// What the writer selected, for the archive test's printout.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Selection {
    /// Each stance's dimension row (record name and GUID), in [`STANCES`]' order.
    pub dimensions: Vec<(String, String)>,
    /// Stand's and Crouch's speed rows.
    pub speeds: Vec<(String, String)>,
}

fn at<'a>(v: &'a J, path: &str, ctx: &str) -> Result<&'a J> {
    let mut cur = v;
    for key in path.split('.') {
        cur = cur.get(key).filter(|x| !x.is_null()).with_context(|| format!("{ctx}: missing {path}"))?;
    }
    Ok(cur)
}
fn num(v: &J, path: &str, ctx: &str) -> Result<f64> {
    at(v, path, ctx)?.as_f64().with_context(|| format!("{ctx}: {path} is not a number"))
}
fn guid_bytes(s: &str, ctx: &str) -> Result<[u8; 16]> {
    let hex: String = s.chars().filter(|c| *c != '-').collect();
    ensure!(hex.len() == 32 && hex.bytes().all(|b| b.is_ascii_hexdigit()), "{ctx}: {s:?} is not a GUID");
    let mut out = [0u8; 16];
    for (i, b) in out.iter_mut().enumerate() {
        *b = u8::from_str_radix(&hex[2 * i..2 * i + 2], 16)?;
    }
    Ok(out)
}
const NULL_GUID: &str = "00000000-0000-0000-0000-000000000000";

/// The first row of `rows` (record references) whose filter matches `state`, resolved.
fn select(rows: &J, state: &[(&str, &str)], resolve: &dyn Fn(&str) -> Result<J>, ctx: &str) -> Result<J> {
    let rows = rows.as_array().with_context(|| format!("{ctx}: not a list"))?;
    for g in rows {
        let g = g.as_str().with_context(|| format!("{ctx}: a row is not a record reference"))?;
        if g == NULL_GUID {
            continue;
        }
        let row = resolve(g)?;
        let name = row["__record_name"].as_str().unwrap_or(g).to_owned();
        if matches(at(&row, "stateFilter", &name)?, state, &name)? {
            return Ok(row);
        }
    }
    bail!("{ctx}: no row matches the state {state:?} (WP-F8 §3.1.1)")
}

/// The section from the class record, its referenced records (by `resolve`) and the speed throttle's enumeration
/// (`SpeedThrottleNoWeaponSpeedCategory`'s values in declared order). Exposed for the writer's synthetic tests.
pub fn from_records(class: &J, resolve: &dyn Fn(&str) -> Result<J>, gaits: &[String]) -> Result<(Actor, Selection)> {
    let name = class["__record_name"].as_str().unwrap_or("?").trim_start_matches("EntityClassDefinition.").to_owned();
    let components = class["Components"].as_array().with_context(|| format!("{name}: no Components"))?;
    let component = |kind: &str| {
        components.iter().find(|c| c["__type"] == kind).with_context(|| format!("{name}: no {kind} component"))
    };
    let actor = component("SActorComponentParams")?;
    let actx = format!("{name}.SActorComponentParams");
    let reference = |v: &J, path: &str, ctx: &str| -> Result<J> {
        let g = at(v, path, ctx)?.as_str().with_context(|| format!("{ctx}: {path} is not a reference"))?;
        ensure!(g != NULL_GUID, "{ctx}: {path} is a null reference");
        resolve(g)
    };
    let config = reference(actor, "stancesDataRecord", &actx)?;
    let cname = config["__record_name"].as_str().unwrap_or("ActorStanceConfig").to_owned();
    let mut provenance = Vec::new();
    let mut selection = Selection { dimensions: vec![], speeds: vec![] };
    let mut rows = [[0u8; 16]; 5];
    let mut dims = Vec::new();
    for (k, state) in STATES.iter().enumerate() {
        let row = select(at(&config, "stanceDimensions", &cname)?, state, resolve, &format!("{cname}.stanceDimensions ({})", STANCES[k]))?;
        let rname = row["__record_name"].as_str().unwrap_or("?").to_owned();
        let id = row["__record_id"].as_str().with_context(|| format!("{rname}: no record id"))?.to_owned();
        rows[k] = guid_bytes(&id, &rname)?;
        selection.dimensions.push((rname.clone(), id));
        provenance.push(format!("{cname}.stanceDimensions -> {rname}"));
        dims.push(row);
    }
    let mut stances = Vec::new();
    for row in &dims {
        let rname = row["__record_name"].as_str().unwrap_or("?").to_owned();
        let d = at(row, "dimensions", &rname)?;
        let ctx = format!("{rname}.dimensions");
        let p = |field: &str| format!("{ctx}.{field}");
        let u = |path: &str, k: u32| -> Result<u32> { convert::unsigned(num(d, path, &ctx)?, k, &p(path)) };
        let s = |path: &str, k: u32| -> Result<i32> { convert::signed(num(d, path, &ctx)?, k, &p(path)) };
        // Extents in record component order; positions in the pack basis (record (x, y, z) → (y, x, z)).
        let pack = |field: &str, k: u32| -> Result<[i32; 3]> { Ok([s(&format!("{field}.y"), k)?, s(&format!("{field}.x"), k)?, s(&format!("{field}.z"), k)?]) };
        stances.push(Stance {
            size_um: [u("size.x", 6)?, u("size.y", 6)?, u("size.z", 6)?],
            height_collider_um: u("heightCollider", 6)?,
            ground_contact_eps_um: u("groundContactEps", 6)?,
            ground_trace_spread_um: [u("groundTraceSpreadSizes.x", 6)?, u("groundTraceSpreadSizes.y", 6)?],
            capsule_axis_ppm: pack("capsuleAxis", 6)?,
            pivot_um: pack("pivot", 6)?,
            view_offset_um: pack("viewOffset", 6)?,
        });
        for f in ["size", "heightCollider", "groundContactEps", "groundTraceSpreadSizes", "capsuleAxis", "pivot", "viewOffset"] {
            provenance.push(p(f));
        }
    }
    let mut speeds = [[0u32; 7]; 2];
    let mut speed_paths = Vec::new();
    for (slot, k) in [(0, 0usize), (1, 2usize)] {
        let row = select(at(&config, "stanceSpeeds", &cname)?, STATES[k], resolve, &format!("{cname}.stanceSpeeds ({})", STANCES[k]))?;
        let rname = row["__record_name"].as_str().unwrap_or("?").to_owned();
        let id = row["__record_id"].as_str().unwrap_or_default().to_owned();
        selection.speeds.push((rname.clone(), id));
        let ctx = format!("{rname}.speeds");
        let sp = at(&row, "speeds", &rname)?;
        for (i, f) in SPEEDS.iter().enumerate() {
            speeds[slot][i] = convert::unsigned(num(sp, f, &ctx)?, 6, &format!("{ctx}.{f}"))?;
        }
        speed_paths.push(ctx);
    }
    provenance.extend(speed_paths);
    let modifiers_record = reference(actor, "movementModifiersRecord", &actx)?;
    let mname = modifiers_record["__record_name"].as_str().unwrap_or("ActorMovementModifiers").to_owned();
    let mut modifiers = [[0u32; 4]; 2];
    for (slot, which) in ["standing", "crouched"].iter().enumerate() {
        let ctx = format!("{mname}.baseModifiers.{which}");
        let m = at(&modifiers_record, &format!("baseModifiers.{which}"), &mname)?;
        for (i, f) in uc_pack::actor::MODIFIERS.iter().enumerate() {
            modifiers[slot][i] = convert::unsigned(num(m, f, &ctx)?, 6, &format!("{ctx}.{f}"))?;
        }
        provenance.push(ctx);
    }
    let physics = component("SSCActorPhysicsControllerComponentParams")?;
    let pctx = format!("{name}.SSCActorPhysicsControllerComponentParams.physType");
    let phys = at(physics, "physType", &pctx)?;
    let pf = |field: &str, k: u32| -> Result<u32> {
        convert::unsigned(num(phys, field, &pctx)?, k, &format!("{pctx}.{field}"))
    };
    let inertia = pf("inertia", 6)?;
    let inertia_accel = pf("inertiaAccel", 6)?;
    let air_control = pf("airControl", 6)?;
    let air_resistance = pf("airResistance", 6)?;
    let climb = pf("maxClimbAngle", 6)?;
    let fall = pf("minFallAngle", 6)?;
    let slide = pf("minSlideAngle", 6)?;
    let mass = pf("Mass", 3)?;
    let max_vel = pf("maxVelGround", 6)?;
    let recover = pf("timeImpulseRecover", 6)?;
    for f in ["inertia", "inertiaAccel", "airControl", "airResistance", "maxClimbAngle", "minFallAngle", "minSlideAngle", "Mass", "maxVelGround", "timeImpulseRecover"] {
        provenance.push(format!("{pctx}.{f}"));
    }
    let jump = reference(actor, "jumpFallLandParams", &actx)?;
    let jname = jump["__record_name"].as_str().unwrap_or("JumpFallLandParams").to_owned();
    let jump_height = convert::unsigned(num(&jump, "jumpHeight", &jname)?, 6, &format!("{jname}.jumpHeight"))?;
    let use_jump = at(&jump, "useJump", &jname)?.as_bool().with_context(|| format!("{jname}: useJump is not a boolean"))?;
    provenance.push(format!("{jname}.jumpHeight"));
    provenance.push(format!("{jname}.useJump"));
    let throttle_component = component("SpeedThrottleComponentParams")?;
    let throttle = reference(throttle_component, "speedThrottleParamsRecord", &format!("{name}.SpeedThrottleComponentParams"))?;
    let tname = throttle["__record_name"].as_str().unwrap_or("SpeedThrottle").to_owned();
    let default = at(&throttle, "params.defaultSpeed", &tname)?.as_str().with_context(|| format!("{tname}: params.defaultSpeed is not an enumerator"))?;
    let gait = gaits
        .iter()
        .position(|g| g == default)
        .with_context(|| format!("{tname}: params.defaultSpeed {default:?} is not a value of the throttle's enumeration {gaits:?}"))?;
    provenance.push(format!("{tname}.params.defaultSpeed"));
    let actor = Actor {
        stance_rows: rows,
        stances: stances.try_into().map_err(|_| anyhow::anyhow!("five stances"))?,
        speeds_um_s: speeds,
        modifiers_ppm: modifiers,
        inertia_ppm: inertia,
        inertia_accel_ppm: inertia_accel,
        air_control_ppm: air_control,
        air_resistance_ppm: air_resistance,
        max_climb_angle_udeg: climb,
        min_fall_angle_udeg: fall,
        min_slide_angle_udeg: slide,
        mass_g: mass,
        max_vel_ground_um_s: max_vel,
        time_impulse_recover_us: recover,
        jump_height_um: jump_height,
        use_jump,
        default_gait: u8::try_from(gait)?,
        provenance,
    };
    actor.validate().with_context(|| format!("{name}: actor section"))?;
    Ok((actor, selection))
}

/// The actor section of `EntityClassDefinition.<class>`, with what was selected.
pub fn actor_with_selection(session: &Session, class: &str) -> Result<(Actor, Selection)> {
    let record = session.datacore_record(&format!("EntityClassDefinition.{class}"))?;
    let gaits = session.datacore_enum("SpeedThrottleNoWeaponSpeedCategory")?;
    from_records(&record, &|g| session.datacore_record(g), &gaits)
}

/// The actor section of `EntityClassDefinition.<class>`.
pub fn actor(session: &Session, class: &str) -> Result<Actor> {
    Ok(actor_with_selection(session, class)?.0)
}

/// The pack `actor-pack` writes: the one `actor` section, its id the class name given.
pub fn export_pack(session: &Session, class: &str) -> Result<uc_pack::Bundle> {
    Ok(uc_pack::Bundle::single(class, uc_pack::Body::Actor(actor(session, class)?)))
}

#[cfg(test)]
#[path = "actor_data_tests.rs"]
mod tests;
