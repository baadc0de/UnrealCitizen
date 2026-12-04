//! Contact gate (WP-N6b): a deterministic query script over one vehicle pack and one environment pack, the rules'
//! outcomes for it, and the comparison with Unreal's outcomes for the same script.
//!
//! Queries are chosen from pack data alone (hull box, apertures with endpoints, pads, gear points, a seeded
//! generator); probe sizes are comparison inputs in millimetres, not game values. The tolerances below were registered
//! in `viewer/verification/WP-N6.md` before the first Unreal run and are not tuned to its results.
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};
use uc_pack::{Digest, Layer, Pack, Point, PoseKind, Triangle};
use uc_rules::contact::{Hit, Shape, aperture_open, hull_box, in_grid, sweep, walk};

/// Geometric tolerance (mm): twice the worst-case surface offset of the pack's 1 mm vertex lattice (0.87 mm), rounded
/// up to whole millimetres. It bounds the contact separation difference, the hit-object radius and the τ band of the
/// boundary rule.
pub const TOLERANCE_MM: i64 = 2;
/// Normal tolerance floor (degrees): twice the tilt a 0.87 mm offset gives over the 20 mm probe radius (2.5°). A hit
/// face whose smallest altitude h is shorter widens it to its own quantization bound, atan(2 × 0.87 mm / h)
/// (`normal_limit`).
pub const NORMAL_DEG: f64 = 5.0;
/// Worst-case displacement of a vertex on the 1 mm lattice: half a millimetre on each axis.
const LATTICE_OFFSET_MM: f64 = 0.866;
pub const VERSION: &str = "contact-gate-v1";

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Frame {
    Vehicle,
    Environment,
}
/// Which collision objects a query sees. `Walk` is the pawn rule: the deck, plus the vehicle's own hull while the
/// probe's feet-to-head axis is outside the physics grid.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Set {
    Hull,
    Deck,
    Walk,
}
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case")]
pub enum ShapeSpec {
    Ray,
    Box {
        half: [u32; 3],
    },
    OrientedBox {
        half: [u32; 3],
        axes_ppm: [Point; 3],
    },
    Capsule {
        radius: u32,
        half_segment: u32,
    },
}
impl ShapeSpec {
    pub fn shape(self) -> Shape {
        match self {
            Self::Ray => Shape::Ray,
            Self::Box { half } => Shape::Box { half },
            Self::OrientedBox { half, axes_ppm } => Shape::OrientedBox { half, axes_ppm },
            Self::Capsule {
                radius,
                half_segment,
            } => Shape::Capsule {
                radius,
                half_segment,
            },
        }
    }
    /// The shape grown (positive) or shrunk (negative) by `d` mm on every side; a ray grows into a sphere and cannot
    /// shrink.
    fn offset(self, d: i64) -> Self {
        let add = |v: u32| (i64::from(v) + d).max(1) as u32;
        match self {
            Self::Ray if d > 0 => Self::Capsule {
                radius: d as u32,
                half_segment: 0,
            },
            Self::Ray => Self::Ray,
            Self::Box { half } => Self::Box {
                half: half.map(add),
            },
            Self::OrientedBox { half, axes_ppm } => Self::OrientedBox {
                half: half.map(add),
                axes_ppm,
            },
            Self::Capsule {
                radius,
                half_segment,
            } => Self::Capsule {
                radius: add(radius),
                half_segment,
            },
        }
    }
    fn extent(self) -> [i64; 3] {
        match self {
            Self::Ray => [0; 3],
            Self::Box { half } => half.map(i64::from),
            Self::OrientedBox { half, .. } => [i64::from(*half.iter().max().unwrap()) * 2; 3],
            Self::Capsule {
                radius,
                half_segment,
            } => [
                i64::from(radius),
                i64::from(radius),
                i64::from(radius + half_segment),
            ],
        }
    }
}
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Query {
    pub id: String,
    pub frame: Frame,
    pub set: Set,
    pub shape: ShapeSpec,
    pub start: Point,
    pub end: Point,
    /// Apertures of the frame's pack that are open; every other aperture is closed.
    pub open: Vec<String>,
}
/// Every listed query hit, each with a normal facing `up_ppm` (a gear support decision).
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Decision {
    pub id: String,
    pub queries: Vec<String>,
    pub up_ppm: Point,
}
/// An aperture as Unreal finds it: its placement's entity name and the centre of its closed collision (frame mm).
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct ApertureRef {
    pub id: String,
    pub name: String,
    pub center_mm: Option<Point>,
    /// The centre of its collision at the open endpoint (the closed collision where an object has no open endpoint).
    pub open_center_mm: Option<Point>,
    pub initial_open: Option<bool>,
    pub resolved: bool,
    /// The tag that opens it (a clip-driven aperture without a door, such as the landing gear, is posed by it).
    pub open_tag: Option<String>,
}
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct Source {
    pub frame: String,
    pub digest: String,
}
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Script {
    pub version: String,
    pub tolerance_mm: i64,
    pub normal_deg: f64,
    pub vehicle: Source,
    pub environment: Source,
    pub apertures: BTreeMap<Frame, Vec<ApertureRef>>,
    pub queries: Vec<Query>,
    pub decisions: Vec<Decision>,
}
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct RulesHit {
    pub object: usize,
    pub object_id: String,
    pub triangle: usize,
    pub distance_mm: i64,
    pub normal_ppm: Point,
}
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub struct RulesOutcome {
    pub id: String,
    pub hit: Option<RulesHit>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub in_grid: Option<bool>,
}
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Rules {
    pub script: Script,
    pub outcomes: Vec<RulesOutcome>,
    pub decisions: BTreeMap<String, bool>,
}

struct Rng(u64);
impl Rng {
    /// SplitMix64: portable, integer-only.
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    }
    fn range(&mut self, lo: i64, hi: i64) -> i64 {
        lo + (self.next() % (hi - lo + 1) as u64) as i64
    }
}
fn lattice(lo: i64, hi: i64, i: usize, n: usize) -> i64 {
    if n < 2 {
        return (lo + hi) / 2;
    }
    lo + (hi - lo) * i as i64 / (n as i64 - 1)
}
fn clamp(v: i64) -> i32 {
    v.clamp(i64::from(i32::MIN), i64::from(i32::MAX)) as i32
}
fn p(v: [i64; 3]) -> Point {
    v.map(clamp)
}
fn area(t: &Triangle) -> i128 {
    let e =
        |k: usize| std::array::from_fn::<i128, 3, _>(|i| i128::from(t[k][i]) - i128::from(t[0][i]));
    let (a, b) = (e(1), e(2));
    let c = [
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    ];
    c.iter().map(|v| v * v).sum::<i128>()
}
fn centroid(t: &Triangle) -> [i64; 3] {
    std::array::from_fn(|i| (i64::from(t[0][i]) + i64::from(t[1][i]) + i64::from(t[2][i])) / 3)
}
fn cross(t: &Triangle) -> [i128; 3] {
    let e =
        |k: usize| std::array::from_fn::<i128, 3, _>(|i| i128::from(t[k][i]) - i128::from(t[0][i]));
    let (a, b) = (e(1), e(2));
    [
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    ]
}
/// Apertures whose objects carry an authored open endpoint, in pack order.
fn resolved(pack: &Pack) -> Vec<usize> {
    (0..pack.apertures.len())
        .filter(|&i| {
            pack.objects
                .iter()
                .any(|o| o.aperture == Some(i as u32) && o.open_triangles.is_some())
        })
        .collect()
}
fn initially_open(pack: &Pack) -> Vec<String> {
    pack.apertures
        .iter()
        .filter(|a| a.initial_open == Some(true))
        .map(|a| a.id.clone())
        .collect()
}
fn bounds(tris: impl Iterator<Item = Triangle>) -> Option<([i64; 3], [i64; 3])> {
    let mut lo = [i64::MAX; 3];
    let mut hi = [i64::MIN; 3];
    let mut any = false;
    for t in tris {
        for v in t {
            for i in 0..3 {
                lo[i] = lo[i].min(i64::from(v[i]));
                hi[i] = hi[i].max(i64::from(v[i]));
            }
        }
        any = true;
    }
    any.then_some((lo, hi))
}
/// An aperture's moving objects: those whose open geometry differs from their closed geometry. Static parts carry the
/// aperture's index only by riding its frame (the landing gear's root keys reach most of a ship); an aperture with no
/// moving object (no open endpoint) keeps all its objects.
fn moving(pack: &Pack, index: usize) -> impl Iterator<Item = &uc_pack::Object> + '_ {
    let own = move |o: &&uc_pack::Object| o.aperture == Some(index as u32);
    let moves = |o: &&uc_pack::Object| o.open_triangles.as_ref().is_some_and(|t| *t != o.triangles);
    let any = pack.objects.iter().filter(own).any(|o| moves(&o));
    pack.objects
        .iter()
        .filter(own)
        .filter(move |o| !any || moves(o))
}
/// The closed and open triangles of an aperture's moving objects (`moving`).
fn aperture_triangles(pack: &Pack, index: usize) -> impl Iterator<Item = Triangle> + '_ {
    moving(pack, index).flat_map(|o| {
        o.triangles
            .iter()
            .chain(o.open_triangles.iter().flatten())
            .copied()
    })
}

