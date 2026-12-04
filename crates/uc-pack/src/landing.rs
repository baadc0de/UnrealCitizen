//! The `landing` section (kind 9, schema 1; WP-F7 §2): one ship's `VehicleLandingGearSystem` in full, every leaf of the
//! record classified by the brief's inventory (`scviewer-core/src/landing_inventory.rs`). Its id is the ship's asset id,
//! as the `vehicle`, `flight` and `quantum` sections'.
//!
//! - **Wire** (pack v2's bincode, declaration order, as kind 6): [`Landing`], then each [`Gear`] in record order with
//!   null gear slots omitted (counted in `null_slots`), each sprung gear's [`Spring`]. Floating leaves are the record's
//!   raw `f32` bits ([`Signed`], any finite value); booleans are one byte (0 or 1).
//! - **The three spring lengths** are used (U): each spring carries them as authored (`raw_lengths`) and after the
//!   client's sanitation ([`sanitise`]: a reversed min and max swapped, a target ≤ 0 replaced by the min, then the target
//!   clamped into `[min, max]`; `StarCitizen.exe 4.10.201.48085 sub_14560ee00`, `sub_145667ff0`) in millimetres by F2's
//!   rounding (the `f32` widened to `f64`, × 1000, half away; WP-F7 row F7-7). The decoder recomputes `lengths_mm`
//!   from the raw bits, so the sanitation is checkable from the bytes alone.
//! - **The join** with the vehicle section's support points is by ordinal: the i-th sprung gear is the i-th support, and
//!   `support` holds that support's id as evidence (empty exactly for a springless gear). The rules check the join at
//!   session creation (`uc_rules::landing`); the codec checks only what this section holds.
//! - [`Landing::validate`] is the codec's check (`Section::validate` runs it on encode, decode and in-memory admission):
//!   finite bits, a consistent "no landing system" form, at most [`GEARS_MAX`] gears, the support id present exactly
//!   when the spring is, and the lengths recomputed. The lengths' range (`0 ≤ min`, `max ≤ 2²⁰` mm) is the rules'
//!   admission bound (WP-F7 §2 "Admission"), not the codec's.
use crate::flight::ext::Signed;
use anyhow::{Result, bail, ensure};
use serde::{Deserialize, Serialize};

/// The most gears a landing section holds (WP-F7 §2, §15: the contact bitmask is a `u32`).
pub const GEARS_MAX: usize = 32;

/// One gear spring (`VehicleLandingGearSpring`).
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Spring {
    /// `lengthMin`, `lengthTarget`, `lengthMax` as authored (metres), bits.
    pub raw_lengths: [Signed; 3],
    /// Min, target and max after the client's sanitation, mm (F2's rounding).
    pub lengths_mm: [i64; 3],
    /// `stiffness`, `damping`, bits: carried (D22).
    pub stiffness: Signed,
    pub damping: Signed,
    /// `offset` (metres) and `rotationalOffset` (degrees), record component order (x, y, z), bits: the support point's
    /// derivation (writer), carried.
    pub offset: [Signed; 3],
    pub rotational_offset: [Signed; 3],
    /// `springBone`: the join's evidence.
    pub spring_bone: String,
    /// `followBoneAnimation`: carried.
    pub follow_bone_animation: bool,
}
/// One `VehicleLandingGear`.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Gear {
    /// The vehicle section's support id this gear joins (by ordinal); empty exactly when `spring` is `None`.
    pub support: String,
    /// `bone`.
    pub bone: String,
    /// `mass`, bits: carried (D22), springless gears included.
    pub mass: Signed,
    /// `spring`; `None` for a springless gear (no support, read by no rule).
    pub spring: Option<Spring>,
}
/// The section's payload: a ship's `VehicleLandingGearSystem`.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Landing {
    /// The record's name; empty when the ship has no landing system.
    pub system: String,
    /// The record's GUID, 16 bytes in record order; zero when the ship has no landing system.
    pub system_guid: [u8; 16],
    /// `altitudeToExtraGears`, bits: carried.
    pub altitude_to_extra_gears: Signed,
    /// `allowReverseDockingRequest`: carried (docking, Phase 2).
    pub allow_reverse_docking_request: bool,
    /// Whether `commandModuleParams` is present (docking of command modules; not landing).
    pub command_module: bool,
    /// `gears[]` in record order, null slots omitted.
    pub gears: Vec<Gear>,
    /// The record's null gear slots, skipped by the writer before reading any field: evidence.
    pub null_slots: u32,
}

fn finite(v: Signed, what: &str) -> Result<()> {
    ensure!(v.0 & 0x7f80_0000 != 0x7f80_0000, "{what} is not a finite f32 (bits {:#010x})", v.0);
    Ok(())
}

