//! The `world` section (kind 4; WP-F3 §2): the route's frames, bodies, landing areas and quantum destinations, in the
//! contact sections' basis (X forward, Y right, Z up). Placements are micrometres in `i64` and quaternions F4's
//! `(x, y, z, w)` at 2³⁰. Every value whose unit, epoch or meaning prep had to decide is an [`Interpreted`]: the source's
//! raw evidence, the rule that converts it, the result, and whether the interpretation is sourced or declared (F0
//! decision 2). Structural checks live here; checks that need F4's rotation rules or other sections are the rules'
//! (`uc_rules::content`).
//!
//! Schema 1 is WP-F3's. Schema 2 (WP-F5 §4.3) gives each body three more `Interpreted` fields, appended to the body's
//! wire layout: `atmosphere_height`, `base_temperature` and `pressure_linear_falloff`. A body holds the three exactly
//! from schema 2 ([`World::validate`]).
//!
//! Schema 3 (WP-F6 §3.1) is schema 2 with each destination's `on_parent_surface` ([`SurfaceFlag`]: its
//! `StarMapObjectType`'s field as authored, and the note naming the type record) appended to the destination's wire
//! layout. Schema-3 destinations are their own wire type, so schemas 1 and 2 decode and encode the old destination
//! layout byte for byte, their in-memory flag `None`. All three schemas decode.
use anyhow::{Context, Result, bail, ensure};
use bincode::Options;
use serde::{Deserialize, Serialize};
use std::collections::BTreeSet;

/// What a path segment names (WP-F3, amendments): a child object container, or a placed SOC entity.
#[derive(Copy, Clone, Debug, PartialEq, Eq, PartialOrd, Ord, Hash, Deserialize, Serialize)]
pub enum SegmentKind {
    /// A `Child` container, named by its `@entityName`.
    Container,
    /// A placed entity, named by its `EntityCryGUID`.
    Entity,
}
/// One step of a placement path: what it names, the name verbatim, and its zero-based occurrence among same-named
/// siblings in source order.
#[derive(Clone, Debug, PartialEq, Eq, PartialOrd, Ord, Hash, Deserialize, Serialize)]
pub struct Segment {
    pub kind: SegmentKind,
    pub name: String,
    pub occurrence: u32,
}
impl Segment {
    pub fn container(name: impl Into<String>) -> Self {
        Segment { kind: SegmentKind::Container, name: name.into(), occurrence: 0 }
    }
    pub fn entity(guid: impl Into<String>) -> Self {
        Segment { kind: SegmentKind::Entity, name: guid.into(), occurrence: 0 }
    }
}
/// A placement's identity from the system root (§2): compared segment by segment, never as joined text.
pub type Path = Vec<Segment>;

/// The canonical text form of a path (§3): `<c|e><byte length>:<name>@<occurrence>;` per segment. Injective: the
/// kind letter and the length bound the name, and `;` ends the occurrence.
pub fn path_id(path: &[Segment]) -> String {
    path.iter()
        .map(|s| {
            let k = match s.kind {
                SegmentKind::Container => 'c',
                SegmentKind::Entity => 'e',
            };
            format!("{k}{}:{}@{};", s.name.len(), s.name, s.occurrence)
        })
        .collect()
}

#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum FrameKind {
    System,
    Star,
    Body,
    LagrangePoint,
    Station,
    City,
    Interior,
}
#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum Provenance {
    Sourced,
    Declared,
}
/// How a frame's transform in its parent was obtained: one provenance per factor, in composition order (one for a
/// plain placement; gateway then join for an instanced interior, §4), and its note.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Link {
    pub factors: Vec<Provenance>,
    pub note: u16,
}
/// A physics grid's extent in its frame's coordinates (§2).
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum Extent {
    Sphere { radius_um: i64 },
    Box { min_um: [i64; 3], max_um: [i64; 3] },
    /// Every point in the frame (a declared approximation, such as a hangar's vis-area).
    WholeFrame,
}
/// The largest sphere radius admitted, 2⁵⁰ µm (§5.3 "Containment").
pub const SPHERE_MAX_UM: i64 = 1 << 50;
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Grid {
    /// The grid's record or entity GUID.
    pub id: String,
    /// The authored gravity vector, µm/s², pack basis.
    pub gravity_um_s2: [i64; 3],
    pub inherit_gravity: bool,
    pub extent: Extent,
    pub extent_provenance: Provenance,
    pub note: u16,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Frame {
    pub path: Path,
    /// The authored entity GUID; empty where the placement has none.
    pub guid: String,
    /// An earlier frame; `None` only for the first frame, the system root.
    pub parent: Option<u32>,
    pub translation_um: [i64; 3],
    /// F4's quaternion `(x, y, z, w)` at 2³⁰; canonical form is checked by the rules.
    pub orientation: [i32; 4],
    pub kind: FrameKind,
    pub kind_provenance: Provenance,
    /// The id of the environment section whose pack millimetres are this frame's coordinates.
    pub environment: Option<String>,
    pub link: Link,
    pub grid: Option<Grid>,
}
/// A dropped wrapper placement (§2 "Collapsed links") and the frame it resolves to.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Collapsed {
    pub path: Path,
    pub target: u32,
}

