//! The quantum route fixture for WP-F6 PR 2's rules tests (`docs/work-packages/WP-F6-quantum-leg.md` §12 "The route
//! fixture"), assembled as `ucsim::toy::route_encoded` assembles it: the Golem (ordinal 0), its zero-delay twin (1),
//! its 1,000 km-range twin (2), the station and hangar environments, and `uc-pack/fixtures/route.json`'s world section.
//! Content frames (world frame k is content frame k + 1): system 1, star 2, planet 3 (spinning), L1 4, station 5
//! (axial), hangar 6 (Interior), city 7, moon 8 (spinning, below the planet), remote 9. Destinations: station 0,
//! planet 1, moon 2, city 3 (on its parent's surface), remote 4.
#![allow(dead_code)]
use std::sync::Arc;
use uc_pack::{Body, Bundle, Pack, Pose, PoseKind, Section, Transform};
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, Create, Fence, Incarnation, Kind, Op, Outcome, Requirements, World,
    flight::{FlightModel, Quat, Reference},
    position::Exact,
    quantum::{Action, Event, QuantumState},
};

pub const STAR: u32 = 2;
pub const PLANET: u32 = 3;
pub const L1: u32 = 4;
pub const STATION: u32 = 5;
pub const HANGAR: u32 = 6;
pub const CITY: u32 = 7;
pub const MOON: u32 = 8;
pub const REMOTE: u32 = 9;
/// Destination ordinals.
pub const D_STATION: u32 = 0;
pub const D_PLANET: u32 = 1;
pub const D_MOON: u32 = 2;
pub const D_CITY: u32 = 3;
pub const D_REMOTE: u32 = 4;
/// Ship ordinals.
pub const GOLEM: u32 = 0;
pub const ZERO_DELAY: u32 = 1;
pub const RANGE_1000_KM: u32 = 2;
/// The planet's centre in the star frame and the station's pivot, mm (the route fixture's transforms).
pub const PLANET_X_MM: i64 = 12_850_457_093_000;
pub const STATION_X_MM: i64 = 11_565_411_328_000 - 3_998_890_000;
pub const S_PER_MM: i128 = 3_600_000;
pub const KM_MM: i64 = 1_000_000;

fn pack(json: &str) -> Pack {
    serde_json::from_str(json).unwrap()
}
pub fn flight() -> uc_pack::Flight {
    serde_json::from_str(include_str!("../../../uc-pack/fixtures/flight.json")).unwrap()
}
pub fn quantum() -> uc_pack::Quantum {
    serde_json::from_str(include_str!("../../../uc-pack/fixtures/quantum.json")).unwrap()
}
pub fn world_section() -> uc_pack::World {
    serde_json::from_str(include_str!("../../../uc-pack/fixtures/route.json")).unwrap()
}
fn hangar() -> Pack {
    let mut hangar = pack(include_str!("../../../uc-pack/fixtures/platform.json"));
    hangar.poses.push(Pose {
        id: "interior/0:a1/pad-guid".into(),
        kind: PoseKind::Pad,
        initial: Transform { origin: [0; 3], axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] },
        motion: None,
        dimensions_mm: Some([30_000, 30_000, 10_000]),
    });
    hangar
}
/// The route bundle with the ships' quantum sections and the world section given.
pub fn bundle_with(ships: Vec<(uc_pack::Flight, uc_pack::Quantum)>, world: uc_pack::World) -> Bundle {
    let mut sections = Vec::new();
    for (i, (f, q)) in ships.into_iter().enumerate() {
        let id = format!("ship{i}");
        sections.push(Section::new(&id, Body::Vehicle(pack(include_str!("../../../uc-pack/fixtures/vehicle.json")))));
        sections.push(Section::new(&id, Body::Flight(f)));
        sections.push(Section::new(&id, Body::Quantum(q)));
    }
    sections.push(Section::new("env/station.socpak", Body::Environment(pack(include_str!("../../../uc-pack/fixtures/platform.json")))));
    sections.push(Section::new("env/hangar.socpak", Body::Environment(hangar())));
    sections.push(Section::new("route", Body::World(world)));
    Bundle { sections }
}
/// The fixture's three ships.
pub fn route_ships() -> Vec<(uc_pack::Flight, uc_pack::Quantum)> {
    let (mut f1, mut q1) = (flight(), quantum());
    f1.quantum.params.calibration_delay_us = 0;
    q1.normal.calibration_delay_us = 0;
    let mut q2 = quantum();
    q2.jump_range = uc_pack::flight::ext::Signed(1_000_000f32.to_bits());
    vec![(flight(), quantum()), (f1, q1), (flight(), q2)]
}
pub fn content_of(ships: Vec<(uc_pack::Flight, uc_pack::Quantum)>, world: uc_pack::World) -> Result<Arc<Content>, String> {
    Content::new(uc_rules::interior::with_inert_interiors(bundle_with(ships, world)), [9; 32], &Requirements::rules()).map(Arc::new)
}
pub fn route_content() -> Arc<Content> {
    content_of(route_ships(), world_section()).unwrap()
}