/// The client's sanitation of a spring's lengths (`[min, target, max]`, authored order): a reversed min and max are
/// swapped, a target ≤ 0 becomes the min, then the target is clamped into `[min, max]`. Finite inputs only.
pub fn sanitise([min, target, max]: [f32; 3]) -> [f32; 3] {
    let (min, max) = if min > max { (max, min) } else { (min, max) };
    let target = if target <= 0.0 { min } else { target };
    [min, target.clamp(min, max), max]
}
/// Metres to millimetres by F2's rule: the `f32` widened to `f64`, × 1000, rounded half away from zero; `Err` when the
/// result is not an `i64` (review r3 of PR #111, finding 5: never a saturating cast).
pub fn mm(metres: f32) -> Result<i64> {
    let v = libm::round(f64::from(metres) * 1000.0);
    // −2⁶³ ≤ v < 2⁶³, both bounds exact in binary64.
    ensure!(v.is_finite() && (-9.223_372_036_854_775_808e18..9.223_372_036_854_775_808e18).contains(&v), "{metres} m is not a whole number of mm in i64");
    Ok(v as i64)
}
/// A sanitised `[min, target, max]` (metres) in mm ([`mm`] each): the writer converts the triple its one sanitation
/// produced.
pub fn sanitised_mm(sanitised: [f32; 3]) -> Result<[i64; 3]> {
    Ok([mm(sanitised[0])?, mm(sanitised[1])?, mm(sanitised[2])?])
}
/// The sanitised lengths in mm from the raw bits ([`sanitise`], then [`mm`]): the decoder's independent recomputation.
/// `Err` for a non-finite or unrepresentable length.
pub fn lengths_mm(raw: [Signed; 3]) -> Result<[i64; 3]> {
    for (v, name) in raw.iter().zip(["lengthMin", "lengthTarget", "lengthMax"]) {
        finite(*v, name)?;
    }
    sanitised_mm(sanitise(raw.map(Signed::value)))
}

impl Spring {
    fn validate(&self, what: &str) -> Result<()> {
        let [min, target, max] = self.lengths_mm;
        ensure!(min <= target && target <= max, "{what}: lengths {min} / {target} / {max} mm are out of order (min ≤ target ≤ max)");
        let want = lengths_mm(self.raw_lengths).map_err(|e| anyhow::anyhow!("{what}: {e}"))?;
        ensure!(
            want == self.lengths_mm,
            "{what}: lengths_mm {:?} are not the raw lengths after the client's sanitation ({want:?})",
            self.lengths_mm
        );
        finite(self.stiffness, &format!("{what}: stiffness"))?;
        finite(self.damping, &format!("{what}: damping"))?;
        for (k, v) in self.offset.iter().enumerate() {
            finite(*v, &format!("{what}: offset[{k}]"))?;
        }
        for (k, v) in self.rotational_offset.iter().enumerate() {
            finite(*v, &format!("{what}: rotationalOffset[{k}]"))?;
        }
        Ok(())
    }
}

impl Landing {
    /// A ship with no landing system: no name, a zero GUID, zero bits, both flags false, no gears.
    pub fn none() -> Self {
        Landing {
            system: String::new(),
            system_guid: [0; 16],
            altitude_to_extra_gears: Signed(0),
            allow_reverse_docking_request: false,
            command_module: false,
            gears: Vec::new(),
            null_slots: 0,
        }
    }
    /// The sprung gears in record order: the i-th joins the vehicle section's i-th support.
    pub fn sprung(&self) -> impl Iterator<Item = (&Gear, &Spring)> {
        self.gears.iter().filter_map(|g| g.spring.as_ref().map(|s| (g, s)))
    }
    /// `n`: the number of sprung gears.
    pub fn n(&self) -> usize {
        self.sprung().count()
    }
    /// The codec's check, shared by encode, decode and in-memory admission (`Section::validate`).
    pub fn validate(&self) -> Result<()> {
        if self.system.is_empty() {
            ensure!(
                *self == Landing::none(),
                "a landing section without a system must be the empty form (zero GUID, zero bits, both flags false, no gears, no null slots)"
            );
            return Ok(());
        }
        finite(self.altitude_to_extra_gears, "altitudeToExtraGears")?;
        ensure!(
            self.gears.len() <= GEARS_MAX,
            "{} gears exceed the {GEARS_MAX} a landing section admits (WP-F7 §2: the contact bitmask)",
            self.gears.len()
        );
        for (i, g) in self.gears.iter().enumerate() {
            let what = format!("gear {i} ({})", g.bone);
            ensure!(!g.bone.is_empty(), "gear {i}: an empty bone name");
            finite(g.mass, &format!("{what}: mass"))?;
            match &g.spring {
                Some(s) => {
                    ensure!(!g.support.is_empty(), "{what}: a sprung gear names its support");
                    s.validate(&what)?;
                }
                None if !g.support.is_empty() => bail!("{what}: a springless gear names a support ({})", g.support),
                None => {}
            }
        }
        Ok(())
    }
    /// One line: the system, its gear counts and each sprung gear's sanitised lengths.
    pub fn summary(&self) -> String {
        let lengths: Vec<String> = self
            .sprung()
            .map(|(g, s)| format!("{}:{}/{}/{}", g.support, s.lengths_mm[0], s.lengths_mm[1], s.lengths_mm[2]))
            .collect();
        format!(
            "system={} gears={} sprung={} null_slots={} command_module={} lengths_mm={}",
            if self.system.is_empty() { "-" } else { &self.system },
            self.gears.len(),
            self.n(),
            self.null_slots,
            self.command_module,
            lengths.join(",")
        )
    }
}
