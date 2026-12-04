//! The `landing` section's writer (WP-F7 §2): a ship's `VehicleLandingGearSystem`, the record its
//! `VehicleComponentParams.landingSystem` names (`sim_pack::metadata::gear_record`), read into kind 9 by the inventory
//! (`crate::landing_inventory`). Nothing is defaulted: a missing or mistyped field is an error naming the record and
//! the path.
//! - **Null gear slots** are skipped before any field is read and counted (`null_slots`).
//! - **One sanitised spring for both outputs** ([`Spring`]): each spring's lengths are read as their exact `f32` bits
//!   and sanitised once in the client's order (`uc_pack::landing::sanitise`); the landing entry carries the raw bits and
//!   the sanitised millimetres, and the vehicle section's support point is derived from the **same** spring of the
//!   section this module returns (`sim_pack::metadata::supports` reads the parsed section, never the record again).
//!   The i-th sprung gear is the i-th support; a support without a gear entry, or the reverse, is a writer error naming
//!   the ship ([`check_join`]).
//! - A ship without a landing system writes the empty form (`Landing::none()`).
use anyhow::{Context, Result, bail, ensure};
use serde_json::Value as J;
use uc_pack::flight::ext::Signed;
use uc_pack::landing::{Gear, Landing, Spring as Entry, sanitise, sanitised_mm};

/// One sprung gear as the writer reads it: the landing entry and the sanitised target (metres, the `f32`) the support
/// point is derived from.
#[derive(Clone, Debug, PartialEq)]
pub struct Spring {
    pub entry: Entry,
    pub target_m: f32,
}

fn field<'a>(v: &'a J, key: &str, ctx: &str) -> Result<&'a J> {
    v.get(key).with_context(|| format!("{ctx}: no {key}"))
}
/// A floating leaf's `f32` bits: the JSON value must be a finite `f32` widened exactly.
fn bits(v: &J, key: &str, ctx: &str) -> Result<Signed> {
    let x = field(v, key, ctx)?.as_f64().with_context(|| format!("{ctx}: {key} is not a number"))?;
    let f = x as f32;
    ensure!(f.is_finite() && f64::from(f) == x, "{ctx}: {key} = {x} is not a finite f32");
    Ok(Signed(f.to_bits()))
}
fn boolean(v: &J, key: &str, ctx: &str) -> Result<bool> {
    field(v, key, ctx)?.as_bool().with_context(|| format!("{ctx}: {key} is not a boolean"))
}
fn text(v: &J, key: &str, ctx: &str) -> Result<String> {
    Ok(field(v, key, ctx)?.as_str().with_context(|| format!("{ctx}: {key} is not a string"))?.to_owned())
}
fn vec3(v: &J, key: &str, ctx: &str) -> Result<[Signed; 3]> {
    let o = field(v, key, ctx)?;
    let ctx = format!("{ctx}: {key}");
    Ok([bits(o, "x", &ctx)?, bits(o, "y", &ctx)?, bits(o, "z", &ctx)?])
}
fn guid(s: &str, ctx: &str) -> Result<[u8; 16]> {
    let hex: String = s.chars().filter(|c| *c != '-').collect();
    ensure!(hex.len() == 32 && hex.bytes().all(|b| b.is_ascii_hexdigit()), "{ctx}: {s:?} is not a GUID");
    let mut out = [0u8; 16];
    for (i, b) in out.iter_mut().enumerate() {
        *b = u8::from_str_radix(&hex[2 * i..2 * i + 2], 16)?;
    }
    Ok(out)
}

/// One `VehicleLandingGearSpring`, sanitised once (WP-F7 §2 "The join").
pub fn spring(s: &J, ctx: &str) -> Result<Spring> {
    let ty = s.get("__type").and_then(J::as_str).unwrap_or("VehicleLandingGearSpring");
    ensure!(ty == "VehicleLandingGearSpring", "{ctx}: spring is a {ty}, not a VehicleLandingGearSpring (Z)");
    let raw = [bits(s, "lengthMin", ctx)?, bits(s, "lengthTarget", ctx)?, bits(s, "lengthMax", ctx)?];
    let sanitised = sanitise(raw.map(Signed::value));
    let entry = Entry {
        raw_lengths: raw,
        // The entry's millimetres from this one sanitised triple (the codec recomputes them from the raw bits only to
        // validate; review r3 of PR #111, finding 6).
        lengths_mm: sanitised_mm(sanitised)?,
        stiffness: bits(s, "stiffness", ctx)?,
        damping: bits(s, "damping", ctx)?,
        offset: vec3(s, "offset", ctx)?,
        rotational_offset: vec3(s, "rotationalOffset", ctx)?,
        spring_bone: text(s, "springBone", ctx)?,
        follow_bone_animation: boolean(s, "followBoneAnimation", ctx)?,
    };
    Ok(Spring { entry, target_m: sanitised[1] })
}