struct Builder {
    queries: Vec<Query>,
    decisions: Vec<Decision>,
}
impl Builder {
    #[allow(clippy::too_many_arguments)] // one argument per query field
    fn add(
        &mut self,
        id: String,
        frame: Frame,
        set: Set,
        shape: ShapeSpec,
        start: Point,
        end: Point,
        open: &[String],
    ) {
        self.queries.push(Query {
            id,
            frame,
            set,
            shape,
            start,
            end,
            open: open.to_vec(),
        });
    }
}
const RAY: ShapeSpec = ShapeSpec::Ray;
const PAWN: ShapeSpec = ShapeSpec::Capsule {
    radius: 300,
    half_segment: 600,
};
const PAWN_BOX: ShapeSpec = ShapeSpec::Box {
    half: [300, 300, 900],
};
const PROBE: ShapeSpec = ShapeSpec::Capsule {
    radius: 20,
    half_segment: 40,
};
const PROBE_BOX: ShapeSpec = ShapeSpec::Box { half: [20, 20, 40] };
const HULL_CAPSULE: ShapeSpec = ShapeSpec::Capsule {
    radius: 500,
    half_segment: 500,
};
const HULL_BOX: ShapeSpec = ShapeSpec::Box { half: [500; 3] };

fn vehicle(b: &mut Builder, ship: &Pack) -> Result<(), String> {
    let (c, h) = hull_box(ship).ok_or("vehicle has no hull collision")?;
    let c = c.map(i64::from);
    let h = h.map(i64::from);
    let lo = |a: usize, f: i64| c[a] - h[a] * f / 100;
    let hi = |a: usize, f: i64| c[a] + h[a] * f / 100;
    let all = resolved(ship);
    let rest = initially_open(ship);
    let mut open_all: Vec<String> = all.iter().map(|&i| ship.apertures[i].id.clone()).collect();
    open_all.extend(rest.iter().cloned());
    open_all.sort();
    open_all.dedup();
    let states: [(&str, &[String]); 2] = [("initial", &rest), ("open", &open_all)];
    let shapes = [("ray", RAY), ("capsule", PAWN), ("box", PAWN_BOX)];
    // Vertical drops over the whole deck.
    for (state, open) in states {
        for i in 0..16 {
            for j in 0..8 {
                let x = lattice(lo(0, 90), hi(0, 90), i, 16);
                let y = lattice(lo(1, 90), hi(1, 90), j, 8);
                for (name, shape) in shapes {
                    b.add(
                        format!("v/drop/{state}/{i}-{j}/{name}"),
                        Frame::Vehicle,
                        Set::Deck,
                        shape,
                        p([x, y, hi(2, 100)]),
                        p([x, y, lo(2, 100)]),
                        open,
                    );
                }
            }
        }
        // Horizontal sweeps along the ship, both directions.
        for j in 0..6 {
            for k in 0..5 {
                let y = lattice(lo(1, 80), hi(1, 80), j, 6);
                let z = lattice(lo(2, 80), hi(2, 80), k, 5);
                for (dir, from, to) in [
                    ("aft", hi(0, 100), lo(0, 100)),
                    ("fore", lo(0, 100), hi(0, 100)),
                ] {
                    for (name, shape) in shapes {
                        b.add(
                            format!("v/along/{state}/{j}-{k}/{dir}/{name}"),
                            Frame::Vehicle,
                            Set::Deck,
                            shape,
                            p([from, y, z]),
                            p([to, y, z]),
                            open,
                        );
                    }
                }
            }
        }
        // The hull from outside, along each axis.
        for axis in 0..3 {
            let (u, v) = ((axis + 1) % 3, (axis + 2) % 3);
            for sign in [-1, 1] {
                for i in 0..3 {
                    for j in 0..3 {
                        let mut s = [0; 3];
                        s[u] = lattice(lo(u, 60), hi(u, 60), i, 3);
                        s[v] = lattice(lo(v, 60), hi(v, 60), j, 3);
                        let mut e = s;
                        s[axis] = c[axis] + sign * (h[axis] + 2000);
                        e[axis] = c[axis];
                        for (name, shape) in
                            [("ray", RAY), ("capsule", HULL_CAPSULE), ("box", HULL_BOX)]
                        {
                            b.add(
                                format!("v/hull/{state}/{axis}{sign:+}/{i}-{j}/{name}"),
                                Frame::Vehicle,
                                Set::Hull,
                                shape,
                                p(s),
                                p(e),
                                open,
                            );
                        }
                    }
                }
            }
        }
        // The pawn rule along and across the ship.
        for k in 0..5 {
            let z = lattice(lo(2, 70), hi(2, 70), k, 5);
            b.add(
                format!("v/walk/{state}/x/{k}"),
                Frame::Vehicle,
                Set::Walk,
                PAWN,
                p([hi(0, 95), c[1], z]),
                p([lo(0, 95), c[1], z]),
                open,
            );
            let x = lattice(lo(0, 70), hi(0, 70), k, 5);
            b.add(
                format!("v/walk/{state}/y/{k}"),
                Frame::Vehicle,
                Set::Walk,
                PAWN,
                p([x, hi(1, 95), c[2]]),
                p([x, lo(1, 95), c[2]]),
                open,
            );
        }
    }
    // Each aperture with endpoints: probes through its largest closed and open faces, closed and open.
    for &i in &all {
        let id = &ship.apertures[i].id;
        let opened: Vec<String> = {
            let mut v = rest.clone();
            v.push(id.clone());
            v.sort();
            v.dedup();
            v
        };
        let closed: Vec<String> = rest.iter().filter(|r| *r != id).cloned().collect();
        let objects = || ship.objects.iter().filter(|o| o.aperture == Some(i as u32));
        let faces = [
            (
                "closed-face",
                objects()
                    .flat_map(|o| o.triangles.iter())
                    .max_by_key(|t| area(t))
                    .copied(),
            ),
            (
                "open-face",
                objects()
                    .flat_map(|o| o.open_triangles.iter().flatten())
                    .max_by_key(|t| area(t))
                    .copied(),
            ),
        ];
        for (face, t) in faces {
            let Some(t) = t else { continue };
            let n = cross(&t);
            let axis = (0..3).max_by_key(|&k| n[k].abs()).unwrap();
            let m = centroid(&t);
            let (mut s, mut e) = (m, m);
            s[axis] += 500;
            e[axis] -= 500;
            for (state, open) in [("closed", &closed), ("open", &opened)] {
                for (name, shape) in [("ray", RAY), ("capsule", PROBE), ("box", PROBE_BOX)] {
                    b.add(
                        format!("v/aperture/{i}/{face}/{state}/{name}"),
                        Frame::Vehicle,
                        Set::Deck,
                        shape,
                        p(s),
                        p(e),
                        open,
                    );
                }
            }
        }
    }
    // The aperture with the largest walkable open surface (a ramp): its deck at both endpoints, and a walk across it.
    let walkable = |i: usize| -> i128 {
        moving(ship, i)
            .flat_map(|o| o.open_triangles.iter().flatten())
            .map(|t| {
                let n = cross(t);
                let len2: i128 = n.iter().map(|v| v * v).sum();
                // Upward within 45°: n_z^2 >= len^2 / 2.
                if n[2] * n[2] * 2 >= len2 { len2 } else { 0 }
            })
            .sum()
    };
    if let Some(&ramp) = all
        .iter()
        .max_by_key(|&&i| (walkable(i), std::cmp::Reverse(i)))
        && walkable(ramp) > 0
    {
        let id = &ship.apertures[ramp].id;
        let (lo3, hi3) = bounds(aperture_triangles(ship, ramp)).unwrap();
        let mut opened = rest.clone();
        opened.push(id.clone());
        opened.sort();
        opened.dedup();
        let closed: Vec<String> = rest.iter().filter(|r| *r != id).cloned().collect();
        for (state, open) in [("closed", &closed), ("open", &opened)] {
            for i in 0..8 {
                for j in 0..8 {
                    let x = lattice(lo3[0], hi3[0], i, 8);
                    let y = lattice(lo3[1], hi3[1], j, 8);
                    for (name, shape) in [("ray", RAY), ("capsule", PAWN)] {
                        b.add(
                            format!("v/ramp/{state}/drop/{i}-{j}/{name}"),
                            Frame::Vehicle,
                            Set::Deck,
                            shape,
                            p([x, y, hi3[2] + 2000]),
                            p([x, y, lo3[2] - 2000]),
                            open,
                        );
                    }
                }
            }
            // Scripted motion: a pawn walking the ramp's length in 500 mm steps at three heights, each step one sweep.
            let long = if hi3[0] - lo3[0] >= hi3[1] - lo3[1] {
                0
            } else {
                1
            };
            let side = 1 - long;
            let mid = (lo3[side] + hi3[side]) / 2;
            for (k, z) in [lo3[2] + 900, (lo3[2] + hi3[2]) / 2 + 900, hi3[2] + 900]
                .into_iter()
                .enumerate()
            {
                let steps = ((hi3[long] - lo3[long] + 2000) / 500).clamp(1, 64);
                for s in 0..steps {
                    let mut a = [0; 3];
                    a[long] = lo3[long] - 1000 + s * 500;
                    a[side] = mid;
                    a[2] = z;
                    let mut e = a;
                    e[long] += 500;
                    b.add(
                        format!("v/ramp/{state}/walk/{k}/{s}"),
                        Frame::Vehicle,
                        Set::Walk,
                        PAWN,
                        p(a),
                        p(e),
                        open,
                    );
                }
            }
        }
    }
    // Seeded random sweeps inside the hull box.
    let mut rng = Rng(0x1044);
    for n in 0..400 {
        let s: [i64; 3] = std::array::from_fn(|a| rng.range(lo(a, 110), hi(a, 110)));
        let e: [i64; 3] = std::array::from_fn(|a| s[a] + rng.range(-4000, 4000));
        let shape = match rng.range(0, 2) {
            0 => RAY,
            1 => ShapeSpec::Capsule {
                radius: rng.range(50, 500) as u32,
                half_segment: rng.range(0, 900) as u32,
            },
            _ => ShapeSpec::Box {
                half: std::array::from_fn(|_| rng.range(50, 600) as u32),
            },
        };
        let mut set = [Set::Deck, Set::Hull, Set::Walk][rng.range(0, 2) as usize];
        if set == Set::Walk && !matches!(shape, ShapeSpec::Capsule { .. }) {
            set = Set::Deck;
        }
        let open = if rng.range(0, 1) == 0 {
            &rest
        } else {
            &open_all
        };
        b.add(
            format!("v/random/{n}"),
            Frame::Vehicle,
            set,
            shape,
            p(s),
            p(e),
            open,
        );
    }
    Ok(())
}

