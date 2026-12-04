//! Pad spawn, departure, approach and touchdown on authored landing areas (WP-F7). PR 1 (Part A, data) lands:
//! - [`section`]: the `landing` section's admission against its vehicle section (the lengths' range and the join by
//!   ordinal), the ruleset's requirement `(landing, 1)` (`Requirements::of`), and the fixture migration;
//! - [`resources`]: the content resources, pads and frame apertures, with their 64-bit identities and the pad table
//!   (frame, orientation, volume, usability);
//! - [`admission`]: environment boxes, clusters and §3.3's admission bounds (the depth admission `S`, the static carry
//!   charges `S_W`, cluster coordinates, the body boundary round trip).
//!
//! The broad phase is WP-F8's (`crate::broad`, which landed first; WP-F7 §3.4). Nothing in PR 1 reads the resources
//! during a tick: the rest pose, gear contact, the landed state, the Pad grant, doors and membership are PR 2's.
pub mod admission;
pub mod resources;
pub mod section;

pub use admission::{Admitted, Tree};
pub use resources::{FrameAperture, Pad};
pub use section::{LENGTH_MAX_MM, with_inert_landings, with_inert_sections};

use crate::content::ContentFrame;
use uc_pack::Bundle;

/// The `landing` section's schema every ship needs (WP-F7 §2).
pub const LANDING_SCHEMA: u32 = 1;

/// A session's landing content (WP-F7 §3): its pads and frame apertures in §3.1's order, and what §3.3 and §15 admitted.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Resources {
    pub pads: Vec<Pad>,
    pub apertures: Vec<FrameAperture>,
    pub admitted: Admitted,
}

/// WP-F7 §3 and §15's admission of a bundle with its content frames, at session creation: the landing sections against
/// their vehicles, the content resources (ids non-zero and distinct, at most [`resources::PADS_MAX`] pads and
/// [`resources::FRAME_APERTURES_MAX`] frame apertures, every landing area's pad usable), then §3.3's bounds.
pub fn admit(bundle: &Bundle, frames: &[ContentFrame]) -> Result<Resources, String> {
    section::admit(bundle)?;
    let environments: Vec<(&str, &uc_pack::Pack)> = bundle
        .sections
        .iter()
        .filter_map(|s| match &s.body {
            uc_pack::Body::Environment(p) => Some((s.id.as_str(), p)),
            _ => None,
        })
        .collect();
    // The caps first, on counts, before any table is built (review r3 of PR #111, finding 4).
    let (n_pads, n_apertures) = resources::count(frames, &environments);
    if n_pads > resources::PADS_MAX {
        return Err(format!("{n_pads} pads exceed the {} a bundle admits (WP-F7 §15)", resources::PADS_MAX));
    }
    if n_apertures > resources::FRAME_APERTURES_MAX {
        return Err(format!(
            "{n_apertures} frame apertures exceed the {} a bundle admits (WP-F7 §15)",
            resources::FRAME_APERTURES_MAX
        ));
    }
    let (pads, apertures) = resources::derive(frames, &environments);
    let section = |e: u32| environments[e as usize].0;
    let ids: Vec<u64> = pads.iter().map(|p| p.id).chain(apertures.iter().map(|a| a.id)).collect();
    resources::check_ids(&ids, |i| match pads.get(i) {
        Some(p) => format!("pad {} of {}", p.name, section(p.environment)),
        None => {
            let a = &apertures[i - pads.len()];
            format!("aperture {} of {}", a.name, section(a.environment))
        }
    })?;
    // §15: a landing area names a usable pad (a route names it to be landed on).
    if let Some(w) = bundle.sections.iter().find_map(|s| match &s.body {
        uc_pack::Body::World(w) => Some(w),
        _ => None,
    }) {
        for l in &w.landing_areas {
            let pad = pads.iter().find(|p| p.frame == l.frame + 1 && section(p.environment) == l.environment && p.name == l.pad);
            match pad {
                Some(p) if p.usable() => {}
                Some(p) => {
                    return Err(format!(
                        "landing area {}: its pad {} is unusable (no dimensions within 1 to 2²⁵ mm, or a basis that is not a rotation; WP-F7 §3.2, §15)",
                        l.guid, p.name
                    ));
                }
                None => return Err(format!("landing area {}: no pad {} in a bound environment", l.guid, l.pad)),
            }
        }
    }
    let admitted = admission::admit(bundle, frames)?;
    Ok(Resources { pads, apertures, admitted })
}
