//! The world harness shared by WP-F5's integration tests: a world and its tick, commands, exact placement and an
//! independent quantised rotation.
#![allow(dead_code)]
use std::sync::Arc;
use uc_protocol::{PersistId, Tick, UniverseSeed};
use uc_rules::{
    Code, Content, Create, Fence, Kind, Op, World, encoding,
    flight::{Environment, FlightModel, Quat, Reference},
    position::Exact,
};

/// A world and its tick: each `step` applies its commands at the next tick, then advances it.
pub struct Sim<M: FlightModel = Reference> {
    pub w: World<M>,
    pub tick: u64,
}
impl<M: FlightModel> Sim<M> {
    pub fn on(c: Arc<Content>) -> Self {
        Sim { w: World::new(c, UniverseSeed([5; 32])).unwrap(), tick: 0 }
    }
    pub fn step(&mut self, ops: &[Op]) -> Vec<Code> {
        self.tick += 1;
        let out = ops.iter().map(|op| self.w.apply(op, Tick(self.tick)).code).collect();
        self.w.advance(Tick(self.tick));
        out
    }
    pub fn run(&mut self, n: u64) {
        for _ in 0..n {
            self.step(&[]);
        }
    }
    pub fn e(&self, id: u64) -> &uc_rules::Entity {
        &self.w.entities()[&PersistId(id)]
    }
    pub fn fence(&self, id: u64) -> Fence {
        let e = self.e(id);
        Fence { entity: PersistId(id), generation: u64::from(e.generation), frame: e.frame, membership: e.membership }
    }
    /// Apply a command in the next tick's stage 1 without advancing.
    pub fn now(&mut self, op: Op) -> Code {
        self.w.apply(&op, Tick(self.tick + 1)).code
    }
    /// Re-install the world through its encoding after an edit (states the commands cannot reach directly).
    pub fn edit(&mut self, f: impl FnOnce(&mut encoding::Decoded)) {
        let mut d = encoding::decode(&self.w.encode()).unwrap();
        f(&mut d);
        let bytes = encoding::encode(&d.registry, d.entities.iter());
        self.w = World::restore(self.w.content().clone(), self.w.seed(), &bytes, self.tick).unwrap();
    }
    /// Put an entity at an exact position and velocity.
    pub fn place(&mut self, id: u64, pos: Exact, vel: [i64; 3]) {
        self.edit(|d| {
            let e = d.entities.get_mut(&PersistId(id)).unwrap();
            e.pos = pos;
            e.vel = vel;
        });
    }
    pub fn env(&self, id: u64) -> Environment {
        self.w.environment(PersistId(id), self.tick).unwrap()
    }
}
pub fn create(id: u64, kind: Kind, frame: u32, pos_mm: [i64; 3], vel_mm_s: [i64; 3], orientation: [i32; 4]) -> Op {
    Op::Create(Create { id: Some(PersistId(id)), kind, frame, content: 0, pos_mm, vel_mm_s, orientation })
}
pub fn body(id: u64, frame: u32, pos_mm: [i64; 3]) -> Op {
    create(id, Kind::Body, frame, pos_mm, [0; 3], [0; 4])
}
pub fn ship(id: u64, frame: u32, pos_mm: [i64; 3], q: [i32; 4]) -> Op {
    create(id, Kind::Ship, frame, pos_mm, [0; 3], q)
}
/// An orientation from an axis and an angle, as `UC_CREATE` carries it.
pub fn raw(axis: [f64; 3], deg: f64) -> [i32; 4] {
    let n = (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]).sqrt();
    let h = deg.to_radians() / 2.0;
    let s = (1u64 << 30) as f64;
    [axis[0] / n * h.sin() * s, axis[1] / n * h.sin() * s, axis[2] / n * h.sin() * s, h.cos() * s].map(|v| v.round() as i32)
}
/// `Rᵀ v` with the quantised matrix re-derived from the quaternion's words (an oracle independent of `Mat`).
pub fn oracle_rotate_t(q: Quat, v: [i64; 3]) -> [i64; 3] {
    let [x, y, z, w] = q.0.map(i128::from);
    let n = x * x + y * y + z * z + w * w;
    let num = [
        [w * w + x * x - y * y - z * z, 2 * (x * y - w * z), 2 * (x * z + w * y)],
        [2 * (x * y + w * z), w * w - x * x + y * y - z * z, 2 * (y * z - w * x)],
        [2 * (x * z - w * y), 2 * (y * z + w * x), w * w - x * x - y * y + z * z],
    ];
    let half = |a: i128, d: i128| {
        let q = a.unsigned_abs() / d as u128;
        let r = a.unsigned_abs() % d as u128;
        let m = (q + u128::from(2 * r >= d as u128)) as i128;
        if a < 0 { -m } else { m }
    };
    let m = num.map(|row| row.map(|v| half(v * (1 << 30), n)));
    std::array::from_fn(|j| half((0..3).map(|i| m[i][j] * i128::from(v[i])).sum(), 1 << 30) as i64)
}