fn environment(b: &mut Builder, ship: &Pack, station: &Pack) -> Result<(), String> {
    let rest = initially_open(station);
    let lowest = ship
        .supports
        .iter()
        .map(|s| i64::from(s.point[2]))
        .min()
        .ok_or("vehicle has no gear points")?;
    let (center, half) = hull_box(ship).ok_or("vehicle has no hull collision")?;
    let pads: Vec<_> = station
        .poses
        .iter()
        .filter(|p| p.kind == PoseKind::Pad)
        .collect();
    if pads.is_empty() {
        return Err("environment has no pads".into());
    }
    let mut rng = Rng(0x2044);
    for (n, pad) in pads.iter().enumerate() {
        let at = |v: [i64; 3]| {
            pad.initial
                .point(v)
                .ok_or_else(|| "probe outside frame".to_string())
        };
        // Scripted descents: the ship aligned to the pad, offset and dropped two metres from two heights.
        for (dx, dy) in [(0, 0), (1000, 0), (-1000, 0), (0, 1000), (0, -1000)] {
            for lift in [1000, 3000] {
                let tag = format!("e/landing/{n}/{dx:+}{dy:+}/{lift}");
                let offset = [dx, dy, lift - lowest];
                let hull = std::array::from_fn(|i| i64::from(center[i]) + offset[i]);
                let mut drop = hull;
                drop[2] -= 2000;
                b.add(
                    format!("{tag}/hull"),
                    Frame::Environment,
                    Set::Deck,
                    ShapeSpec::OrientedBox {
                        half,
                        axes_ppm: pad.initial.axes,
                    },
                    at(hull)?,
                    at(drop)?,
                    &rest,
                );
                let mut gears = Vec::new();
                for g in &ship.supports {
                    let s = std::array::from_fn(|i| i64::from(g.point[i]) + offset[i]);
                    let mut e = s;
                    e[2] -= 2000;
                    let id = format!("{tag}/gear/{}", g.id);
                    b.add(
                        id.clone(),
                        Frame::Environment,
                        Set::Deck,
                        RAY,
                        at(s)?,
                        at(e)?,
                        &rest,
                    );
                    gears.push(id);
                }
                b.decisions.push(Decision {
                    id: format!("{tag}/all_gear_supported"),
                    queries: gears,
                    up_ppm: pad.initial.axes[2],
                });
            }
        }
        // Drops over the pad area.
        let dims = pad
            .dimensions_mm
            .map(|d| d.map(i64::from))
            .unwrap_or([20_000, 20_000, 0]);
        for i in 0..10 {
            for j in 0..10 {
                let x = lattice(-dims[0] * 45 / 100, dims[0] * 45 / 100, i, 10);
                let y = lattice(-dims[1] * 45 / 100, dims[1] * 45 / 100, j, 10);
                for (name, shape) in [("ray", RAY), ("capsule", PAWN)] {
                    b.add(
                        format!("e/pad/{n}/{i}-{j}/{name}"),
                        Frame::Environment,
                        Set::Deck,
                        shape,
                        at([x, y, 5000])?,
                        at([x, y, -5000])?,
                        &rest,
                    );
                }
            }
        }
        // Seeded random sweeps around the pad.
        for k in 0..300 {
            let s = [
                rng.range(-20_000, 20_000),
                rng.range(-20_000, 20_000),
                rng.range(-2000, 8000),
            ];
            let e: [i64; 3] = std::array::from_fn(|a| s[a] + rng.range(-6000, 6000));
            let shape = match rng.range(0, 2) {
                0 => RAY,
                1 => ShapeSpec::Capsule {
                    radius: rng.range(50, 500) as u32,
                    half_segment: rng.range(0, 900) as u32,
                },
                _ => ShapeSpec::Box {
                    half: std::array::from_fn(|_| rng.range(50, 600) as u32),
                },
            };
            b.add(
                format!("e/random/{n}/{k}"),
                Frame::Environment,
                Set::Deck,
                shape,
                at(s)?,
                at(e)?,
                &rest,
            );
        }
    }
    Ok(())
}

pub fn script(ship: &Pack, sid: Digest, station: &Pack, eid: Digest) -> Result<Script, String> {
    let mut b = Builder {
        queries: vec![],
        decisions: vec![],
    };
    vehicle(&mut b, ship)?;
    environment(&mut b, ship, station)?;
    let ids: BTreeSet<_> = b.queries.iter().map(|q| &q.id).collect();
    if ids.len() != b.queries.len() {
        return Err("duplicate query id".into());
    }
    let names = |pack: &Pack| {
        (0..pack.apertures.len())
            .map(|i| {
                let id = pack.apertures[i].id.clone();
                let closed = bounds(
                    pack.objects
                        .iter()
                        .filter(|o| o.aperture == Some(i as u32))
                        .flat_map(|o| o.triangles.iter().copied()),
                );
                ApertureRef {
                    name: id.rsplit(':').next().unwrap_or_default().to_owned(),
                    center_mm: closed
                        .map(|(lo, hi)| p(std::array::from_fn(|k| (lo[k] + hi[k]) / 2))),
                    open_center_mm: bounds(
                        pack.objects
                            .iter()
                            .filter(|o| o.aperture == Some(i as u32))
                            .flat_map(|o| {
                                o.open_triangles
                                    .as_ref()
                                    .unwrap_or(&o.triangles)
                                    .iter()
                                    .copied()
                            }),
                    )
                    .map(|(lo, hi)| p(std::array::from_fn(|k| (lo[k] + hi[k]) / 2))),
                    initial_open: pack.apertures[i].initial_open,
                    open_tag: pack.apertures[i].open_tag.clone(),
                    resolved: pack
                        .objects
                        .iter()
                        .any(|o| o.aperture == Some(i as u32) && o.open_triangles.is_some()),
                    id,
                }
            })
            .collect::<Vec<_>>()
    };
    Ok(Script {
        version: VERSION.into(),
        tolerance_mm: TOLERANCE_MM,
        normal_deg: NORMAL_DEG,
        vehicle: Source {
            frame: ship.frame.clone(),
            digest: sid.to_hex().to_string(),
        },
        environment: Source {
            frame: station.frame.clone(),
            digest: eid.to_hex().to_string(),
        },
        apertures: BTreeMap::from([
            (Frame::Vehicle, names(ship)),
            (Frame::Environment, names(station)),
        ]),
        queries: b.queries,
        decisions: b.decisions,
    })
}

fn states(pack: &Pack, open: &[String]) -> Vec<bool> {
    pack.apertures
        .iter()
        .map(|a| open.contains(&a.id))
        .collect()
}
fn included(set: Set, inside: bool, layer: Layer) -> bool {
    match set {
        Set::Hull => layer == Layer::Hull,
        Set::Deck => layer == Layer::Deck,
        Set::Walk => layer == Layer::Deck || (!inside && layer == Layer::Hull),
    }
}
fn walk_inside(pack: &Pack, q: &Query) -> bool {
    match q.shape {
        ShapeSpec::Capsule { half_segment, .. } => in_grid(pack, q.start, half_segment),
        _ => in_grid(pack, q.start, 0),
    }
}
/// The rules' first contact for a query (ties keep the first package object and triangle). The pawn rule takes an
/// upright capsule.
fn first(pack: &Pack, q: &Query, shape: ShapeSpec, start: Point, end: Point) -> Option<Hit> {
    let st = states(pack, &q.open);
    match (q.set, shape) {
        (Set::Hull, _) => sweep(pack, Layer::Hull, shape.shape(), start, end, &st),
        (
            Set::Walk,
            ShapeSpec::Capsule {
                radius,
                half_segment,
            },
        ) => walk(pack, start, end, radius, half_segment, &st),
        _ => sweep(pack, Layer::Deck, shape.shape(), start, end, &st),
    }
}
fn pack_of<'a>(frame: Frame, ship: &'a Pack, station: &'a Pack) -> &'a Pack {
    match frame {
        Frame::Vehicle => ship,
        Frame::Environment => station,
    }
}
fn supported(hit: Option<(Point, bool)>, up: Point) -> bool {
    hit.is_some_and(|(n, _)| {
        n.iter()
            .zip(up)
            .map(|(&a, b)| i128::from(a) * i128::from(b))
            .sum::<i128>()
            > 0
    })
}

pub fn evaluate(ship: &Pack, station: &Pack, script: Script) -> Rules {
    let outcomes: Vec<RulesOutcome> = script
        .queries
        .iter()
        .map(|q| {
            let pack = pack_of(q.frame, ship, station);
            let hit = first(pack, q, q.shape, q.start, q.end).map(|h| RulesHit {
                object: h.object,
                object_id: pack.objects[h.object].id.clone(),
                triangle: h.triangle,
                distance_mm: h.distance_mm,
                normal_ppm: h.normal_ppm,
            });
            RulesOutcome {
                id: q.id.clone(),
                hit,
                in_grid: (q.set == Set::Walk).then(|| walk_inside(pack, q)),
            }
        })
        .collect();
    let by_id: BTreeMap<&str, &RulesOutcome> =
        outcomes.iter().map(|o| (o.id.as_str(), o)).collect();
    let decisions = script
        .decisions
        .iter()
        .map(|d| {
            let value = d.queries.iter().all(|id| {
                supported(
                    by_id[id.as_str()]
                        .hit
                        .as_ref()
                        .map(|h| (h.normal_ppm, true)),
                    d.up_ppm,
                )
            });
            (d.id.clone(), value)
        })
        .collect();
    Rules {
        script,
        outcomes,
        decisions,
    }
}