/// The source's evidence, exactly as held.
#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum Raw {
    /// A text value: `digits × 10^−scale`, `scale ≤ 60`.
    Decimal { digits: i64, scale: u8 },
    /// A DataCore single-precision field's IEEE bits (finite).
    F32 { bits: u32 },
}
impl Raw {
    /// Parse float text exactly (WP-F3, amendments): an optional sign, digits, an optional point and an optional
    /// exponent, as the containers write `@pos` and `@rot`. The exponent is folded into the scale (at most 60); the
    /// significant digits must fit `i64`.
    pub fn parse_decimal(s: &str) -> Result<Raw> {
        let t = s.trim();
        let (mantissa, exp) = match t.find(['e', 'E']) {
            Some(i) => {
                let e: i32 = t[i + 1..].parse().with_context(|| format!("bad exponent: {s:?}"))?;
                (&t[..i], e)
            }
            None => (t, 0),
        };
        let (neg, body) = match mantissa.strip_prefix('-') {
            Some(b) => (true, b),
            None => (false, mantissa.strip_prefix('+').unwrap_or(mantissa)),
        };
        let (int, frac) = body.split_once('.').unwrap_or((body, ""));
        ensure!(
            !(int.is_empty() && frac.is_empty())
                && int.bytes().chain(frac.bytes()).all(|b| b.is_ascii_digit()),
            "not a decimal: {s:?}"
        );
        let mut v: i128 = 0;
        for b in int.bytes().chain(frac.bytes()) {
            v = v
                .checked_mul(10)
                .and_then(|v| v.checked_add(i128::from(b - b'0')))
                .with_context(|| format!("decimal overflows: {s:?}"))?;
        }
        // The scale in a wide checked type, decided before any expansion (review r1).
        let mut scale = i64::try_from(frac.len()).unwrap_or(i64::MAX) - i64::from(exp);
        ensure!(scale <= 60, "more than 60 fractional digits: {s:?}");
        // Zero with a positive net exponent is zero at scale 0; a zero's own fractional digits keep their scale.
        if v == 0 && scale < 0 {
            scale = 0;
        }
        // i64 digits have at most 19 digits: a larger expansion always overflows.
        ensure!(scale >= -19, "decimal overflows: {s:?}");
        while scale < 0 {
            v = v.checked_mul(10).with_context(|| format!("decimal overflows: {s:?}"))?;
            scale += 1;
        }
        let v = if neg { -v } else { v };
        let digits = i64::try_from(v).with_context(|| format!("decimal overflows i64 digits: {s:?}"))?;
        Ok(Raw::Decimal { digits, scale: scale as u8 })
    }
    /// The raw-evidence contract: a finite float, a scale of at most 60.
    pub fn check(self) -> Result<()> {
        match self {
            Raw::Decimal { scale, .. } => ensure!(scale <= 60, "a decimal with more than 60 fractional digits"),
            Raw::F32 { bits } => ensure!((bits >> 23) & 0xff != 0xff, "a float that is not finite"),
        }
        Ok(())
    }
    fn is_zero(self) -> bool {
        match self {
            Raw::Decimal { digits, .. } => digits == 0,
            Raw::F32 { bits } => bits & 0x7fff_ffff == 0,
        }
    }
    fn is_negative(self) -> bool {
        match self {
            Raw::Decimal { digits, .. } => digits < 0,
            Raw::F32 { bits } => bits >> 31 == 1 && !self.is_zero(),
        }
    }
    /// The exact value times `factor`, rounded once half away from zero (§2 "One final rounding"); `None` when it does
    /// not fit `i64` or the raw value is malformed.
    pub fn scaled(self, factor: i64) -> Option<i64> {
        match self {
            Raw::Decimal { digits, scale } => {
                if scale > 60 {
                    return None;
                }
                let num = i128::from(digits) * i128::from(factor);
                // |num| ≤ 2⁶³ · 2⁶³ = 2¹²⁶ < ½ · 10³⁹ for any i64 digits and factor (the Kilometres factor is 10⁹):
                // from scale 39 the value is below one half. Up to scale 38, 10^scale fits i128 and the division is
                // exact (review r3: a scale-only bound of 27 dropped 10¹⁸ × 10⁻²⁷ km, which is 1 µm).
                if scale >= 39 {
                    return Some(0);
                }
                i64::try_from(div_half_away(num, 10i128.pow(u32::from(scale)))).ok()
            }
            Raw::F32 { bits } => {
                let exp = (bits >> 23) & 0xff;
                let frac = i128::from(bits & 0x7f_ffff);
                if exp == 0xff {
                    return None;
                }
                let (m, e) = if exp == 0 { (frac, -149i32) } else { (frac | 1 << 23, exp as i32 - 150) };
                let p = m * i128::from(factor).abs();
                let magnitude = if p == 0 {
                    0
                } else if e >= 0 {
                    // Decide the magnitude before shifting (§2): a shift that drops bits never happens. Up to 2⁶⁴ is
                    // shifted in i128; the sign-dependent i64 limit (2⁶³ negative, 2⁶³ − 1 positive) is applied below.
                    let bitlen = 128 - p.leading_zeros() as i32;
                    if bitlen + e > 64 {
                        return None;
                    }
                    p << e
                } else if -e >= 127 {
                    // p < 2⁴⁷ ≤ 2^(−e−1): below one half, so zero, without materialising 2^−e.
                    0
                } else {
                    div_half_away(p, 1i128 << -e)
                };
                let negative = (bits >> 31 == 1) != (factor < 0);
                let v = if negative { -magnitude } else { magnitude };
                i64::try_from(v).ok()
            }
        }
    }
}
/// `n ÷ d` rounded half away from zero (`d > 0`).
fn div_half_away(n: i128, d: i128) -> i128 {
    let q = n / d;
    let r = n % d;
    // |r| ≥ d − |r| rather than 2|r| ≥ d: no overflow for d up to 10³⁸.
    if r.abs() >= d - r.abs() { q + n.signum() } else { q }
}

