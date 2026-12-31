//! Equiangular cube lattice, shared post addresses and radial patch frames.
use std::f64::consts::FRAC_PI_4;

const INDEX_MASK: u64 = (1 << 24) - 1;

/// Body, face, level and two 24-bit line indexes.
#[derive(Clone, Copy, Debug, Eq, Hash, PartialEq)]
pub struct PostAddr(pub u64);

/// Same packing as a post address, with indexes strictly below 2^level.
#[derive(Clone, Copy, Debug, Eq, Hash, PartialEq)]
pub struct Node(pub u64);

/// Tagged patch address with a height rung and two level-9 cell indexes.
#[derive(Clone, Copy, Debug, Eq, Hash, PartialEq)]
pub struct PatchFrame(pub u32);

impl PostAddr {
    /// Pack a post, including either endpoint on each axis.
    pub fn new(body: u8, face: u8, level: u8, i: u32, j: u32) -> Self {
        assert!(face < 6 && level <= 23 && i <= 1 << level && j <= 1 << level);
        Self(
            (u64::from(body) << 56)
                | (u64::from(face) << 53)
                | (u64::from(level) << 48)
                | (u64::from(i) << 24)
                | u64::from(j),
        )
    }

    /// Unpack (body, face, level, i, j).
    pub fn parts(self) -> (u8, u8, u8, u32, u32) {
        (
            (self.0 >> 56) as u8,
            ((self.0 >> 53) & 7) as u8,
            ((self.0 >> 48) & 31) as u8,
            ((self.0 >> 24) & INDEX_MASK) as u32,
            (self.0 & INDEX_MASK) as u32,
        )
    }

    pub fn direction(self) -> [f64; 3] {
        let (_, face, level, i, j) = self.parts();
        direction(face, i64::from(i), i64::from(j), 1 << level)
    }

    /// The reference sphere position in units of 2^-10 metres.
    pub fn place(self, radius_m: u32) -> [i64; 3] {
        place(self.direction(), radius_m)
    }
}

impl Node {
    /// Pack a cell on the named face.
    pub fn new(body: u8, face: u8, level: u8, i: u32, j: u32) -> Self {
        assert!(level <= 23 && i < 1 << level && j < 1 << level);
        Self(PostAddr::new(body, face, level, i, j).0)
    }

    pub fn parts(self) -> (u8, u8, u8, u32, u32) {
        PostAddr(self.0).parts()
    }
}

impl PatchFrame {
    pub fn new(body: u8, face: u8, rung: u8, i: u32, j: u32) -> Self {
        assert!(face < 6 && rung < 4 && i < 512 && j < 512);
        Self(
            (1 << 31)
                | (u32::from(body) << 23)
                | (u32::from(face) << 20)
                | (u32::from(rung) << 18)
                | (i << 9)
                | j,
        )
    }

    /// The X, Y, Z axes followed by the origin in millimetres.
    pub fn axes(self, radius_m: u32) -> [[f64; 3]; 4] {
        let face = ((self.0 >> 20) & 7) as u8;
        let rung = i64::from((self.0 >> 18) & 3);
        let i = i64::from((self.0 >> 9) & 511);
        let j = i64::from(self.0 & 511);
        let z = direction(face, 2 * i + 1, 2 * j + 1, 1024);
        let [x, y, z] = radial_axes(face, z);
        let radius_mm = i64::from(radius_m) * 1000 + (4096 * rung - 6144) * 1000;
        [x, y, z, z.map(|p| p * radius_mm as f64)]
    }
}

pub(crate) fn radial_axes(face: u8, z: [f64; 3]) -> [[f64; 3]; 3] {
    let u = (usize::from(face >> 1) + 1) % 3;
    let t = z[u];
    let mut e = [0.0; 3];
    e[u] = 1.0;
    let x = std::array::from_fn(|axis| e[axis] - t * z[axis]);
    let length = libm::sqrt(dot(x, x));
    let x = x.map(|p| p / length);
    let y = [
        z[1] * x[2] - z[2] * x[1],
        z[2] * x[0] - z[0] * x[2],
        z[0] * x[1] - z[1] * x[0],
    ];
    [x, y, z]
}