// ---- Comparison with Unreal ----

#[derive(Clone, Debug, Deserialize)]
pub struct UnrealHit {
    pub distance_mm: f64,
    /// Unit normal in the frame's axes, facing against the travel.
    pub normal: [f64; 3],
    /// Contact point in frame millimetres.
    pub impact_mm: [f64; 3],
    #[serde(default)]
    pub start_penetrating: bool,
    #[serde(default)]
    pub component: String,
}
#[derive(Clone, Debug, Deserialize)]
pub struct UnrealOutcome {
    pub id: String,
    pub hit: Option<UnrealHit>,
    #[serde(default)]
    pub in_grid: Option<bool>,
    /// Apertures of the frame that Unreal could not pose to this query's state.
    #[serde(default)]
    pub unposed: Vec<String>,
}
/// A door Unreal has with no aperture in the pack: its own collision box (frame mm). Queries meeting it are uncovered.
#[derive(Clone, Debug, Deserialize)]
pub struct Unmatched {
    pub frame: Frame,
    #[serde(default)]
    pub entity: String,
    pub lo_mm: [f64; 3],
    pub hi_mm: [f64; 3],
}
#[derive(Clone, Debug, Deserialize)]
pub struct Unposed {
    pub frame: Frame,
    pub aperture: String,
}
#[derive(Clone, Debug, Deserialize)]
pub struct Unreal {
    pub outcomes: Vec<UnrealOutcome>,
    #[serde(default)]
    pub unposed: Vec<Unposed>,
    #[serde(default)]
    pub unmatched: Vec<Unmatched>,
    /// The run identity: the script's pack digests as Unreal read them, and the run's id.
    #[serde(default)]
    pub vehicle_digest: String,
    #[serde(default)]
    pub environment_digest: String,
    #[serde(default)]
    pub run: String,
}

fn v3(p: Point) -> [f64; 3] {
    p.map(f64::from)
}
fn sub(a: [f64; 3], b: [f64; 3]) -> [f64; 3] {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
fn dot(a: [f64; 3], b: [f64; 3]) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
fn len(a: [f64; 3]) -> f64 {
    dot(a, a).sqrt()
}
fn unit(a: [f64; 3]) -> [f64; 3] {
    let l = len(a);
    if l > 0. { a.map(|v| v / l) } else { a }
}
/// Distance from a point to a triangle (closest point by region, Ericson 5.1.5).
fn point_triangle(p: [f64; 3], t: &Triangle) -> f64 {
    let [a, b, c] = t.map(v3);
    let ab = sub(b, a);
    let ac = sub(c, a);
    let ap = sub(p, a);
    let d1 = dot(ab, ap);
    let d2 = dot(ac, ap);
    if d1 <= 0. && d2 <= 0. {
        return len(ap);
    }
    let bp = sub(p, b);
    let d3 = dot(ab, bp);
    let d4 = dot(ac, bp);
    if d3 >= 0. && d4 <= d3 {
        return len(bp);
    }
    let vc = d1 * d4 - d3 * d2;
    if vc <= 0. && d1 >= 0. && d3 <= 0. {
        let v = d1 / (d1 - d3);
        return len(sub(
            p,
            [a[0] + ab[0] * v, a[1] + ab[1] * v, a[2] + ab[2] * v],
        ));
    }
    let cp = sub(p, c);
    let d5 = dot(ab, cp);
    let d6 = dot(ac, cp);
    if d6 >= 0. && d5 <= d6 {
        return len(cp);
    }
    let vb = d5 * d2 - d1 * d6;
    if vb <= 0. && d2 >= 0. && d6 <= 0. {
        let w = d2 / (d2 - d6);
        return len(sub(
            p,
            [a[0] + ac[0] * w, a[1] + ac[1] * w, a[2] + ac[2] * w],
        ));
    }
    let va = d3 * d6 - d5 * d4;
    if va <= 0. && (d4 - d3) >= 0. && (d5 - d6) >= 0. {
        let w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        let bc = sub(c, b);
        return len(sub(
            p,
            [b[0] + bc[0] * w, b[1] + bc[1] * w, b[2] + bc[2] * w],
        ));
    }
    let denom = 1. / (va + vb + vc);
    let v = vb * denom;
    let w = vc * denom;
    len(sub(
        p,
        [
            a[0] + ab[0] * v + ac[0] * w,
            a[1] + ab[1] * v + ac[1] * w,
            a[2] + ab[2] * v + ac[2] * w,
        ],
    ))
}
fn object_triangles<'a>(pack: &'a Pack, index: usize, st: &[bool]) -> &'a [Triangle] {
    let o = &pack.objects[index];
    let open = o.aperture.and_then(|i| aperture_open(pack, i as usize, st)) == Some(true);
    if open {
        o.open_triangles.as_ref().unwrap_or(&o.triangles)
    } else {
        &o.triangles
    }
}
/// The query's object filter, its grid membership decided once, at the start.
fn layers(pack: &Pack, q: &Query) -> impl Fn(Layer) -> bool + use<> {
    let inside = q.set == Set::Walk && walk_inside(pack, q);
    let set = q.set;
    move |layer| included(set, inside, layer)
}
/// Pack objects of the query's set with a face within the tolerance of a point.
fn objects_near(pack: &Pack, q: &Query, point: [f64; 3]) -> BTreeSet<usize> {
    let st = states(pack, &q.open);
    let tol = TOLERANCE_MM as f64;
    let wanted = layers(pack, q);
    (0..pack.objects.len())
        .filter(|&i| wanted(pack.objects[i].layer))
        .filter(|&i| {
            object_triangles(pack, i, &st).iter().any(|t| {
                (0..3).all(|k| {
                    let lo = t
                        .iter()
                        .map(|v| f64::from(v[k]))
                        .fold(f64::INFINITY, f64::min);
                    let hi = t
                        .iter()
                        .map(|v| f64::from(v[k]))
                        .fold(f64::NEG_INFINITY, f64::max);
                    point[k] >= lo - tol && point[k] <= hi + tol
                }) && point_triangle(point, t) <= tol
            })
        })
        .collect()
}
/// One object as its own pack (its aperture renumbered), for per-object contacts.
fn single(pack: &Pack, index: usize) -> Pack {
    let mut o = pack.objects[index].clone();
    let mut apertures = vec![];
    if let Some(a) = o.aperture {
        apertures.push(pack.apertures[a as usize].clone());
        o.aperture = Some(0);
    }
    Pack {
        frame: pack.frame.clone(),
        objects: vec![o],
        apertures,
        poses: vec![],
        supports: vec![],
    }
}
/// Every first contact within the tolerance of the best: (object, normal), object by object and, when `faces` is
/// set, face by face within each tied object.
fn ties(pack: &Pack, q: &Query, best: i64, faces: bool) -> Vec<(usize, Point)> {
    let st = states(pack, &q.open);
    let ext = q.shape.extent();
    let lo: [i64; 3] =
        std::array::from_fn(|k| i64::from(q.start[k].min(q.end[k])) - ext[k] - TOLERANCE_MM);
    let hi: [i64; 3] =
        std::array::from_fn(|k| i64::from(q.start[k].max(q.end[k])) + ext[k] + TOLERANCE_MM);
    let touches = |t: &Triangle| {
        (0..3).all(|k| {
            let a = t.iter().map(|v| i64::from(v[k])).min().unwrap();
            let b = t.iter().map(|v| i64::from(v[k])).max().unwrap();
            a <= hi[k] && b >= lo[k]
        })
    };
    let wanted = layers(pack, q);
    let mut out = vec![];
    for i in (0..pack.objects.len()).filter(|&i| wanted(pack.objects[i].layer)) {
        let tris = object_triangles(pack, i, &st);
        if !tris.iter().any(touches) {
            continue;
        }
        let open = pack.objects[i]
            .aperture
            .and_then(|a| aperture_open(pack, a as usize, &st))
            == Some(true);
        let one = single(pack, i);
        let layer = one.objects[0].layer;
        let one_states = if one.apertures.is_empty() {
            vec![]
        } else {
            vec![open]
        };
        let Some(h) = sweep(&one, layer, q.shape.shape(), q.start, q.end, &one_states) else {
            continue;
        };
        if h.distance_mm > best + TOLERANCE_MM {
            continue;
        }
        out.push((i, h.normal_ppm));
        if faces {
            for tri in tris.iter().filter(|t| touches(t)) {
                let mut face = one.clone();
                face.objects[0].triangles = vec![*tri];
                face.objects[0].open_triangles = None;
                face.objects[0].aperture = None;
                face.apertures.clear();
                if let Some(h) = sweep(&face, layer, q.shape.shape(), q.start, q.end, &[])
                    && h.distance_mm <= best + TOLERANCE_MM
                {
                    out.push((i, h.normal_ppm));
                }
            }
        }
    }
    out
}
/// The perturbations of the boundary rule: the shape grown or shrunk by the tolerance, the end moved by it along the
/// travel, the probe moved by it across the travel. Each is named for the report.
fn perturbations(q: &Query) -> Vec<(String, ShapeSpec, Point, Point)> {
    let t = TOLERANCE_MM;
    let travel = [0, 1, 2].map(|k| i64::from(q.end[k]) - i64::from(q.start[k]));
    let major = (0..3).max_by_key(|&k| travel[k].abs()).unwrap();
    let shift = |p: Point, m: [i64; 3]| std::array::from_fn(|k| clamp(i64::from(p[k]) + m[k]));
    let along = |s: i64| {
        let l = (travel.iter().map(|v| (v * v) as f64).sum::<f64>())
            .sqrt()
            .max(1.);
        travel.map(|v| (v as f64 * s as f64 / l).round() as i64)
    };
    let mut out = vec![
        (format!("grown {t} mm"), q.shape.offset(t), q.start, q.end),
        (format!("shrunk {t} mm"), q.shape.offset(-t), q.start, q.end),
        (
            format!("end +{t} mm"),
            q.shape,
            q.start,
            shift(q.end, along(t)),
        ),
        (
            format!("end -{t} mm"),
            q.shape,
            q.start,
            shift(q.end, along(-t)),
        ),
    ];
    for k in (0..3).filter(|&k| k != major) {
        for s in [-t, t] {
            let mut m = [0; 3];
            m[k] = s;
            out.push((
                format!("moved {s:+} mm on {}", ["x", "y", "z"][k]),
                q.shape,
                shift(q.start, m),
                shift(q.end, m),
            ));
        }
    }
    out
}
/// A rules contact agrees with Unreal's: its object has a face within the tolerance of Unreal's contact point, its
/// separation from Unreal's contact along its normal is within the tolerance plus `offset_mm` (how far the perturbation
/// itself moves the contact), and, away from zero travel, its normal is within the face's limit. The reason when not.
fn agrees(pack: &Pack, q: &Query, h: &Hit, uh: &UnrealHit, offset_mm: f64) -> Result<(), String> {
    if !objects_near(pack, q, uh.impact_mm).contains(&h.object) {
        return Err(format!(
            "{} has no face at Unreal's contact point",
            pack.objects[h.object].id
        ));
    }
    let dir = unit(sub(v3(q.end), v3(q.start)));
    let n = unit(v3(h.normal_ppm));
    let initial = h.distance_mm == 0 || uh.start_penetrating || uh.distance_mm < 0.5;
    let raw = (h.distance_mm as f64 - uh.distance_mm).abs();
    let separation = raw * if initial { 1. } else { dot(n, dir).abs() };
    if separation > TOLERANCE_MM as f64 + offset_mm {
        return Err(format!(
            "separation {separation:.2} mm from Unreal's contact"
        ));
    }
    if !initial {
        let st = states(pack, &q.open);
        let limit = normal_limit(&object_triangles(pack, h.object, &st)[h.triangle]);
        let angle = angle_deg(uh.normal, n);
        if angle > limit {
            return Err(format!("normal {angle:.2}° from Unreal's"));
        }
    }
    Ok(())
}
fn describe(pack: &Pack, hit: &Option<Hit>) -> String {
    hit.map(|h| {
        format!(
            "{} at {} mm normal_ppm={:?}",
            pack.objects[h.object].id, h.distance_mm, h.normal_ppm
        )
    })
    .unwrap_or_else(|| "no contact".into())
}
/// The boundary rule with its witness. A discrete difference is a boundary case only if a perturbation within the
/// tolerance makes the rules' first contact what Unreal reports: no contact where Unreal missed, or a contact that
/// agrees with Unreal's object, contact point, distance and normal (`agrees`) where Unreal hit. Returns the witness
/// (the perturbation and its contact) or, when none exists, the closest attempt's reasons.
fn witness(pack: &Pack, q: &Query, unreal: Option<&UnrealHit>) -> Result<String, String> {
    let mut reasons = vec![];
    for (name, shape, s, e) in perturbations(q) {
        let hit = first(pack, q, shape, s, e);
        let offset = TOLERANCE_MM as f64; // every perturbation moves the probe's surface by at most the tolerance
        match (unreal, &hit) {
            (None, None) => return Ok(format!("witness: {name} -> no contact")),
            (Some(uh), Some(h)) => match agrees(pack, q, h, uh, offset) {
                Ok(()) => return Ok(format!("witness: {name} -> {}", describe(pack, &hit))),
                Err(why) => reasons.push(format!("{name}: {why}")),
            },
            (None, Some(_)) => reasons.push(format!("{name}: {}", describe(pack, &hit))),
            (Some(_), None) => reasons.push(format!("{name}: no contact")),
        }
    }
    Err(format!("no witness ({})", reasons.join("; ")))
}
fn grid_boundary(pack: &Pack, q: &Query, inside: bool) -> bool {
    let half = match q.shape {
        ShapeSpec::Capsule { half_segment, .. } => i64::from(half_segment),
        _ => 0,
    };
    let t = TOLERANCE_MM;
    let mut trials = vec![(q.start, half + t), (q.start, (half - t).max(0))];
    for k in 0..3 {
        for s in [-t, t] {
            let mut c = q.start;
            c[k] = clamp(i64::from(c[k]) + s);
            trials.push((c, half));
        }
    }
    trials
        .into_iter()
        .any(|(c, h)| in_grid(pack, c, h as u32) != inside)
}
/// The normal tolerance for a hit face: the floor, or the tilt two lattice offsets give across its smallest altitude.
fn normal_limit(t: &Triangle) -> f64 {
    let [a, b, c] = t.map(v3);
    let edges = [len(sub(b, a)), len(sub(c, b)), len(sub(a, c))];
    let longest = edges.iter().copied().fold(0., f64::max);
    let n = {
        let (u, v) = (sub(b, a), sub(c, a));
        [
            u[1] * v[2] - u[2] * v[1],
            u[2] * v[0] - u[0] * v[2],
            u[0] * v[1] - u[1] * v[0],
        ]
    };
    let altitude = if longest > 0. { len(n) / longest } else { 0. };
    if altitude <= 0. {
        return 90.;
    }
    NORMAL_DEG.max((2. * LATTICE_OFFSET_MM / altitude).atan().to_degrees())
}
fn angle_deg(a: [f64; 3], b: [f64; 3]) -> f64 {
    let c = dot(unit(a), unit(b)).clamp(-1., 1.);
    c.acos().to_degrees()
}
fn percentile(mut v: Vec<f64>, p: f64) -> f64 {
    if v.is_empty() {
        return 0.;
    }
    v.sort_by(f64::total_cmp);
    let rank = ((p * v.len() as f64).ceil() as usize).clamp(1, v.len());
    v[rank - 1]
}
#[derive(Default)]
struct Tally {
    queries: usize,
    compared: usize,
    uncovered: usize,
    both_hit: usize,
    both_miss: usize,
    boundary: usize,
    discrete: usize,
    geometric: usize,
    ties: usize,
    raw: Vec<f64>,
    separation: Vec<f64>,
    angle: Vec<f64>,
    clearance: Vec<f64>,
    decisions: usize,
    decision_disagreements: usize,
}