/// The gears of a landing system in record order, null slots skipped (and counted): each gear's JSON and, for a
/// sprung one, its sanitised spring. Read once, by [`from_record`]; the support points are written from the section it
/// returns (`sim_pack::metadata::supports`, review r1 of PR #111, finding 3).
fn gears<'a>(system: &'a J, ctx: &str) -> Result<(Vec<(&'a J, Option<Spring>)>, u32)> {
    let list = field(system, "gears", ctx)?.as_array().with_context(|| format!("{ctx}: gears is not a list"))?;
    let mut out = Vec::new();
    let mut null_slots = 0u32;
    for (i, g) in list.iter().enumerate() {
        if g.is_null() {
            null_slots += 1;
            continue;
        }
        let gctx = format!("{ctx}: gears[{i}]");
        let s = field(g, "spring", &gctx)?;
        let spring = if s.is_null() { None } else { Some(spring(s, &format!("{gctx}.spring"))?) };
        out.push((g, spring));
    }
    Ok((out, null_slots))
}

/// A landing system read once: the section, and for each sprung gear (in its order) the sanitised target in metres
/// that its one sanitation produced, from which the support writer derives the point.
#[derive(Clone, Debug, PartialEq)]
pub struct Parsed {
    pub landing: Landing,
    pub targets_m: Vec<f32>,
}

/// The section from a ship's landing-system record (`None`: the ship has none).
pub fn from_record(system: Option<&J>, ship: &str) -> Result<Landing> {
    Ok(parse(system, ship)?.landing)
}

/// The section and the sanitised targets from a ship's landing-system record, one sanitation per spring.
pub fn parse(system: Option<&J>, ship: &str) -> Result<Parsed> {
    let Some(r) = system else { return Ok(Parsed { landing: Landing::none(), targets_m: Vec::new() }) };
    let name = r.get("__record_name").and_then(J::as_str).unwrap_or("?").to_owned();
    let ctx = format!("{ship}: {name}");
    let ty = r.get("__type").and_then(J::as_str).unwrap_or("?");
    ensure!(ty == "VehicleLandingGearSystem", "{ctx}: the landing system is a {ty}");
    let id = r.get("__record_id").and_then(J::as_str).with_context(|| format!("{ctx}: no record id"))?;
    let command_module = !field(r, "commandModuleParams", &ctx)?.is_null();
    let (list, null_slots) = gears(r, &ctx)?;
    let mut out = Vec::with_capacity(list.len());
    let mut targets_m = Vec::new();
    for (i, (g, spring)) in list.into_iter().enumerate() {
        targets_m.extend(spring.as_ref().map(|s| s.target_m));
        let gctx = format!("{ctx}: gear {i}");
        let bone = text(g, "bone", &gctx)?;
        out.push(Gear {
            support: if spring.is_some() { bone.clone() } else { String::new() },
            mass: bits(g, "mass", &gctx)?,
            spring: spring.map(|s| s.entry),
            bone,
        });
    }
    let landing = Landing {
        system: name.trim_start_matches("VehicleLandingGearSystem.").to_owned(),
        system_guid: guid(id, &ctx)?,
        altitude_to_extra_gears: bits(r, "altitudeToExtraGears", &ctx)?,
        allow_reverse_docking_request: boolean(r, "allowReverseDockingRequest", &ctx)?,
        command_module,
        gears: out,
        null_slots,
    };
    landing.validate().with_context(|| format!("{ctx}: landing section"))?;
    Ok(Parsed { landing, targets_m })
}

/// The join (WP-F7 §2): the i-th sprung gear is the vehicle section's i-th support, its `support` that support's id;
/// a support without a gear entry, or the reverse, is an error naming the ship.
pub fn check_join(ship: &str, vehicle: &uc_pack::Pack, landing: &Landing) -> Result<()> {
    let sprung: Vec<&Gear> = landing.sprung().map(|(g, _)| g).collect();
    if sprung.len() != vehicle.supports.len() {
        bail!(
            "{ship}: {} sprung gears and {} support points: the landing section and the vehicle section must join one to one",
            sprung.len(),
            vehicle.supports.len()
        );
    }
    for (i, (g, s)) in sprung.iter().zip(&vehicle.supports).enumerate() {
        ensure!(g.support == s.id, "{ship}: sprung gear {i} names support {:?}, the vehicle section's is {:?}", g.support, s.id);
    }
    Ok(())
}

#[cfg(test)]
#[path = "landing_data_tests.rs"]
mod tests;