/// An interpretation rule (§2). Each field admits only some of them ([`Field::models`]).
#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub enum Model {
    HoursPerRevolution,
    SecondsPerRevolution,
    Degrees,
    DeclaredConstant,
    Atmospheres,
    Bar,
    Pascals,
    MetresPerSecondSquared,
    Metres,
    Fraction,
    /// Kilometres to micrometres (WP-F5 §4.3: the ALE's `AtmoHeight`).
    Kilometres,
    /// Kelvin to millikelvin (WP-F5 §4.3: the atmosphere state's base temperature).
    Kelvin,
}
impl Model {
    /// The factor from the raw value to the field's unit; `None` for `DeclaredConstant`.
    pub fn factor(self) -> Option<i64> {
        Some(match self {
            Model::HoursPerRevolution => 3_600_000,
            Model::SecondsPerRevolution => 1_000,
            Model::Degrees => 1_000_000,
            Model::DeclaredConstant => return None,
            Model::Atmospheres => 101_325,
            Model::Bar => 100_000,
            Model::Pascals => 1,
            Model::MetresPerSecondSquared | Model::Metres | Model::Fraction => 1_000_000,
            Model::Kilometres => 1_000_000_000,
            Model::Kelvin => 1_000,
        })
    }
}
#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Interpreted {
    pub raw: Option<Raw>,
    pub model: Model,
    /// The value in the field's unit.
    pub si: i64,
    pub provenance: Provenance,
    pub note: u16,
}
impl Interpreted {
    /// Interpret `raw` by `model` (an extraction helper): the conversion and the field's checks.
    pub fn new(field: Field, raw: Raw, model: Model, provenance: Provenance, note: u16) -> Result<Self> {
        let factor = model.factor().context("a declared constant has no raw value")?;
        let si = raw.scaled(factor).with_context(|| format!("{field:?}: {raw:?} out of range under {model:?}"))?;
        let v = Interpreted { raw: Some(raw), model, si, provenance, note };
        field.check(&v, u16::MAX as usize + 1)?;
        Ok(v)
    }
}
/// The fields that carry an [`Interpreted`], each with its allowed models, unit range and provenance (§2's table).
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum Field {
    RotationPeriod,
    RotationPhase,
    SurfacePressure,
    SurfaceGravity,
    GravityDecayAltitude,
    TerrainOffset,
    TerrainScale,
    /// µm: the ALE's `atmoParams.General.AtmoHeight` (schema 2).
    AtmosphereHeight,
    /// mK: the atmosphere state template's temperature (schema 2).
    BaseTemperature,
    /// ppm: `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` (schema 2).
    PressureLinearFalloff,
}
impl Field {
    fn models(self) -> &'static [Model] {
        use Model::*;
        match self {
            Field::RotationPeriod => &[HoursPerRevolution, SecondsPerRevolution],
            Field::RotationPhase => &[Degrees, DeclaredConstant],
            Field::SurfacePressure => &[Atmospheres, Bar, Pascals],
            Field::SurfaceGravity => &[MetresPerSecondSquared],
            Field::GravityDecayAltitude | Field::TerrainScale => &[Metres],
            Field::TerrainOffset | Field::PressureLinearFalloff => &[Fraction],
            Field::AtmosphereHeight => &[Kilometres],
            Field::BaseTemperature => &[Kelvin],
        }
    }
    fn range(self, si: i64) -> bool {
        match self {
            Field::RotationPeriod => (0..=1 << 53).contains(&si),
            Field::RotationPhase => (0..360_000_000).contains(&si),
            Field::SurfacePressure | Field::GravityDecayAltitude => si >= 0,
            Field::SurfaceGravity => true,
            Field::TerrainOffset | Field::PressureLinearFalloff => (0..=1_000_000).contains(&si),
            Field::TerrainScale => si > 0,
            Field::AtmosphereHeight | Field::BaseTemperature => si >= 0,
        }
    }
    /// Decode's check: model, raw presence, provenance, the recomputed `si`, its range and the note.
    pub fn check(self, v: &Interpreted, notes: usize) -> Result<()> {
        ensure!(self.models().contains(&v.model), "{self:?}: model {:?} not allowed", v.model);
        ensure!(usize::from(v.note) < notes, "{self:?}: note {} out of range", v.note);
        if let Some(raw) = v.raw {
            raw.check()?;
        }
        // WP-F5 §4.3's raw encodings (code review r3): the ALE's AtmoHeight is text, the state template's temperature
        // and PressureLinearFalloffInterpolation are DataCore floats. Checked here, whatever the body's pressure.
        match (self, v.raw) {
            (Field::AtmosphereHeight, Some(Raw::F32 { .. })) => bail!("{self:?}: the raw value must be a decimal"),
            (Field::BaseTemperature | Field::PressureLinearFalloff, Some(Raw::Decimal { .. })) => {
                bail!("{self:?}: the raw value must be an f32")
            }
            _ => {}
        }
        match (v.model.factor(), v.raw) {
            (None, raw) => {
                ensure!(raw.is_none(), "{self:?}: a declared constant has no raw value");
                ensure!(v.provenance == Provenance::Declared, "{self:?}: a declared constant is declared");
            }
            (Some(_), None) => bail!("{self:?}: model {:?} needs a raw value", v.model),
            (Some(f), Some(raw)) => {
                ensure!(raw.scaled(f) == Some(v.si), "{self:?}: si {} is not {raw:?} under {:?}", v.si, v.model);
                if self == Field::RotationPeriod {
                    ensure!(!raw.is_negative(), "a rotation period is not negative");
                    ensure!(v.si != 0 || raw.is_zero(), "a positive rotation period rounds to zero ms");
                }
            }
        }
        ensure!(self.range(v.si), "{self:?}: si {} out of range", v.si);
        Ok(())
    }
}
/// A recorded field kept as evidence only (a record path and its raw value), such as a temperature or a docking flag.
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Recorded {
    pub path: String,
    pub raw: Raw,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Body {
    pub frame: u32,
    pub terrain_radius_um: i64,
    pub surface_gravity: Interpreted,
    pub gravity_decay_altitude: Interpreted,
    pub surface_pressure: Interpreted,
    /// The atmosphere's other recorded fields (temperature, humidity, composition, the optical heights), raw.
    pub atmosphere: Vec<Recorded>,
    /// ppm, pack basis.
    pub spin_axis: [i32; 3],
    pub rotation_period: Interpreted,
    pub rotation_phase_at_epoch: Interpreted,
    /// Schema 2 (WP-F5 §4.3), present exactly then: the atmosphere's height above the terrain radius (µm).
    #[serde(default)]
    pub atmosphere_height: Option<Interpreted>,
    /// Schema 2: the atmosphere state template's base temperature (mK).
    #[serde(default)]
    pub base_temperature: Option<Interpreted>,
    /// Schema 2: the pressure profile's linear-falloff interpolation (ppm), its source in the note.
    #[serde(default)]
    pub pressure_linear_falloff: Option<Interpreted>,
}
impl Body {
    /// The schema-2 fields with their [`Field`]s.
    fn schema2(&self) -> [(Field, Option<&Interpreted>); 3] {
        [
            (Field::AtmosphereHeight, self.atmosphere_height.as_ref()),
            (Field::BaseTemperature, self.base_temperature.as_ref()),
            (Field::PressureLinearFalloff, self.pressure_linear_falloff.as_ref()),
        ]
    }
}
/// A body as schema 1 lays it out on the wire.
#[derive(Deserialize, Serialize)]
struct BodyV1 {
    frame: u32,
    terrain_radius_um: i64,
    surface_gravity: Interpreted,
    gravity_decay_altitude: Interpreted,
    surface_pressure: Interpreted,
    atmosphere: Vec<Recorded>,
    spin_axis: [i32; 3],
    rotation_period: Interpreted,
    rotation_phase_at_epoch: Interpreted,
}
/// A body as schema 2 lays it out: schema 1's fields, then the three new ones.
#[derive(Deserialize, Serialize)]
struct BodyV2 {
    v1: BodyV1,
    atmosphere_height: Interpreted,
    base_temperature: Interpreted,
    pressure_linear_falloff: Interpreted,
}
/// The section's wire layout, generic over the body and destination layouts.
#[derive(Deserialize, Serialize)]
struct WireWorld<B, D> {
    frames: Vec<Frame>,
    collapsed: Vec<Collapsed>,
    bodies: Vec<B>,
    landing_areas: Vec<LandingArea>,
    destinations: Vec<D>,
    notes: Vec<String>,
}
impl BodyV1 {
    fn of(b: &Body) -> Self {
        BodyV1 {
            frame: b.frame,
            terrain_radius_um: b.terrain_radius_um,
            surface_gravity: b.surface_gravity,
            gravity_decay_altitude: b.gravity_decay_altitude,
            surface_pressure: b.surface_pressure,
            atmosphere: b.atmosphere.clone(),
            spin_axis: b.spin_axis,
            rotation_period: b.rotation_period,
            rotation_phase_at_epoch: b.rotation_phase_at_epoch,
        }
    }
    fn body(self, schema2: Option<[Interpreted; 3]>) -> Body {
        let [h, t, f] = schema2.map_or([None; 3], |v| v.map(Some));
        Body {
            frame: self.frame,
            terrain_radius_um: self.terrain_radius_um,
            surface_gravity: self.surface_gravity,
            gravity_decay_altitude: self.gravity_decay_altitude,
            surface_pressure: self.surface_pressure,
            atmosphere: self.atmosphere,
            spin_axis: self.spin_axis,
            rotation_period: self.rotation_period,
            rotation_phase_at_epoch: self.rotation_phase_at_epoch,
            atmosphere_height: h,
            base_temperature: t,
            pressure_linear_falloff: f,
        }
    }
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct LandingArea {
    pub frame: u32,
    pub environment: String,
    /// The environment frame id the route pinned (the mount occurrence).
    pub mount: String,
    pub guid: String,
    /// The pose id in the environment section: `mount + "/" + guid`.
    pub pad: String,
    /// The docking class and flags from `landingarea.xml`, as recorded.
    pub docking: Vec<Recorded>,
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct Destination {
    pub frame: u32,
    pub marker_um: [i64; 3],
    pub marker_provenance: Provenance,
    pub record: String,
    pub record_guid: String,
    pub adoption_radius_um: i64,
    pub arrival_radius_um: i64,
    pub obstruction_radius_um: i64,
    pub detection_offset_um: i64,
    pub note: u16,
    /// Schema 3 (WP-F6 §3.1), present exactly then: whether the destination lies on its parent's surface.
    #[serde(default)]
    pub on_parent_surface: Option<SurfaceFlag>,
}
/// A destination's `StarMapObjectType.onParentSurface`, as authored (Sourced: a DataCore field, read by the extractor
/// from the type record the destination's `StarMapObject` names), with the note naming that type record.
#[derive(Copy, Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct SurfaceFlag {
    pub value: bool,
    pub note: u16,
}
/// A destination as schemas 1 and 2 lay it out on the wire (WP-F3's layout, unchanged).
#[derive(Deserialize, Serialize)]
struct DestinationV1 {
    frame: u32,
    marker_um: [i64; 3],
    marker_provenance: Provenance,
    record: String,
    record_guid: String,
    adoption_radius_um: i64,
    arrival_radius_um: i64,
    obstruction_radius_um: i64,
    detection_offset_um: i64,
    note: u16,
}
/// A destination as schema 3 lays it out: the old layout, then the flag and its note.
#[derive(Deserialize, Serialize)]
struct DestinationV3 {
    v1: DestinationV1,
    on_parent_surface: bool,
    surface_note: u16,
}
impl DestinationV1 {
    fn of(d: &Destination) -> Self {
        DestinationV1 {
            frame: d.frame,
            marker_um: d.marker_um,
            marker_provenance: d.marker_provenance,
            record: d.record.clone(),
            record_guid: d.record_guid.clone(),
            adoption_radius_um: d.adoption_radius_um,
            arrival_radius_um: d.arrival_radius_um,
            obstruction_radius_um: d.obstruction_radius_um,
            detection_offset_um: d.detection_offset_um,
            note: d.note,
        }
    }
    fn destination(self, on_parent_surface: Option<SurfaceFlag>) -> Destination {
        Destination {
            frame: self.frame,
            marker_um: self.marker_um,
            marker_provenance: self.marker_provenance,
            record: self.record,
            record_guid: self.record_guid,
            adoption_radius_um: self.adoption_radius_um,
            arrival_radius_um: self.arrival_radius_um,
            obstruction_radius_um: self.obstruction_radius_um,
            detection_offset_um: self.detection_offset_um,
            note: self.note,
            on_parent_surface,
        }
    }
}
#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
pub struct World {
    pub frames: Vec<Frame>,
    pub collapsed: Vec<Collapsed>,
    pub bodies: Vec<Body>,
    pub landing_areas: Vec<LandingArea>,
    pub destinations: Vec<Destination>,
    /// Provenance notes: record paths and, for the client, `StarCitizen.exe <version> sub_<addr>`.
    pub notes: Vec<String>,
}
impl World {
    /// The payload of a section of `schema` (WP-F5 §4.3: schema 1 omits the schema-2 body fields; WP-F6 §3.1: schemas
    /// 1 and 2 omit the schema-3 destination flag).
    pub(crate) fn wire(&self, schema: u32) -> Result<Vec<u8>> {
        fn wire<B, D>(w: &World, bodies: Vec<B>, destinations: Vec<D>) -> WireWorld<B, D> {
            WireWorld {
                frames: w.frames.clone(),
                collapsed: w.collapsed.clone(),
                bodies,
                landing_areas: w.landing_areas.clone(),
                destinations,
                notes: w.notes.clone(),
            }
        }
        let v2_bodies = || -> Result<Vec<BodyV2>> {
            let mut bodies = Vec::with_capacity(self.bodies.len());
            for b in &self.bodies {
                let need = |v: Option<Interpreted>| v.context("a schema-2 body lacks a schema-2 field");
                bodies.push(BodyV2 {
                    v1: BodyV1::of(b),
                    atmosphere_height: need(b.atmosphere_height)?,
                    base_temperature: need(b.base_temperature)?,
                    pressure_linear_falloff: need(b.pressure_linear_falloff)?,
                });
            }
            Ok(bodies)
        };
        let v1_destinations = || self.destinations.iter().map(DestinationV1::of).collect::<Vec<_>>();
        Ok(match schema {
            1 => crate::options()
                .serialize(&wire(self, self.bodies.iter().map(BodyV1::of).collect(), v1_destinations()))?,
            2 => crate::options().serialize(&wire(self, v2_bodies()?, v1_destinations()))?,
            3 => {
                let mut destinations = Vec::with_capacity(self.destinations.len());
                for d in &self.destinations {
                    let flag = d.on_parent_surface.context("a schema-3 destination lacks on_parent_surface")?;
                    destinations.push(DestinationV3 {
                        v1: DestinationV1::of(d),
                        on_parent_surface: flag.value,
                        surface_note: flag.note,
                    });
                }
                crate::options().serialize(&wire(self, v2_bodies()?, destinations))?
            }
            other => bail!("world schema {other} is unknown"),
        })
    }
    /// Decode a payload of `schema` exactly (no trailing bytes).
    pub(crate) fn from_wire(payload: &[u8], schema: u32) -> Result<Self> {
        fn world<B, D>(w: WireWorld<B, D>, body: impl Fn(B) -> Body, destination: impl Fn(D) -> Destination) -> World {
            World {
                frames: w.frames,
                collapsed: w.collapsed,
                bodies: w.bodies.into_iter().map(body).collect(),
                landing_areas: w.landing_areas,
                destinations: w.destinations.into_iter().map(destination).collect(),
                notes: w.notes,
            }
        }
        let v2 = |b: BodyV2| b.v1.body(Some([b.atmosphere_height, b.base_temperature, b.pressure_linear_falloff]));
        let old = |d: DestinationV1| d.destination(None);
        Ok(match schema {
            1 => world(crate::exact::<WireWorld<BodyV1, DestinationV1>>(payload)?, |b| b.body(None), old),
            2 => world(crate::exact::<WireWorld<BodyV2, DestinationV1>>(payload)?, v2, old),
            3 => world(crate::exact::<WireWorld<BodyV2, DestinationV3>>(payload)?, v2, |d| {
                d.v1.destination(Some(SurfaceFlag { value: d.on_parent_surface, note: d.surface_note }))
            }),
            other => bail!("world schema {other} is unknown"),
        })
    }

    /// The section's structural contract (WP-F3 §2) for a section of `schema`: the codec runs it on encode and
    /// decode, and the rules run it before deriving content frames from a bundle they did not decode. A body of
    /// schema 2 or 3 holds the three schema-2 fields, each checked by its [`Field`]; a schema-1 body holds none of them.
    /// A schema-3 destination holds its surface flag, with its note in range; a destination of schema 1 or 2 holds none.
    pub fn validate(&self, schema: u32) -> Result<()> {
        ensure!(matches!(schema, 1..=3), "world schema {schema} is unknown");
        let n = self.frames.len();
        let notes = self.notes.len();
        let note = |id: u16, what: &str| -> Result<()> {
            ensure!(usize::from(id) < notes, "{what}: note {id} out of range");
            Ok(())
        };
        ensure!(n > 0, "a world has a system frame");
        let mut paths = BTreeSet::new();
        for (i, f) in self.frames.iter().enumerate() {
            let what = path_id(&f.path);
            ensure!(!f.path.is_empty(), "frame {i} without a path");
            ensure!(paths.insert(&f.path), "duplicate frame path {what}");
            match (i, f.parent) {
                (0, None) => ensure!(f.kind == FrameKind::System, "the first frame is the system"),
                (0, Some(_)) => bail!("the system frame has no parent"),
                (_, None) => bail!("frame {what} has no parent"),
                (_, Some(p)) => ensure!((p as usize) < i, "frame {what}: parent {p} is not earlier"),
            }
            let q2: i128 = f.orientation.iter().map(|&c| i128::from(c) * i128::from(c)).sum();
            ensure!(q2 > 0 && q2 <= 1 << 62, "frame {what}: orientation norm out of range");
            ensure!(!f.link.factors.is_empty(), "frame {what}: link without factors");
            note(f.link.note, &what)?;
            if let Some(env) = &f.environment {
                ensure!(!env.is_empty(), "frame {what}: empty environment id");
            }
            if let Some(g) = &f.grid {
                note(g.note, &what)?;
                match g.extent {
                    Extent::Sphere { radius_um } => ensure!(
                        (0..=SPHERE_MAX_UM).contains(&radius_um),
                        "frame {what}: grid radius out of range"
                    ),
                    Extent::Box { min_um, max_um } => ensure!(
                        (0..3).all(|k| min_um[k] <= max_um[k]),
                        "frame {what}: grid box inverted"
                    ),
                    Extent::WholeFrame => {}
                }
            }
        }
        for c in &self.collapsed {
            let what = path_id(&c.path);
            ensure!(!c.path.is_empty() && (c.target as usize) < n, "collapsed {what}: bad target");
            ensure!(paths.insert(&c.path), "collapsed {what} is also a frame or repeated");
        }
        // Every body frame has exactly one body record and a grid extent (review r1): without them its gravity would
        // read as an ordinary grid's.
        for (i, f) in self.frames.iter().enumerate() {
            if f.kind == FrameKind::Body {
                ensure!(
                    self.bodies.iter().filter(|b| b.frame as usize == i).count() == 1,
                    "body frame {} needs exactly one body record",
                    path_id(&f.path)
                );
                ensure!(f.grid.is_some(), "body frame {} needs its body grid", path_id(&f.path));
            }
        }
        for r in self
            .bodies
            .iter()
            .flat_map(|b| &b.atmosphere)
            .chain(self.landing_areas.iter().flat_map(|l| &l.docking))
        {
            r.raw.check().with_context(|| format!("recorded {}", r.path))?;
        }
        let mut bodies = BTreeSet::new();
        for b in &self.bodies {
            let f = self.frames.get(b.frame as usize).context("body frame out of range")?;
            ensure!(f.kind == FrameKind::Body, "body on a frame that is not a body");
            ensure!(bodies.insert(b.frame), "two bodies on one frame");
            ensure!(b.terrain_radius_um > 0, "body without a terrain radius");
            ensure!(b.spin_axis != [0; 3], "body without a spin axis");
            Field::SurfaceGravity.check(&b.surface_gravity, notes)?;
            Field::GravityDecayAltitude.check(&b.gravity_decay_altitude, notes)?;
            Field::SurfacePressure.check(&b.surface_pressure, notes)?;
            Field::RotationPeriod.check(&b.rotation_period, notes)?;
            Field::RotationPhase.check(&b.rotation_phase_at_epoch, notes)?;
            for (field, value) in b.schema2() {
                match (schema, value) {
                    (2 | 3, Some(v)) => field.check(v, notes)?,
                    (2 | 3, None) => bail!("a schema-{schema} body lacks {field:?}"),
                    (_, Some(_)) => bail!("a schema-1 body holds {field:?}"),
                    (_, None) => {}
                }
            }
        }
        for l in &self.landing_areas {
            ensure!((l.frame as usize) < n, "landing area {}: frame out of range", l.guid);
            ensure!(!l.guid.is_empty() && !l.mount.is_empty(), "landing area without mount or GUID");
            ensure!(
                l.pad == format!("{}/{}", l.mount, l.guid),
                "landing area {}: pad {} is not its mount and GUID",
                l.guid,
                l.pad
            );
        }
        for d in &self.destinations {
            ensure!((d.frame as usize) < n, "destination {}: frame out of range", d.record);
            note(d.note, &d.record)?;
            ensure!(
                [d.adoption_radius_um, d.arrival_radius_um, d.obstruction_radius_um, d.detection_offset_um]
                    .iter()
                    .all(|&r| r >= 0),
                "destination {}: negative radius",
                d.record
            );
            match (schema, d.on_parent_surface) {
                (3, Some(flag)) => note(flag.note, &format!("destination {} on_parent_surface", d.record))?,
                (3, None) => bail!("destination {}: a schema-3 destination lacks on_parent_surface", d.record),
                (_, Some(_)) => bail!("destination {}: a schema-{schema} destination holds on_parent_surface", d.record),
                (_, None) => {}
            }
        }
        Ok(())
    }
    /// The frame a path names, through a collapsed wrapper if need be.
    pub fn resolve(&self, path: &[Segment]) -> Option<u32> {
        self.frames
            .iter()
            .position(|f| f.path == path)
            .map(|i| i as u32)
            .or_else(|| self.collapsed.iter().find(|c| c.path == path).map(|c| c.target))
    }
    /// One line: frame, body, landing-area and destination counts, and how many values are declared.
    pub fn summary(&self) -> String {
        let declared = self
            .frames
            .iter()
            .filter(|f| f.kind_provenance == Provenance::Declared || f.link.factors.contains(&Provenance::Declared))
            .count()
            + self
                .bodies
                .iter()
                .flat_map(|b| {
                    [
                        Some(&b.surface_gravity),
                        Some(&b.gravity_decay_altitude),
                        Some(&b.surface_pressure),
                        Some(&b.rotation_period),
                        Some(&b.rotation_phase_at_epoch),
                        b.atmosphere_height.as_ref(),
                        b.base_temperature.as_ref(),
                        b.pressure_linear_falloff.as_ref(),
                    ]
                })
                .flatten()
                .filter(|v| v.provenance == Provenance::Declared)
                .count();
        format!(
            "frames={} collapsed={} bodies={} landing_areas={} destinations={} declared={declared}",
            self.frames.len(),
            self.collapsed.len(),
            self.bodies.len(),
            self.landing_areas.len(),
            self.destinations.len()
        )
    }
}