/// Compare Unreal's outcomes with the rules' for the same script. Returns the report and whether the gate passes.
pub fn compare(
    ship: &Pack,
    station: &Pack,
    rules: &Rules,
    unreal: &Unreal,
) -> Result<(String, bool), String> {
    let script = &rules.script;
    let ue: BTreeMap<&str, &UnrealOutcome> =
        unreal.outcomes.iter().map(|o| (o.id.as_str(), o)).collect();
    // A query near an aperture Unreal could not pose compares nothing (its state there is unknown).
    let unposed: Vec<(Frame, String, [i64; 3], [i64; 3])> = unreal
        .unposed
        .iter()
        .filter_map(|u| {
            let pack = pack_of(u.frame, ship, station);
            let i = pack.apertures.iter().position(|a| a.id == u.aperture)?;
            bounds(aperture_triangles(pack, i))
                .map(|(lo, hi)| (u.frame, u.aperture.clone(), lo, hi))
        })
        .collect();
    let mut lines = vec![];
    let mut tally: BTreeMap<Frame, Tally> = BTreeMap::new();
    let mut boundary_ids = BTreeSet::new();
    let mut uncovered_by: BTreeMap<String, usize> = BTreeMap::new(); // reason class -> queries
    let mut uncovered_lines: Vec<String> = vec![];
    let mut ue_support: BTreeMap<&str, Option<[f64; 3]>> = BTreeMap::new();
    for (q, r) in script.queries.iter().zip(&rules.outcomes) {
        if q.id != r.id {
            return Err(format!("rules outcome {} out of order", r.id));
        }
        let pack = pack_of(q.frame, ship, station);
        let t = tally.entry(q.frame).or_default();
        t.queries += 1;
        let Some(u) = ue.get(q.id.as_str()) else {
            return Err(format!("no Unreal outcome for {}", q.id));
        };
        let ext = q.shape.extent();
        let qlo: [i64; 3] = std::array::from_fn(|k| i64::from(q.start[k].min(q.end[k])) - ext[k]);
        let qhi: [i64; 3] = std::array::from_fn(|k| i64::from(q.start[k].max(q.end[k])) + ext[k]);
        // Coverage: every reason a query cannot be compared, all of them, by query.
        let meets = |frame: Frame, aperture: &str| {
            let pack = pack_of(frame, ship, station);
            pack.apertures
                .iter()
                .position(|a| a.id == aperture)
                .and_then(|i| bounds(aperture_triangles(pack, i)))
                .is_some_and(|(lo, hi)| (0..3).all(|k| lo[k] <= qhi[k] && hi[k] >= qlo[k]))
        };
        let mut reasons: Vec<String> = vec![];
        for (f, id, lo, hi) in &unposed {
            if *f == q.frame && (0..3).all(|k| lo[k] <= qhi[k] && hi[k] >= qlo[k]) {
                reasons.push(format!(
                    "aperture {id} unposed in every group (no Unreal door or clip of its own)"
                ));
            }
        }
        for a in u.unposed.iter().filter(|a| meets(q.frame, a)) {
            if unposed.iter().any(|(f, id, _, _)| *f == q.frame && id == a) {
                continue;
            }
            // A clip aperture (`<frame>/<fragment>`) is only checked as presented; wanted closed, it is never posed.
            let clip_aperture = a
                .strip_prefix(pack.frame.as_str())
                .is_some_and(|rest| rest.starts_with('/'));
            if clip_aperture && !q.open.contains(a) {
                reasons.push(format!(
                    "clip aperture {a} wanted closed (never posed: the landing gear's closed state)"
                ));
            } else {
                reasons.push(format!(
                    "aperture {a} not established in its group (door state or clip endpoint)"
                ));
            }
        }
        for m in &unreal.unmatched {
            if m.frame == q.frame
                && (0..3).all(|k| m.lo_mm[k] <= qhi[k] as f64 && m.hi_mm[k] >= qlo[k] as f64)
            {
                reasons.push(format!(
                    "Unreal door {} with no pack aperture (box [{:.0} {:.0} {:.0}]..[{:.0} {:.0} {:.0}] mm)",
                    m.entity, m.lo_mm[0], m.lo_mm[1], m.lo_mm[2], m.hi_mm[0], m.hi_mm[1], m.hi_mm[2]
                ));
            }
        }
        if !reasons.is_empty() {
            t.uncovered += 1;
            let classes: BTreeSet<String> = reasons
                .iter()
                .map(|why| why.split_whitespace().take(2).collect::<Vec<_>>().join(" "))
                .collect();
            for class in classes {
                *uncovered_by.entry(class).or_default() += 1;
            }
            uncovered_lines.push(format!("UNCOVERED {}: {}", q.id, reasons.join("; ")));
            continue;
        }
        t.compared += 1;
        ue_support.insert(q.id.as_str(), u.hit.as_ref().map(|h| h.normal));
        // Grid membership (the pawn rule's first decision).
        if let (Some(a), Some(b)) = (r.in_grid, u.in_grid)
            && a != b
        {
            if grid_boundary(pack, q, a) {
                t.boundary += 1;
                boundary_ids.insert(q.id.clone());
                lines.push(format!("BOUNDARY {} in_grid rules={a} unreal={b}", q.id));
            } else {
                t.discrete += 1;
                lines.push(format!("DISAGREE {} in_grid rules={a} unreal={b}", q.id));
            }
            continue;
        }
        match (&r.hit, &u.hit) {
            (None, None) => t.both_miss += 1,
            (Some(_), None) | (None, Some(_)) => {
                let what = match (&r.hit, &u.hit) {
                    (Some(h), _) => format!(
                        "rules hit {} at {} mm, Unreal missed",
                        h.object_id, h.distance_mm
                    ),
                    (_, Some(h)) => format!(
                        "Unreal hit {} at {:.2} mm (near {:?}), rules missed",
                        h.component,
                        h.distance_mm,
                        objects_near(pack, q, h.impact_mm)
                            .iter()
                            .map(|&i| pack.objects[i].id.as_str())
                            .collect::<Vec<_>>()
                    ),
                    _ => unreachable!(),
                };
                match witness(pack, q, u.hit.as_ref()) {
                    Ok(w) => {
                        t.boundary += 1;
                        boundary_ids.insert(q.id.clone());
                        lines.push(format!("BOUNDARY {} {what}; {w}", q.id));
                    }
                    Err(why) => {
                        t.discrete += 1;
                        lines.push(format!("DISAGREE {} {what}; {why}", q.id));
                    }
                }
            }
            (Some(rh), Some(uh)) => {
                t.both_hit += 1;
                let travel = sub(v3(q.end), v3(q.start));
                let dir = unit(travel);
                let rn = unit(v3(rh.normal_ppm));
                let raw = (uh.distance_mm - rh.distance_mm as f64).abs();
                let cos = dot(rn, dir).abs();
                let initial = rh.distance_mm == 0 || uh.start_penetrating || uh.distance_mm < 0.5;
                let separation = raw * if initial { 1. } else { cos };
                // Hit object: the rules' object, or any object tied with it within the tolerance, has a face at
                // Unreal's contact point.
                let near = objects_near(pack, q, uh.impact_mm);
                let same = near.contains(&rh.object) || {
                    let hit = ties(pack, q, rh.distance_mm, false)
                        .iter()
                        .any(|(o, _)| near.contains(o));
                    if hit {
                        t.ties += 1;
                    }
                    hit
                };
                if !same {
                    // A graze: the earlier of the two contacts exists only within the tolerance band. It is a boundary
                    // case only with a witness: a perturbation whose first contact is Unreal's (object at Unreal's
                    // contact point, distance and normal), so a graze cannot hide a second, unrelated difference.
                    let what = format!(
                        "object rules={} at {} mm, unreal={} at {:.2} mm (near {:?})",
                        rh.object_id,
                        rh.distance_mm,
                        uh.component,
                        uh.distance_mm,
                        near.iter()
                            .map(|&i| pack.objects[i].id.as_str())
                            .collect::<Vec<_>>()
                    );
                    match witness(pack, q, Some(uh)) {
                        Ok(w) => {
                            t.boundary += 1;
                            boundary_ids.insert(q.id.clone());
                            lines.push(format!("BOUNDARY {} graze {what}; {w}", q.id));
                        }
                        Err(why) => {
                            t.discrete += 1;
                            lines.push(format!("DISAGREE {} {what}; {why}", q.id));
                        }
                    }
                    continue;
                }
                // Geometric statistics over the hits that agree on the object (graze and boundary cases are listed above).
                t.raw.push(raw);
                t.separation.push(separation);
                if q.shape == ShapeSpec::Ray && q.id.contains("/gear/") {
                    t.clearance.push(raw);
                }
                let mut bad = vec![];
                if separation > TOLERANCE_MM as f64 {
                    bad.push(format!(
                        "separation {separation:.2} mm (raw {raw:.2}, d_rules={} d_unreal={:.2})",
                        rh.distance_mm, uh.distance_mm
                    ));
                }
                if !initial {
                    let st = states(pack, &q.open);
                    let limit = normal_limit(&object_triangles(pack, rh.object, &st)[rh.triangle]);
                    let mut angle = angle_deg(uh.normal, rn);
                    if angle > limit {
                        let faces = ties(pack, q, rh.distance_mm, true);
                        let best = faces
                            .iter()
                            .map(|(_, n)| angle_deg(uh.normal, v3(*n)))
                            .fold(angle, f64::min);
                        if best <= limit {
                            t.ties += 1;
                            angle = best;
                        }
                    }
                    t.angle.push(angle);
                    if angle > limit {
                        // Reported with the perturbation evidence (informational: it does not change the count).
                        let evidence = witness(pack, q, Some(uh)).unwrap_or_else(|why| why);
                        bad.push(format!(
                            "normal {angle:.2}° rules={:?} unreal=[{:.4}, {:.4}, {:.4}] incidence={:.2}°; {evidence}",
                            rh.normal_ppm,
                            uh.normal[0],
                            uh.normal[1],
                            uh.normal[2],
                            90. - angle_deg(rn, dir).min(180. - angle_deg(rn, dir))
                        ));
                    }
                }
                if !bad.is_empty() {
                    t.geometric += 1;
                    lines.push(format!(
                        "OUTSIDE {} {} ({})",
                        q.id,
                        bad.join("; "),
                        rh.object_id
                    ));
                }
            }
        }
    }
    for d in &script.decisions {
        let frame = Frame::Environment;
        let t = tally.entry(frame).or_default();
        if d.queries
            .iter()
            .any(|id| !ue_support.contains_key(id.as_str()))
        {
            continue;
        }
        t.decisions += 1;
        let rules_value = rules.decisions[&d.id];
        let up = v3(d.up_ppm);
        let unreal_value = d
            .queries
            .iter()
            .all(|id| ue_support[id.as_str()].is_some_and(|n| dot(n, up) > 0.));
        if rules_value != unreal_value {
            if d.queries.iter().any(|id| boundary_ids.contains(id)) {
                lines.push(format!(
                    "BOUNDARY {} rules={rules_value} unreal={unreal_value}",
                    d.id
                ));
            } else {
                t.decision_disagreements += 1;
                lines.push(format!(
                    "DISAGREE {} rules={rules_value} unreal={unreal_value}",
                    d.id
                ));
            }
        }
    }
    let mut pass = true;
    let mut summary = vec![format!(
        "{VERSION} vehicle={} environment={} tolerance_mm={TOLERANCE_MM} normal_deg={NORMAL_DEG}",
        script.vehicle.digest, script.environment.digest
    )];
    summary.push(
        "frame | queries | compared | uncovered | both hit | both miss | discrete disagreements | boundary | ties | outside tolerance | decisions (disagree) | raw Δd max/p99 mm | separation max/p99 mm | normal max/p99 ° | gear clearance max mm".into(),
    );
    for (frame, t) in &tally {
        pass &=
            t.discrete == 0 && t.geometric == 0 && t.decision_disagreements == 0 && t.compared > 0;
        let mx = |v: &Vec<f64>| v.iter().copied().fold(0., f64::max);
        summary.push(format!(
            "{frame:?} | {} | {} | {} | {} | {} | {} | {} | {} | {} | {} ({}) | {:.2}/{:.2} | {:.2}/{:.2} | {:.2}/{:.2} | {:.2}",
            t.queries,
            t.compared,
            t.uncovered,
            t.both_hit,
            t.both_miss,
            t.discrete,
            t.boundary,
            t.ties,
            t.geometric,
            t.decisions,
            t.decision_disagreements,
            mx(&t.raw),
            percentile(t.raw.clone(), 0.99),
            mx(&t.separation),
            percentile(t.separation.clone(), 0.99),
            mx(&t.angle),
            percentile(t.angle.clone(), 0.99),
            mx(&t.clearance),
        ));
    }
    summary.push(if pass { "PASS".into() } else { "FAIL".into() });
    for u in &unreal.unposed {
        summary.push(format!(
            "UNPOSED {:?} {} (every group)",
            u.frame, u.aperture
        ));
    }
    for m in &unreal.unmatched {
        summary.push(format!(
            "UNMATCHED {:?} door {} (no aperture in the pack: its region is uncovered)",
            m.frame, m.entity
        ));
    }
    for (class, n) in &uncovered_by {
        summary.push(format!("UNCOVERED-BY {class}: {n} queries"));
    }
    summary.extend(uncovered_lines);
    summary.extend(lines);
    Ok((summary.join("\n"), pass))
}