pub(crate) fn dot(p: [f64; 3], q: [f64; 3]) -> f64 {
    (p[0] * q[0] + p[1] * q[1]) + p[2] * q[2]
}

struct Face {
    normal: usize,
    u: usize,
    v: usize,
    sign: i64,
}

impl Face {
    fn new(face: u8) -> Self {
        let normal = usize::from(face >> 1);
        Self {
            normal,
            u: (normal + 1) % 3,
            v: (normal + 2) % 3,
            sign: 1 - 2 * i64::from(face & 1),
        }
    }

    fn cube(&self, n: i64, i: i64, j: i64) -> [i64; 3] {
        let mut q = [0; 3];
        q[self.normal] = self.sign * n;
        q[self.u] = 2 * i - n;
        q[self.v] = self.sign * (2 * j - n);
        q
    }
}

fn face_id(normal: usize, sign: i64) -> u8 {
    2 * normal as u8 + u8::from(sign < 0)
}

fn from_cube(body: u8, face: u8, level: u8, n: i64, q: [i64; 3]) -> PostAddr {
    let f = Face::new(face);
    PostAddr::new(
        body,
        face,
        level,
        ((q[f.u] + n) / 2) as u32,
        ((f.sign * q[f.v] + n) / 2) as u32,
    )
}

/// The lowest-numbered face that holds the post.
pub fn owner(a: PostAddr) -> PostAddr {
    let (body, face, level, i, j) = a.parts();
    let n = 1 << level;
    let q = Face::new(face).cube(n, i64::from(i), i64::from(j));
    let axis = q.iter().position(|v| v.abs() == n).unwrap();
    from_cube(body, face_id(axis, q[axis]), level, n, q)
}

/// Take one cardinal step and keep the face the step lands on.
pub fn step(a: PostAddr, di: i32, dj: i32) -> PostAddr {
    assert!(matches!((di, dj), (-1 | 1, 0) | (0, -1 | 1)));
    let (body, face, level, i, j) = a.parts();
    let (i, j, di, dj) = (i64::from(i), i64::from(j), i64::from(di), i64::from(dj));
    let n = 1 << level;
    if (0..=n).contains(&(i + di)) && (0..=n).contains(&(j + dj)) {
        return PostAddr::new(body, face, level, (i + di) as u32, (j + dj) as u32);
    }
    let f = Face::new(face);
    let mut q = f.cube(n, i, j);
    q[f.normal] -= 2 * f.sign;
    let next = if di != 0 {
        face_id(f.u, di)
    } else {
        face_id(f.v, f.sign * dj)
    };
    from_cube(body, next, level, n, q)
}

pub(crate) fn coord(x: i64, n: i64) -> f64 {
    // At an edge, use the same exact component as the adjacent face's normal.
    match x {
        0 => -1.0,
        x if x == n => 1.0,
        _ => libm::tan(FRAC_PI_4 * ((2 * x - n) as f64 / n as f64)),
    }
}

pub(crate) fn direction(face: u8, i: i64, j: i64, n: i64) -> [f64; 3] {
    direction_uv(face, coord(i, n), coord(j, n))
}

/// Unit direction on a face from the tangents of its two grid angles.
pub fn direction_uv(face: u8, u: f64, v: f64) -> [f64; 3] {
    let f = Face::new(face);
    let r = libm::sqrt(1.0 + (u * u + v * v));
    let c = [1.0 / r, u / r, v / r];
    let s = f.sign as f64;
    let mut d = [0.0; 3];
    // Adding zero gives both holders positive zero at a shared edge's midpoint.
    d[f.normal] = s * c[0] + 0.0;
    d[f.u] = c[1] + 0.0;
    d[f.v] = s * c[2] + 0.0;
    d
}

pub(crate) fn place(direction: [f64; 3], radius_m: u32) -> [i64; 3] {
    direction.map(|d| libm::round(d * (i64::from(radius_m) * 1024) as f64) as i64)
}
