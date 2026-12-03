//! Synthetic worlds with bodies for WP-F5's integration tests, built the production way (a world section of schema 2
//! that `Content::new` derives and admits). Hurston's values unless a test changes them: a 1,000 km terrain radius,
//! −9.81 m/s², a 10 km decay altitude, an 80 km atmosphere, a 2,000 km grid and an 8,928,000 ms period.
#![allow(dead_code)]
use std::sync::Arc;
use uc_pack::world::{
    Body, Extent, Frame, FrameKind, Grid, Interpreted, Link, Model, Provenance, Raw, Segment, World,
};
use uc_pack::{Body as SectionBody, Bundle, Pack, Section};
use uc_rules::{Content, Requirements};

/// Hurston's period, ms, and one revolution in ticks.
pub const PERIOD_MS: i64 = 8_928_000;
pub const REVOLUTION: u64 = 535_680;
/// Hurston's translation in the star frame, µm (WP-F3 M1).
pub const HURSTON_UM: [i64; 3] = [12_850_457_093_000_000, 0, 0];
pub const KM: i64 = 1_000_000_000;

/// A body's parameters, each in its `si` unit.
#[derive(Clone, Copy, Debug)]
pub struct BodySpec {
    pub terrain_um: i64,
    pub gravity_um_s2: i64,
    pub decay_um: i64,
    pub height_um: i64,
    pub period_ms: i64,
    pub grid_um: i64,
    /// The surface pressure's f32 bits (atmospheres); zero is an airless body.
    pub pressure_bits: u32,
}
impl Default for BodySpec {
    fn default() -> Self {
        BodySpec {
            terrain_um: 1_000 * KM,
            gravity_um_s2: -9_810_000,
            decay_um: 10 * KM,
            height_um: 80 * KM,
            period_ms: PERIOD_MS,
            grid_um: 2_000 * KM,
            pressure_bits: 0.9f32.to_bits(),
        }
    }
}
fn decimal(si: i64, scale: u8) -> Raw {
    Raw::Decimal { digits: si, scale }
}
fn value(raw: Raw, model: Model, si: i64) -> Interpreted {
    Interpreted { raw: Some(raw), model, si, provenance: Provenance::Sourced, note: 0 }
}
impl BodySpec {
    /// The world section's body record on frame `frame`.
    pub fn record(&self, frame: u32) -> Body {
        let f32v = |bits: u32, model: Model| {
            let raw = Raw::F32 { bits };
            value(raw, model, raw.scaled(model.factor().unwrap()).unwrap())
        };
        Body {
            frame,
            terrain_radius_um: self.terrain_um,
            surface_gravity: value(decimal(self.gravity_um_s2, 6), Model::MetresPerSecondSquared, self.gravity_um_s2),
            gravity_decay_altitude: value(decimal(self.decay_um, 6), Model::Metres, self.decay_um),
            surface_pressure: f32v(self.pressure_bits, Model::Atmospheres),
            atmosphere: vec![],
            spin_axis: [0, 0, 1_000_000],
            rotation_period: value(decimal(self.period_ms, 3), Model::SecondsPerRevolution, self.period_ms),
            rotation_phase_at_epoch: Interpreted {
                raw: None,
                model: Model::DeclaredConstant,
                si: 0,
                provenance: Provenance::Declared,
                note: 0,
            },
            atmosphere_height: Some(value(decimal(self.height_um, 9), Model::Kilometres, self.height_um)),
            base_temperature: Some(f32v(323.15f32.to_bits(), Model::Kelvin)),
            pressure_linear_falloff: Some(f32v(0, Model::Fraction)),
        }
    }
    pub fn grid(&self) -> Grid {
        Grid {
            id: "body-grid".into(),
            gravity_um_s2: [0; 3],
            inherit_gravity: false,
            extent: Extent::Sphere { radius_um: self.grid_um },
            extent_provenance: Provenance::Declared,
            note: 0,
        }
    }
}

/// One frame of a synthetic world.
#[derive(Clone, Debug)]
pub struct F {
    pub parent: Option<u32>,
    pub translation_um: [i64; 3],
    pub orientation: [i32; 4],
    pub kind: FrameKind,
    pub grid: Option<Grid>,
    pub body: Option<BodySpec>,
}
impl F {
    pub fn at(parent: u32, translation_um: [i64; 3]) -> Self {
        F {
            parent: Some(parent),
            translation_um,
            orientation: [0, 0, 0, 1 << 30],
            kind: FrameKind::City,
            grid: None,
            body: None,
        }
    }
    pub fn body(parent: u32, translation_um: [i64; 3], spec: BodySpec) -> Self {
        F { kind: FrameKind::Body, grid: Some(spec.grid()), body: Some(spec), ..F::at(parent, translation_um) }
    }
    pub fn turned(mut self, q: [i32; 4]) -> Self {
        self.orientation = q;
        self
    }
    /// A `WholeFrame` grid with an authored vector, not inheriting (the hangars').
    pub fn hangar(parent: u32, translation_um: [i64; 3], gravity: [i64; 3]) -> Self {
        F {
            kind: FrameKind::Interior,
            grid: Some(Grid {
                id: "hangar-grid".into(),
                gravity_um_s2: gravity,
                inherit_gravity: false,
                extent: Extent::WholeFrame,
                extent_provenance: Provenance::Declared,
                note: 0,
            }),
            ..F::at(parent, translation_um)
        }
    }
}