fn read(path: &str, kind: uc_pack::Kind) -> Result<(Pack, Digest), String> {
    crate::contact::read_contact(path, kind)
}
/// `uc-bot --contact-gate VEHICLE ENVIRONMENT`: the script and the rules' outcomes as one JSON document.
pub fn rules(ship: &str, station: &str) -> Result<String, String> {
    let (ship, sid) = read(ship, uc_pack::Kind::Vehicle)?;
    let (station, eid) = read(station, uc_pack::Kind::Environment)?;
    let s = script(&ship, sid, &station, eid)?;
    serde_json::to_string(&evaluate(&ship, &station, s)).map_err(|e| e.to_string())
}
/// `uc-bot --session-pack PACK DIGEST`: the pack through `uc_create_with_pack` under the configured content digest
/// (accepted), under that digest with one bit flipped and with one pack byte flipped (both refused).
pub fn session(path: &str, digest: &str) -> Result<String, String> {
    use ucsim::{UC_OK, UcConfig, uc_create_with_pack, uc_destroy, uc_stop};
    let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
    let configured = blake3::Hash::from_hex(digest).map_err(|e| format!("digest: {e}"))?;
    let len = u32::try_from(bytes.len()).map_err(|_| "pack too large")?;
    let create = |cfg: &UcConfig, bytes: &[u8]| -> u32 {
        let mut handle = std::ptr::null_mut();
        // SAFETY: the config and bytes outlive the call; a created session is stopped and destroyed at once.
        let code = unsafe { uc_create_with_pack(cfg, bytes.as_ptr(), len, &mut handle) };
        if code == UC_OK {
            unsafe {
                uc_stop(handle);
                uc_destroy(handle);
            }
        }
        code
    };
    let mut cfg = UcConfig::toy();
    cfg.pack_digest = *configured.as_bytes();
    let accepted = create(&cfg, &bytes);
    let mut wrong = cfg;
    wrong.pack_digest[0] ^= 1;
    let mismatched = create(&wrong, &bytes);
    let mut flipped = bytes.clone();
    let mid = flipped.len() / 2;
    flipped[mid] ^= 1;
    let corrupt = create(&cfg, &flipped);
    let line = format!(
        "session-pack digest={digest} bytes={} accepted={accepted} mismatched_digest={mismatched} flipped_byte={corrupt}",
        bytes.len()
    );
    if accepted != UC_OK || mismatched == UC_OK || corrupt == UC_OK {
        return Err(line);
    }
    Ok(line)
}
/// `uc-bot --section-digests PACK` (WP-F2 §2's cross-target exit, extended by WP-F6 §12 PR 1): the pack decoded, each
/// section re-encoded, one line per section (`section=<kind> schema=<n> id=<id> section_digest=<hex>`), then the pack's
/// digest and the re-encoded pack's. Run on both targets, the lines must be equal; a re-encoding that differs from the
/// file is an error.
pub fn section_digests(path: &str) -> Result<String, String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
    let (bundle, digest) = uc_pack::Bundle::decode(&bytes).map_err(|e| format!("{path}: {e:#}"))?;
    let mut lines = Vec::with_capacity(bundle.sections.len() + 1);
    for s in &bundle.sections {
        let d = s.digest().map_err(|e| format!("{path}: {e:#}"))?;
        lines.push(format!("section={} schema={} id={} section_digest={d}", s.body.kind().name(), s.schema, s.id));
    }
    let again = bundle.encode().map_err(|e| format!("{path}: {e:#}"))?;
    if again != bytes {
        return Err(format!("{path}: the decoded pack re-encodes to other bytes"));
    }
    lines.push(format!("pack_digest={digest} bytes={} re-encoded=equal", bytes.len()));
    Ok(lines.join("
"))
}
/// `uc-bot --contact-compare VEHICLE ENVIRONMENT RULES UNREAL`.
pub fn compare_files(
    ship: &str,
    station: &str,
    rules: &str,
    unreal: &str,
) -> Result<(String, bool), String> {
    let (ship, sid) = read(ship, uc_pack::Kind::Vehicle)?;
    let (station, eid) = read(station, uc_pack::Kind::Environment)?;
    let r: Rules =
        serde_json::from_slice(&std::fs::read(rules).map_err(|e| format!("{rules}: {e}"))?)
            .map_err(|e| format!("{rules}: {e}"))?;
    if r.script.vehicle.digest != sid.to_hex().as_str()
        || r.script.environment.digest != eid.to_hex().as_str()
    {
        return Err("the rules outcomes were made from other packs".into());
    }
    let u: Unreal =
        serde_json::from_slice(&std::fs::read(unreal).map_err(|e| format!("{unreal}: {e}"))?)
            .map_err(|e| format!("{unreal}: {e}"))?;
    // The Unreal outcomes must answer this script: the packs it names, as Unreal read them.
    if u.vehicle_digest != r.script.vehicle.digest
        || u.environment_digest != r.script.environment.digest
    {
        return Err(format!(
            "the Unreal outcomes answer another script (vehicle {}, environment {})",
            u.vehicle_digest, u.environment_digest
        ));
    }
    compare(&ship, &station, &r, &u)
}

#[cfg(test)]
mod tests {
    use super::*;
    /// `--section-digests` on the quantum fixture's pack: one line per section, then the pack digest, the re-encoding
    /// equal to the file.
    #[test]
    fn section_digests_reencode_a_pack() {
        let q: uc_pack::Quantum = serde_json::from_str(include_str!("../../uc-pack/fixtures/quantum.json")).unwrap();
        let bundle = uc_pack::Bundle::single("ship", uc_pack::Body::Quantum(q));
        let bytes = bundle.encode().unwrap();
        let path = std::env::temp_dir().join(format!("uc-section-digests-{}.pack", std::process::id()));
        std::fs::write(&path, &bytes).unwrap();
        let out = section_digests(path.to_str().unwrap()).unwrap();
        let _ = std::fs::remove_file(&path);
        let lines: Vec<&str> = out.lines().collect();
        assert_eq!(lines.len(), 2, "{out}");
        assert_eq!(lines[0], format!("section=quantum schema=1 id=ship section_digest={}", bundle.sections[0].digest().unwrap()));
        assert!(lines[1].starts_with("pack_digest=") && lines[1].ends_with("re-encoded=equal"), "{out}");
    }
    /// The pack as both roles in one v2 bundle: a test can pass one file as vehicle and environment.
    fn both(pack: &Pack) -> uc_pack::Bundle {
        uc_pack::Bundle::merge([
            uc_pack::Bundle::single("fixture", uc_pack::Body::Vehicle(pack.clone())),
            uc_pack::Bundle::single("fixture", uc_pack::Body::Environment(pack.clone())),
        ])
        .unwrap()
    }
    /// A contact frame through the v2 container, with that bundle's digest.
    fn sealed(pack: Pack) -> (Pack, Digest) {
        let (bundle, digest) = uc_pack::Bundle::decode(&both(&pack).encode().unwrap()).unwrap();
        (
            bundle
                .contact(uc_pack::Kind::Environment)
                .unwrap()
                .1
                .clone(),
            digest,
        )
    }
    fn fixture(s: &str) -> (Pack, Digest) {
        sealed(serde_json::from_str(s).unwrap())
    }
    fn packs() -> ((Pack, Digest), (Pack, Digest)) {
        (
            fixture(include_str!("../../uc-pack/fixtures/vehicle.json")),
            fixture(include_str!("../../uc-pack/fixtures/platform.json")),
        )
    }
    /// Unreal outcomes that echo the rules exactly (contact point on the hit face).
    fn echo(ship: &Pack, station: &Pack, rules: &Rules) -> Unreal {
        let outcomes = rules
            .script
            .queries
            .iter()
            .zip(&rules.outcomes)
            .map(|(q, r)| {
                let pack = pack_of(q.frame, ship, station);
                let hit = r.hit.as_ref().map(|h| {
                    let st = states(pack, &q.open);
                    let t = object_triangles(pack, h.object, &st)[h.triangle];
                    let c = centroid(&t);
                    // The face point closest to the probe's start is a contact point for these flat fixtures.
                    let impact = if q.shape == ShapeSpec::Ray {
                        let d = unit(sub(v3(q.end), v3(q.start)));
                        let s = v3(q.start);
                        [0, 1, 2].map(|k| s[k] + d[k] * h.distance_mm as f64)
                    } else {
                        c.map(|v| v as f64)
                    };
                    UnrealHit {
                        distance_mm: h.distance_mm as f64,
                        normal: unit(v3(h.normal_ppm)),
                        impact_mm: impact,
                        start_penetrating: false,
                        component: h.object_id.clone(),
                    }
                });
                UnrealOutcome {
                    id: q.id.clone(),
                    hit,
                    in_grid: r.in_grid,
                    unposed: vec![],
                }
            })
            .collect();
        Unreal {
            outcomes,
            unposed: vec![],
            unmatched: vec![],
            vehicle_digest: rules.script.vehicle.digest.clone(),
            environment_digest: rules.script.environment.digest.clone(),
            run: "test".into(),
        }
    }
    #[test]
    fn script_is_deterministic_and_round_trips() {
        let ((ship, sid), (room, rid)) = packs();
        let a = serde_json::to_string(&evaluate(
            &ship,
            &room,
            script(&ship, sid, &room, rid).unwrap(),
        ))
        .unwrap();
        let b = serde_json::to_string(&evaluate(
            &ship,
            &room,
            script(&ship, sid, &room, rid).unwrap(),
        ))
        .unwrap();
        assert_eq!(a, b);
        let back: Rules = serde_json::from_str(&a).unwrap();
        assert_eq!(serde_json::to_string(&back).unwrap(), a);
        assert!(
            back.script
                .queries
                .iter()
                .any(|q| q.frame == Frame::Environment)
        );
        assert!(!back.decisions.is_empty());
    }
    #[test]
    fn echoed_outcomes_pass_and_a_moved_contact_fails() {
        let ((ship, sid), (room, rid)) = packs();
        let rules = evaluate(&ship, &room, script(&ship, sid, &room, rid).unwrap());
        let mut unreal = echo(&ship, &room, &rules);
        let (report, pass) = compare(&ship, &room, &rules, &unreal).unwrap();
        assert!(pass, "{report}");
        // A contact 10 mm late on a head-on gear ray is outside the separation tolerance.
        let gear = rules
            .script
            .queries
            .iter()
            .position(|q| {
                q.id.contains("/gear/") && rules.outcomes[unreal_index(&rules, &q.id)].hit.is_some()
            })
            .unwrap();
        unreal.outcomes[gear].hit.as_mut().unwrap().distance_mm += 10.;
        let (report, pass) = compare(&ship, &room, &rules, &unreal).unwrap();
        assert!(!pass && report.contains("OUTSIDE"), "{report}");
    }
    fn unreal_index(rules: &Rules, id: &str) -> usize {
        rules.outcomes.iter().position(|o| o.id == id).unwrap()
    }
    /// A capsule (radius 100 mm) along +X past a plate 99 mm to its side (x 500..700) towards a wall at x = 1500.
    fn graze_case(plate_y: i32, end_x: i32) -> (Pack, Rules) {
        let rect = |a: Point, b: Point, c: Point, d: Point| vec![[a, b, c], [a, c, d]];
        let object = |id: &str, triangles| uc_pack::Object {
            id: id.into(),
            layer: Layer::Deck,
            triangles,
            aperture: None,
            open_triangles: None,
        };
        let pack = Pack {
            frame: "graze".into(),
            objects: vec![
                object(
                    "plate",
                    rect(
                        [500, plate_y, -500],
                        [700, plate_y, -500],
                        [700, plate_y, 500],
                        [500, plate_y, 500],
                    ),
                ),
                object(
                    "wall",
                    rect(
                        [1500, -500, -500],
                        [1500, 500, -500],
                        [1500, 500, 500],
                        [1500, -500, 500],
                    ),
                ),
            ],
            apertures: vec![],
            poses: vec![],
            supports: vec![],
        };
        let (pack, digest) = sealed(pack);
        let script = Script {
            version: VERSION.into(),
            tolerance_mm: TOLERANCE_MM,
            normal_deg: NORMAL_DEG,
            vehicle: Source {
                frame: pack.frame.clone(),
                digest: digest.to_hex().to_string(),
            },
            environment: Source {
                frame: pack.frame.clone(),
                digest: digest.to_hex().to_string(),
            },
            apertures: BTreeMap::new(),
            queries: vec![Query {
                id: "graze".into(),
                frame: Frame::Vehicle,
                set: Set::Deck,
                shape: ShapeSpec::Capsule {
                    radius: 100,
                    half_segment: 0,
                },
                start: [0, 0, 0],
                end: [end_x, 0, 0],
                open: vec![],
            }],
            decisions: vec![],
        };
        let rules = evaluate(&pack, &pack, script);
        (pack, rules)
    }
    fn unreal(rules: &Rules, hit: Option<UnrealHit>) -> Unreal {
        Unreal {
            outcomes: vec![UnrealOutcome {
                id: "graze".into(),
                hit,
                in_grid: None,
                unposed: vec![],
            }],
            unposed: vec![],
            unmatched: vec![],
            vehicle_digest: rules.script.vehicle.digest.clone(),
            environment_digest: rules.script.environment.digest.clone(),
            run: "test".into(),
        }
    }
    fn wall_hit(distance_mm: f64, impact_mm: [f64; 3]) -> Option<UnrealHit> {
        Some(UnrealHit {
            distance_mm,
            normal: [-1., 0., 0.],
            impact_mm,
            start_penetrating: false,
            component: "wall".into(),
        })
    }
    #[test]
    fn a_graze_with_unreals_later_contact_as_its_witness_is_a_boundary_case() {
        let (pack, rules) = graze_case(99, 2000);
        // The rules graze the plate (99 mm < 100 mm); shrunk by 2 mm the capsule reaches the wall at 1402 mm.
        assert_eq!(rules.outcomes[0].hit.as_ref().unwrap().object_id, "plate");
        let (report, pass) = compare(
            &pack,
            &pack,
            &rules,
            &unreal(&rules, wall_hit(1400., [1500., 0., 0.])),
        )
        .unwrap();
        assert!(
            pass && report.contains("BOUNDARY graze")
                && report.contains("witness: shrunk 2 mm -> wall at 1402 mm"),
            "{report}"
        );
    }
    #[test]
    fn a_graze_followed_by_a_wrong_later_contact_is_a_disagreement() {
        let (pack, rules) = graze_case(99, 2000);
        // The same graze, but Unreal's later contact is 60 mm late on the wall, or on no pack face at all.
        for hit in [
            wall_hit(1460., [1500., 0., 0.]),
            wall_hit(1400., [1500., 0., 900.]),
        ] {
            let (report, pass) = compare(&pack, &pack, &rules, &unreal(&rules, hit)).unwrap();
            assert!(
                !pass && report.contains("DISAGREE graze") && report.contains("no witness"),
                "{report}"
            );
        }
    }
    #[test]
    fn a_hit_miss_flip_must_reach_unreals_contact_point() {
        // The rules miss a plate 101 mm to the side (grown by 2 mm they touch it) and stop before the wall.
        let (pack, rules) = graze_case(101, 1000);
        assert!(rules.outcomes[0].hit.is_none());
        // Unreal touches the plate's near edge (its face 1.5 mm closer): the normal points from that edge to the axis.
        let plate = |distance_mm, impact_mm| {
            Some(UnrealHit {
                distance_mm,
                normal: [-0.0998, -0.995, 0.],
                impact_mm,
                start_penetrating: false,
                component: "plate".into(),
            })
        };
        let (report, pass) = compare(
            &pack,
            &pack,
            &rules,
            &unreal(&rules, plate(490., [500., 99.5, 0.])),
        )
        .unwrap();
        assert!(
            pass && report.contains("witness: grown 2 mm -> plate"),
            "{report}"
        );
        // A contact elsewhere along the sweep is not that flip.
        let (report, pass) = compare(
            &pack,
            &pack,
            &rules,
            &unreal(&rules, plate(900., [900., 99.5, 0.])),
        )
        .unwrap();
        assert!(!pass && report.contains("DISAGREE graze"), "{report}");
    }
    #[test]
    fn unreal_outcomes_for_another_script_are_refused() {
        let (pack, rules) = graze_case(99, 2000);
        let dir = tempfile_dir();
        let write = |name: &str, bytes: &[u8]| {
            let p = dir.join(name);
            std::fs::write(&p, bytes).unwrap();
            p.to_string_lossy().into_owned()
        };
        // One file for both roles, the bundle whose digest the script names (`sealed`).
        let packf = write("p.ucpack", &both(&pack).encode().unwrap());
        let rulesf = write("r.json", serde_json::to_string(&rules).unwrap().as_bytes());
        let mut u = unreal(&rules, wall_hit(1400., [1500., 0., 0.]));
        u.vehicle_digest = "0".repeat(64);
        let text = format!(
            "{{\"outcomes\":[],\"vehicle_digest\":\"{}\",\"environment_digest\":\"{}\"}}",
            u.vehicle_digest, u.environment_digest
        );
        let unrealf = write("u.json", text.as_bytes());
        let err = compare_files(&packf, &packf, &rulesf, &unrealf).unwrap_err();
        assert!(err.contains("another script"), "{err}");
    }
    #[test]
    fn every_uncovered_query_is_listed_with_all_its_reasons() {
        // Review r2: the report names each uncovered query and every reason, here an Unreal door with no pack aperture.
        let (pack, rules) = graze_case(99, 2000);
        let mut u = unreal(&rules, wall_hit(1400., [1500., 0., 0.]));
        for entity in ["locker_a", "locker_b"] {
            u.unmatched.push(Unmatched {
                frame: Frame::Vehicle,
                entity: entity.into(),
                lo_mm: [900., -50., -50.],
                hi_mm: [1000., 50., 50.],
            });
        }
        let (report, pass) = compare(&pack, &pack, &rules, &u).unwrap();
        assert!(!pass, "nothing compared: {report}");
        assert!(
            report.contains("UNCOVERED graze: Unreal door locker_a with no pack aperture")
                && report.contains("; Unreal door locker_b with no pack aperture")
                && report.contains("UNCOVERED-BY Unreal door: 1 queries"),
            "{report}"
        );
    }
    fn tempfile_dir() -> std::path::PathBuf {
        let d = std::env::temp_dir().join(format!("uc-gate-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        d
    }
    #[test]
    fn a_missed_face_is_a_discrete_disagreement() {
        let ((ship, sid), (room, rid)) = packs();
        let rules = evaluate(&ship, &room, script(&ship, sid, &room, rid).unwrap());
        let mut unreal = echo(&ship, &room, &rules);
        let i = rules
            .outcomes
            .iter()
            .position(|o| o.id.starts_with("e/pad/") && o.id.ends_with("/ray") && o.hit.is_some())
            .unwrap();
        unreal.outcomes[i].hit = None;
        let (report, pass) = compare(&ship, &room, &rules, &unreal).unwrap();
        assert!(!pass && report.contains("DISAGREE"), "{report}");
    }
}
