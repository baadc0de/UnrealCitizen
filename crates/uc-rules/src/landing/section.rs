//! WP-F7 §2 "Admission": a ship's `landing` section against its vehicle section, at session creation (`Content::new` →
//! `bundle_frames`, so every bundle check refuses what a session refuses). The codec (`uc_pack::landing`) has already
//! checked the section alone (finite bits, at most 32 gears, the lengths recomputed from the raw bits); here:
//! - each sanitised length within `0 ≤ min ≤ target ≤ max ≤ 2²⁰` mm ([`LENGTH_MAX_MM`]);
//! - **the join, by ordinal**: the i-th sprung gear joins the vehicle section's i-th support, the counts equal and each
//!   gear's `support` equal to its support's `id` (evidence only: bone names repeat within a record, so the join is never
//!   by name; review r5, finding 10);
//! - a `landing` section names a vehicle section of its id.
//!
//! [`with_inert_landings`] is the fixture migration of the bundles built in code (WP-F7 §17 PR 1, as WP-F8 PR 1's
//! `with_inert_interiors`).
use uc_pack::landing::{Gear, Landing, Spring, lengths_mm};
use uc_pack::{Body, Bundle, Pack, Section};

/// The longest sanitised spring length a ship may carry, mm (WP-F7 §2, register row "Gear and length caps"): a band
/// and a ray stay below 2²¹ mm.
pub const LENGTH_MAX_MM: i64 = 1 << 20;

/// The `landing` section whose id is `id`, if the bundle has one.
pub fn landing_of<'a>(bundle: &'a Bundle, id: &str) -> Option<&'a Landing> {
    bundle.sections.iter().find_map(|s| match &s.body {
        Body::Landing(l) if s.id == id => Some(l),
        _ => None,
    })
}

/// One ship's landing section against its vehicle section: the lengths' range and the join.
pub fn check(ship: &str, vehicle: &Pack, landing: &Landing) -> Result<(), String> {
    let sprung: Vec<(&Gear, &Spring)> = landing.sprung().collect();
    if sprung.len() != vehicle.supports.len() {
        return Err(format!(
            "ship asset {ship}: its landing section has {} sprung gears and its vehicle section {} support points; the join is one to one (WP-F7 §2)",
            sprung.len(),
            vehicle.supports.len()
        ));
    }
    for (i, ((gear, spring), support)) in sprung.iter().zip(&vehicle.supports).enumerate() {
        if gear.support != support.id {
            return Err(format!(
                "ship asset {ship}: sprung gear {i} ({}) names support {:?}, but support {i} is {:?} (WP-F7 §2: joined by ordinal)",
                gear.bone, gear.support, support.id
            ));
        }
        let [min, target, max] = spring.lengths_mm;
        if !(0 <= min && min <= target && target <= max && max <= LENGTH_MAX_MM) {
            return Err(format!(
                "ship asset {ship}: gear {} lengths {min} / {target} / {max} mm leave 0 ≤ min ≤ target ≤ max ≤ 2²⁰ mm (WP-F7 §2)",
                gear.bone
            ));
        }
    }
    Ok(())
}

/// Every `landing` section of the bundle against its vehicle section (a `landing` section without one is refused).
pub fn admit(bundle: &Bundle) -> Result<(), String> {
    for s in &bundle.sections {
        let Body::Landing(l) = &s.body else { continue };
        let vehicle = bundle
            .sections
            .iter()
            .find_map(|v| match &v.body {
                Body::Vehicle(p) if v.id == s.id => Some(p),
                _ => None,
            })
            .ok_or_else(|| format!("landing section {} has no vehicle section", s.id))?;
        check(&s.id, vehicle, l)?;
    }
    Ok(())
}

/// The fixture landing section of a vehicle section: no landing system when it has no support points, else a system
/// named `fixture` with one sprung gear per support (its bone and support the support's id, zero mass, every length
/// zero after the sanitation: no extension band), so the join holds and no rule sees a band.
pub fn inert(vehicle: &Pack) -> Landing {
    if vehicle.supports.is_empty() {
        return Landing::none();
    }
    let zero = uc_pack::flight::ext::Signed(0);
    Landing {
        system: "fixture".into(),
        gears: vehicle
            .supports
            .iter()
            .map(|s| Gear {
                support: s.id.clone(),
                bone: s.id.clone(),
                mass: zero,
                spring: Some(Spring {
                    raw_lengths: [zero; 3],
                    lengths_mm: lengths_mm([zero; 3]).expect("zero is finite"),
                    stiffness: zero,
                    damping: zero,
                    offset: [zero; 3],
                    rotational_offset: [zero; 3],
                    spring_bone: s.id.clone(),
                    follow_bone_animation: false,
                }),
            })
            .collect(),
        ..Landing::none()
    }
}

/// WP-F7 §17 PR 1's fixture migration: `bundle` with an inert `landing` section ([`inert`]) for every vehicle section
/// that has none, each placed after the last section of its id that precedes an `interior` (the writer's order:
/// `vehicle`, `flight`, `quantum`, `landing`, then `interior`). Nothing a case can see changes.
pub fn with_inert_landings(bundle: Bundle) -> Bundle {
    let has: std::collections::BTreeSet<String> =
        bundle.sections.iter().filter(|s| s.body.kind() == uc_pack::Kind::Landing).map(|s| s.id.clone()).collect();
    let mut out: Vec<Section> = Vec::with_capacity(bundle.sections.len() * 2);
    let mut pending: std::collections::BTreeMap<String, Section> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            Body::Vehicle(p) if !has.contains(&s.id) => Some((s.id.clone(), Section::new(s.id.clone(), Body::Landing(inert(p))))),
            _ => None,
        })
        .collect();
    for (k, s) in bundle.sections.iter().enumerate() {
        // Before this id's `interior`, if the landing section is still pending.
        if s.body.kind() == uc_pack::Kind::Interior
            && let Some(l) = pending.remove(&s.id)
        {
            out.push(l);
        }
        out.push(s.clone());
        let last_of_id = !bundle.sections[k + 1..].iter().any(|x| x.id == s.id);
        if last_of_id && let Some(l) = pending.remove(&s.id) {
            out.push(l);
        }
    }
    Bundle { sections: out }
}

/// Both fixture migrations: inert `landing` sections (WP-F7 PR 1), then inert `interior` sections (WP-F8 PR 1), so each
/// ship's sections follow the writer's order.
pub fn with_inert_sections(bundle: Bundle) -> Bundle {
    crate::interior::with_inert_interiors(with_inert_landings(bundle))
}