/// A world section of these frames (the first is the system, parentless).
pub fn section(frames: &[F]) -> World {
    World {
        frames: frames
            .iter()
            .enumerate()
            .map(|(i, f)| Frame {
                path: vec![Segment::container(format!("frame{i}"))],
                guid: String::new(),
                parent: if i == 0 { None } else { f.parent },
                translation_um: f.translation_um,
                orientation: f.orientation,
                kind: if i == 0 { FrameKind::System } else { f.kind },
                kind_provenance: Provenance::Declared,
                environment: None,
                link: Link { factors: vec![Provenance::Declared], note: 0 },
                grid: f.grid.clone(),
            })
            .collect(),
        collapsed: vec![],
        bodies: frames
            .iter()
            .enumerate()
            .filter_map(|(i, f)| f.body.map(|b| b.record(i as u32)))
            .collect(),
        landing_areas: vec![],
        destinations: vec![],
        notes: vec!["a synthetic test frame".into()],
    }
}

/// The route's shape (content frame = index + 1): system (1) → star (2) → Hurston (3) → Lorville's city (4, rotated,
/// about 1,000.5 km out) → its XL hangar (5, −9.81 m/s² along its −Z); and star → L1 (6, a zero inheriting sphere) →
/// Green Glade (7, rotated) → its hangar (8, −9.81 m/s² along its −Z).
pub fn route() -> Vec<F> {
    let q = |c: [f64; 4]| uc_rules::flight::Quat::normalise(c).unwrap().0;
    let mut l1 = F::at(1, [11_565_411_328_000_000, 0, 0]);
    l1.kind = FrameKind::LagrangePoint;
    l1.grid = Some(Grid {
        id: "l1-grid".into(),
        gravity_um_s2: [0; 3],
        inherit_gravity: true,
        extent: Extent::Sphere { radius_um: 41_000 * KM },
        extent_provenance: Provenance::Sourced,
        note: 0,
    });
    vec![
        F::at(0, [0; 3]),
        F::at(0, [0; 3]),
        F::body(1, HURSTON_UM, BodySpec::default()),
        F::at(2, [-752_434_615_701, -328_989_165_269, 572_120_273_853]).turned(q([0.43397915, -0.17366207, -0.61993325, 0.63022727])),
        F::hangar(3, [-7_975_467, -103_525, 187_688], [0, 0, -9_810_000]),
        l1,
        F::at(5, [-262_923_203_070, -3_998_772_246_343, -484_614_272_233]).turned(q([0.15411597, -0.12298997, 0.18156298, 0.96340883])),
        F::hangar(6, [2_054_958_520, 1_714_865_619, -105_000_000], [0, 0, -9_810_000]).turned(q([0.0, 0.0, -0.38268477, 0.92387897])),
    ]
}
pub const STAR: u32 = 2;
pub const HURSTON: u32 = 3;
pub const CITY: u32 = 4;
pub const HANGAR: u32 = 5;
pub const L1: u32 = 6;
pub const STATION: u32 = 7;
pub const GG_HANGAR: u32 = 8;

/// The quantum section's fixture (WP-F6 §3): every ship needs one.
pub fn quantum() -> uc_pack::Quantum {
    serde_json::from_str(include_str!("../../../uc-pack/fixtures/quantum.json")).unwrap()
}
pub fn flight() -> uc_pack::flight::Flight {
    serde_json::from_str(include_str!("../../../uc-pack/fixtures/flight.json")).unwrap()
}
fn pack(frame: &str) -> Pack {
    Pack { frame: frame.into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] }
}
/// The content: one ship asset (the synthetic flight section, or `flight`), and the world.
pub fn content_with(world: World, flight: uc_pack::flight::Flight) -> Result<Arc<Content>, String> {
    let bundle = Bundle {
        sections: vec![
            Section::new("ship", SectionBody::Vehicle(pack("ship"))),
            Section::new("ship", SectionBody::Flight(flight)),
            Section::new("ship", SectionBody::Quantum(quantum())),
            Section::new("route", SectionBody::World(world)),
        ],
    };
    Content::new(uc_rules::interior::with_inert_interiors(bundle), [3; 32], &Requirements::rules()).map(Arc::new)
}
pub fn content(frames: &[F]) -> Arc<Content> {
    content_with(section(frames), flight()).unwrap()
}
