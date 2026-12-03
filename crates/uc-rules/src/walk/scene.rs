//! A walker's contact set for one tick (WP-F8 §4.4): its members, each a contact section seen through the links between
//! the walker's frame and the member's, with that section's aperture collisions and carriage offsets.
//!
//! - **Carries** (F8-7): a point crosses each link by F4's integer carry (row 9: `t + R p` up, `Rᵀ(p − t)` down, the
//!   quantised matrix, half away), a vector by the rotation alone. Every query is carried into the member's frame and
//!   its hit normals rotated back; a carry the links refuse refuses the walker's move for the tick (§4.4).
//! - **The full-precision up direction** `ẑ_m` (finding r33-2): the links' canonical quaternions each normalised by the
//!   `libm` root of their sum of squares, each link's matrix by the standard formula, applied in turn (inverse links by
//!   the transpose) with no rounding in between, then divided by its own length.
use crate::broad::{Forest, Key};
use crate::flight::{Mat, Quat};
use crate::position::{self, Exact};

/// One link: `p_parent = t + R p_child`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Lk {
    pub t: Exact,
    pub q: Quat,
    pub m: Mat,
}
impl Lk {
    pub fn new(t: Exact, q: Quat) -> Lk {
        Lk { t, q, m: q.matrix() }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Step {
    /// Child to parent.
    Up(Lk),
    /// Parent to child.
    Down(Lk),
}

/// A sequence of links from one frame to another (at most two for a walker's members).
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Carrier {
    pub steps: Vec<Step>,
}

/// The full-precision rotation of a canonical quaternion.
fn matrix_f64(q: Quat) -> [[f64; 3]; 3] {
    let c = q.0.map(f64::from);
    let n = libm::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
    let [x, y, z, w] = c.map(|v| v / n);
    [
        [1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y - w * z), 2.0 * (x * z + w * y)],
        [2.0 * (x * y + w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z - w * x)],
        [2.0 * (x * z - w * y), 2.0 * (y * z + w * x), 1.0 - 2.0 * (x * x + y * y)],
    ]
}
fn apply(m: &[[f64; 3]; 3], v: [f64; 3], transpose: bool) -> [f64; 3] {
    std::array::from_fn(|i| {
        let row = |j: usize| if transpose { m[j][i] } else { m[i][j] };
        row(0) * v[0] + row(1) * v[1] + row(2) * v[2]
    })
}

impl Carrier {
    pub fn identity() -> Carrier {
        Carrier::default()
    }
    pub fn is_identity(&self) -> bool {
        self.steps.is_empty()
    }
    /// A point carried (F8-7); `None` outside the admitted range.
    pub fn point(&self, p: Exact) -> Option<Exact> {
        let mut p = p;
        for s in &self.steps {
            p = match s {
                Step::Up(l) => position::add(l.t, l.m.rotate(p))?,
                Step::Down(l) => l.m.rotate_t(position::sub(p, l.t)?),
            };
            if !position::in_range(p) {
                return None;
            }
        }
        Some(p)
    }
    /// A displacement or direction carried: the rotations alone.
    pub fn vector(&self, v: [i128; 3]) -> [i128; 3] {
        let mut v = v;
        for s in &self.steps {
            v = match s {
                Step::Up(l) => l.m.rotate(v),
                Step::Down(l) => l.m.rotate_t(v),
            };
        }
        v
    }
    /// The inverse sequence.
    pub fn inverse(&self) -> Carrier {
        Carrier {
            steps: self
                .steps
                .iter()
                .rev()
                .map(|s| match *s {
                    Step::Up(l) => Step::Down(l),
                    Step::Down(l) => Step::Up(l),
                })
                .collect(),
        }
    }
    /// A direction carried at full binary64 precision (finding r33-2).
    pub fn direction_f64(&self, v: [f64; 3]) -> [f64; 3] {
        let mut v = v;
        for s in &self.steps {
            v = match s {
                Step::Up(l) => apply(&matrix_f64(l.q), v, false),
                Step::Down(l) => apply(&matrix_f64(l.q), v, true),
            };
        }
        v
    }
    /// A member-frame direction rotated back into the walker's frame at full precision.
    pub fn back_f64(&self, v: [f64; 3]) -> [f64; 3] {
        self.inverse().direction_f64(v)
    }
    /// `ẑ_m`: the walker frame's +Z carried into the member, normalised.
    pub fn up(&self) -> [f64; 3] {
        let z = self.direction_f64([0.0, 0.0, 1.0]);
        let n = libm::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
        z.map(|c| c / n)
    }
    /// The capsule axis in the member (§4.5): the walker frame's +Z carried as a ppm vector (F8-7), normalised in
    /// binary64.
    pub fn axis(&self) -> [f64; 3] {
        let a = self.vector([0, 0, 1_000_000]).map(|c| c as f64);
        let n = libm::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        a.map(|c| c / n)
    }
}

/// What a member is (§4.4): 1 the walker frame's own geometry, 2 its parent's, 3 a ship beside it.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Role {
    Own,
    Parent,
    Ship,
}

/// One member of a walker's contact set for the tick.
#[derive(Clone, Debug)]
pub struct Member<'a> {
    /// The member's place in the canonical order (members 1, 2, then ships by persistent id).
    pub index: u32,
    pub role: Role,
    /// 1 vehicle, 2 environment (the support encoding's `section_kind`).
    pub section_kind: u32,
    /// The ship's persistent id, or the content frame's id.
    pub owner: u64,
    pub generation: u32,
    /// The member's frame.
    pub frame: u32,
    pub pack: &'a uc_pack::Pack,
    pub forest: &'a Forest,
    pub interior: Option<&'a crate::aboard::ShipInterior>,
    /// Walker frame → member frame at the tick's end and at its start.
    pub end: Carrier,
    pub start: Carrier,
    /// Each aperture's collision for this tick (true open).
    pub open: Vec<bool>,
    /// Each lift's carriage offset at the tick's end and before stage 4's settling, s-units along its axis.
    pub carriage_end: Vec<i64>,
    pub carriage_start: Vec<i64>,
}

impl Member<'_> {
    /// Whether a triangle key is eligible at the tick's collisions: an aperture-bound object with open triangles uses its
    /// open triangles when open and its rest triangles when closed; any other object its rest triangles.
    pub fn eligible(&self, k: Key) -> bool {
        let o = &self.pack.objects[k.object as usize];
        match (o.aperture, &o.open_triangles) {
            (Some(a), Some(_)) => (k.endpoint == 1) == self.open[a as usize],
            _ => k.endpoint == 0,
        }
    }
    /// The lift whose carriage an object belongs to.
    pub fn carriage(&self, object: u32) -> Option<u32> {
        self.interior.and_then(|i| i.carriage_of[object as usize])
    }
    /// A carriage's axis.
    pub fn carriage_axis(&self, lift: u32) -> usize {
        self.interior.expect("a ship").lifts[lift as usize].axis
    }
}