/// A world and its tick with the quantum events of each tick.
pub struct Q<M: FlightModel = Reference> {
    pub w: World<M>,
    pub tick: u64,
    /// Every quantum event so far, with its tick.
    pub events: Vec<(u64, Event)>,
    /// The outcomes of the last step's commands.
    pub outcomes: Vec<Outcome>,
}
impl<M: FlightModel> Q<M> {
    pub fn on(c: Arc<Content>) -> Self {
        Q { w: World::new(c, UniverseSeed([5; 32])).unwrap(), tick: 0, events: vec![], outcomes: vec![] }
    }
    pub fn route() -> Self {
        Self::on(route_content())
    }
    /// One tick: the commands in stage 1, then stages 2–6. Returns the tick's quantum events in order.
    pub fn step(&mut self, ops: &[Op]) -> Vec<Event> {
        self.tick += 1;
        let mut tick_events = Vec::new();
        self.outcomes = ops
            .iter()
            .map(|op| {
                let o = self.w.apply(op, Tick(self.tick));
                tick_events.extend(o.events.iter());
                o
            })
            .collect();
        tick_events.extend(self.w.advance(Tick(self.tick)));
        self.events.extend(tick_events.iter().map(|e| (self.tick, *e)));
        tick_events
    }
    pub fn run(&mut self, n: u64) {
        for _ in 0..n {
            self.step(&[]);
        }
    }
    /// Run until a tick emits an event with `code` (at most `limit` ticks); the tick.
    pub fn until(&mut self, code: uc_rules::quantum::Code, limit: u64) -> u64 {
        for _ in 0..limit {
            if self.step(&[]).iter().any(|e| e.code == code) {
                return self.tick;
            }
        }
        panic!("no {code:?} within {limit} ticks");
    }
    pub fn e(&self, id: u64) -> &uc_rules::Entity {
        &self.w.entities()[&PersistId(id)]
    }
    pub fn q(&self, id: u64) -> QuantumState {
        self.e(id).ship.as_ref().unwrap().quantum
    }
    pub fn fence(&self, id: u64) -> Fence {
        let e = self.e(id);
        Fence { entity: PersistId(id), generation: u64::from(e.generation), frame: e.frame, membership: e.membership }
    }
    pub fn inc(&self, id: u64) -> Incarnation {
        Incarnation { entity: PersistId(id), generation: u64::from(self.e(id).generation) }
    }
    /// A quantum order by pilot 7 at epoch 1 (the pilot `pilot()` installs).
    pub fn order(&self, id: u64, action: Action, destination: u32) -> Op {
        self.order_by(id, 7, 1, action, destination)
    }
    pub fn order_by(&self, id: u64, pilot: u64, epoch: u64, action: Action, destination: u32) -> Op {
        Op::Quantum { ship: self.inc(id), pilot, epoch, action, destination }
    }
    /// Apply one command now (the next tick's stage 1) without advancing.
    pub fn now(&mut self, op: Op) -> Outcome {
        self.w.apply(&op, Tick(self.tick + 1))
    }
    /// Re-install the world through its encoding after an edit, as the state at the end of `self.tick`.
    pub fn edit(&mut self, f: impl FnOnce(&mut uc_rules::encoding::Decoded)) -> Result<(), uc_core::ruleset::CodecError> {
        let mut d = uc_rules::encoding::decode(&self.w.encode()).unwrap();
        f(&mut d);
        let bytes = uc_rules::encoding::encode(&d.registry, d.entities.iter());
        self.w = World::restore(self.w.content().clone(), self.w.seed(), &bytes, self.tick)?;
        Ok(())
    }
    /// A restore of the current state into a fresh world (the same bytes, the same tick).
    pub fn round_trip(&self) -> Self {
        let w = World::restore(self.w.content().clone(), self.w.seed(), &self.w.encode(), self.tick).expect("restores");
        Q { w, tick: self.tick, events: vec![], outcomes: vec![] }
    }
}

/// `UC_CREATE` of a ship at whole millimetres.
pub fn ship(id: u64, content: u32, frame: u32, pos_mm: [i64; 3], q: [i32; 4]) -> Op {
    Op::Create(Create {
        id: Some(PersistId(id)),
        kind: Kind::Ship,
        frame,
        content,
        pos_mm,
        vel_mm_s: [0; 3],
        orientation: q,
    })
}
pub fn pilot(id: u64, generation: u64) -> Op {
    Op::Pilot { ship: Incarnation { entity: PersistId(id), generation }, actor: 7, epoch: 1 }
}
/// 180° about +Z: body +X faces −X.
pub const FACING_MINUS_X: [i32; 4] = [0, 0, 1 << 30, 0];

pub fn exact_mm(mm: [i64; 3]) -> Exact {
    mm.map(|v| i128::from(v) * S_PER_MM)
}
pub fn applied(o: &Outcome) -> bool {
    o.code == Code::Applied
}
pub fn tagged(o: &Outcome) -> Option<u64> {
    (o.code == Code::Denied && o.result >> 32 == 21).then_some(o.result & 0xffff_ffff)
}
pub fn quat(q: [i32; 4]) -> Quat {
    Quat::from_raw(q).unwrap()
}
