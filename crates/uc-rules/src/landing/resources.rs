//! WP-F7 §3.1–§3.2: the content resources (pads and frame apertures) of a bundle, derived at session creation from the
//! authenticated bundle and its content frames, so the pack digest identifies them.
//! - **Ordinals**: content frames in id order; within a frame's environment section its `Pad` poses in pack order
//!   (pads) and its apertures in pack order (frame apertures); pads of all frames form one list, frame apertures another.
//! - **Resource id** ([`resource_id`]): the first eight bytes, little-endian, of BLAKE3 `derive_key("UnrealCitizen
//!   content resource v1")` over `kind (1 pad, 2 aperture) ‖ u64 length ‖ environment section id ‖ u64 length ‖ pose or
//!   aperture id` (lengths little-endian). Zero and colliding ids refuse the bundle ([`check_ids`]).
//! - **A pad** ([`Pad`]): its frame, its `initial` transform (a pad on a moving aperture stands at its initial
//!   endpoint), its usability (dimensions within 1 to 2²⁵ mm, a basis that is a rotation within the ppm lattice: every
//!   Gram entry within 2 × 10⁶ ppm² of `10¹²`·I, `det > 0`, exact `i128`), its orientation `q_pad` (row F7-1: the basis
//!   as `f64`, Shepperd's method on the largest of the trace and the three diagonal entries, ties to the lower index,
//!   then F4's `Quat::normalise`), `M_pad = q_pad.matrix()` and its up axis `u_pad` (row F7-4: the third column of the
//!   homogeneous matrix, `round(10⁶ × numerator ÷ q·q)`, half away), and its volume (the client's shape,
//!   `StarCitizen.exe 4.10.201.48085 sub_145ed7870`: `|x| ≤ dₓ/2`, `|y| ≤ d_y/2`, `0 ≤ z ≤ d_z` in pad coordinates, the
//!   client's 0.01 m below the pad left out, Declared).
//!
//! Nothing in PR 1 reads them during a tick (§3.1): the lanes, the mint rule and the commands that use them are PR 2's.
use crate::content::ContentFrame;
use crate::flight::{Mat, Quat, num::div_half_away};
use crate::position::{self, Exact};
use uc_pack::{Pack, PoseKind};

/// At most this many pads per bundle (WP-F7 §15: the event bound of PR 2).
pub const PADS_MAX: usize = 65_536;
/// At most this many frame apertures per bundle (WP-F7 §15: the content part's encoding bound).
pub const FRAME_APERTURES_MAX: usize = 1 << 20;
/// A usable pad's dimensions, mm: 1 to 2²⁵ (F8's section extent).
pub const PAD_DIMENSION_MAX_MM: i64 = 1 << 25;
/// The basis tolerance: every Gram entry within this many ppm² of the identity's (`10¹²` on the diagonal, 0 off it).
pub const BASIS_TOLERANCE_PPM2: i128 = 2_000_000;
const PPM: i128 = 1_000_000;

/// A content resource's kind byte.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ResourceKind {
    Pad = 1,
    Aperture = 2,
}
/// A content resource's 64-bit identity (§3.1).
pub fn resource_id(kind: ResourceKind, environment: &str, name: &str) -> u64 {
    id_after(&prefix(kind, environment), name)
}
/// The hasher state after the kind byte and the environment section id: one per section and kind, so a long section
/// id is hashed once, not once per resource (review r3 of PR #111, finding 4).
fn prefix(kind: ResourceKind, environment: &str) -> blake3::Hasher {
    let mut h = blake3::Hasher::new_derive_key("UnrealCitizen content resource v1");
    h.update(&[kind as u8]);
    h.update(&(environment.len() as u64).to_le_bytes());
    h.update(environment.as_bytes());
    h
}
fn id_after(prefix: &blake3::Hasher, name: &str) -> u64 {
    let mut h = prefix.clone();
    h.update(&(name.len() as u64).to_le_bytes());
    h.update(name.as_bytes());
    u64::from_le_bytes(h.finalize().as_bytes()[..8].try_into().expect("eight bytes"))
}

/// A usable pad's derived rule (§3.2).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct PadRule {
    /// `q_pad` (row F7-1).
    pub orientation: Quat,
    /// `M_pad = q_pad.matrix()` (F4 row 5).
    pub matrix: Mat,
    /// `u_pad`: `M_pad`'s third column in ppm (row F7-4).
    pub up_ppm: [i64; 3],
    /// `dimensions_mm`, each 1 to 2²⁵.
    pub dimensions_mm: [i64; 3],
}
/// One pad: a `Pad` pose of an environment section bound to a content frame.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Pad {
    pub id: u64,
    /// The content frame that binds its section (pad coordinates are that frame's).
    pub frame: u32,
    /// The environment section's ordinal (its id is the bundle's, shared, never copied per pad), and the pose's index
    /// and id in it.
    pub environment: u32,
    pub pose: u32,
    pub name: String,
    /// The `initial` transform's origin, mm.
    pub origin_mm: [i32; 3],
    /// The `initial` transform's columns, ppm.
    pub axes: [[i32; 3]; 3],
    /// `Some` exactly when the pad is usable.
    pub rule: Option<PadRule>,
}
/// One frame aperture: an aperture of an environment section bound to a content frame.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct FrameAperture {
    pub id: u64,
    pub frame: u32,
    pub environment: u32,
    pub aperture: u32,
    pub name: String,
}

/// Whether a ppm basis (columns) is a rotation within the lattice tolerance: each Gram entry within
/// [`BASIS_TOLERANCE_PPM2`] of the identity's, and a positive determinant; all exact in `i128`.
pub fn is_rotation(axes: &[[i32; 3]; 3]) -> bool {
    let a = axes.map(|c| c.map(i128::from));
    let dot = |i: usize, j: usize| (0..3).map(|k| a[i][k] * a[j][k]).sum::<i128>();
    for i in 0..3 {
        for j in 0..3 {
            let want = if i == j { PPM * PPM } else { 0 };
            if (dot(i, j) - want).abs() > BASIS_TOLERANCE_PPM2 {
                return false;
            }
        }
    }
    // det of the matrix whose columns are a₀, a₁, a₂: a₀ · (a₁ × a₂).
    let cross = [
        a[1][1] * a[2][2] - a[1][2] * a[2][1],
        a[1][2] * a[2][0] - a[1][0] * a[2][2],
        a[1][0] * a[2][1] - a[1][1] * a[2][0],
    ];
    (0..3).map(|k| a[0][k] * cross[k]).sum::<i128>() > 0
}

/// Row F7-1: a usable pad's basis (ppm columns) as F4's canonical quaternion. The basis as `f64` (`aⱼ ÷ 10⁶`), then
/// Shepperd's method on the largest of `(trace, m₀₀, m₁₁, m₂₂)` (ties to the lower index, the trace first), then
/// `Quat::normalise`. `None` only for a degenerate input (never for a usable basis).
pub fn pad_quaternion(axes: &[[i32; 3]; 3]) -> Option<Quat> {
    // m[r][c]: column c is the image of basis vector c.
    let m: [[f64; 3]; 3] = std::array::from_fn(|r| std::array::from_fn(|c| f64::from(axes[c][r]) / 1e6));
    let candidates = [m[0][0] + m[1][1] + m[2][2], m[0][0], m[1][1], m[2][2]];
    let mut branch = 0;
    for (k, v) in candidates.iter().enumerate().skip(1) {
        if *v > candidates[branch] {
            branch = k;
        }
    }
    let q = match branch {
        0 => {
            let s = libm::sqrt(1.0 + candidates[0]) * 2.0;
            [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s]
        }
        1 => {
            let s = libm::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
            [0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s]
        }
        2 => {
            let s = libm::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
            [(m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s]
        }
        _ => {
            let s = libm::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
            [(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s]
        }
    };
    Quat::normalise(q)
}
/// Row F7-4: the third column of `q`'s rotation in ppm, `round(10⁶ × numerator ÷ q·q)` half away.
pub fn up_ppm(q: Quat) -> [i64; 3] {
    let n = q.numerators();
    let qq = q.norm2();
    std::array::from_fn(|r| div_half_away(PPM * n[r][2], qq) as i64)
}

impl Pad {
    /// §3.2: a pad's usability and rule from its pose.
    fn rule_of(pose: &uc_pack::Pose) -> Option<PadRule> {
        let d = pose.dimensions_mm?.map(i64::from);
        if d.iter().any(|&v| !(1..=PAD_DIMENSION_MAX_MM).contains(&v)) || !is_rotation(&pose.initial.axes) {
            return None;
        }
        let orientation = pad_quaternion(&pose.initial.axes)?;
        Some(PadRule { orientation, matrix: orientation.matrix(), up_ppm: up_ppm(orientation), dimensions_mm: d })
    }
    pub fn usable(&self) -> bool {
        self.rule.is_some()
    }
    /// The pad's origin `O` in its frame, s-units.
    pub fn origin(&self) -> Exact {
        position::from_mm(self.origin_mm.map(i64::from))
    }
    /// §3.2: whether point `p` (s-units in the pad's frame) lies in the pad's volume: carried into pad coordinates with
    /// `M_padᵀ` from `O` (F4's `rotate_t`, row 9's rounding) and compared exactly in s-units. An unusable pad has none.
    pub fn volume_contains(&self, p: Exact) -> bool {
        let Some(rule) = &self.rule else { return false };
        let Some(d) = position::sub(p, self.origin()) else { return false };
        let local = rule.matrix.rotate_t(d);
        let per_mm = position::PER_MM;
        let [dx, dy, dz] = rule.dimensions_mm.map(i128::from);
        2 * local[0].abs() <= dx * per_mm && 2 * local[1].abs() <= dy * per_mm && (0..=dz * per_mm).contains(&local[2])
    }
}

/// The bound environment sections in §3.1's order (content frames in id order): `(frame, ordinal)`.
fn bound(frames: &[ContentFrame], environments: &[(&str, &Pack)]) -> Vec<(u32, u32)> {
    let mut ordered: Vec<(u32, u32)> =
        frames.iter().filter_map(|f| f.environment.filter(|&e| (e as usize) < environments.len()).map(|e| (f.id, e))).collect();
    ordered.sort();
    ordered
}
/// The number of pads and frame apertures [`derive`] would build, counted without building them (review r3 of PR
/// #111, finding 4: the caps are checked before any table exists).
pub fn count(frames: &[ContentFrame], environments: &[(&str, &Pack)]) -> (usize, usize) {
    bound(frames, environments).into_iter().fold((0, 0), |(p, a), (_, e)| {
        let pack = environments[e as usize].1;
        (p + pack.poses.iter().filter(|x| x.kind == PoseKind::Pad).count(), a + pack.apertures.len())
    })
}
/// The content resources of a bundle's bound environment sections, in §3.1's order: content frames in id order, then
/// each section's `Pad` poses and apertures in pack order. `environments` are the bundle's environment sections
/// `(id, pack)` by ordinal. The caller checks [`count`] against the caps first.
pub fn derive(frames: &[ContentFrame], environments: &[(&str, &Pack)]) -> (Vec<Pad>, Vec<FrameAperture>) {
    let (mut pads, mut apertures) = (Vec::new(), Vec::new());
    for (frame, e) in bound(frames, environments) {
        let (section, pack) = environments[e as usize];
        let (pad_prefix, aperture_prefix) = (prefix(ResourceKind::Pad, section), prefix(ResourceKind::Aperture, section));
        for (k, pose) in pack.poses.iter().enumerate().filter(|(_, p)| p.kind == PoseKind::Pad) {
            pads.push(Pad {
                id: id_after(&pad_prefix, &pose.id),
                frame,
                environment: e,
                pose: k as u32,
                name: pose.id.clone(),
                origin_mm: pose.initial.origin,
                axes: pose.initial.axes,
                rule: Pad::rule_of(pose),
            });
        }
        for (k, a) in pack.apertures.iter().enumerate() {
            apertures.push(FrameAperture {
                id: id_after(&aperture_prefix, &a.id),
                frame,
                environment: e,
                aperture: k as u32,
                name: a.id.clone(),
            });
        }
    }
    (pads, apertures)
}

/// §3.1's admission over a table of ids: no zero id and no two resources sharing one, each refusal naming the
/// resources (`name(i)` names the i-th, formatted only for a refusal). Sorted internally; the table's order is the
/// caller's.
pub fn check_ids(ids: &[u64], name: impl Fn(usize) -> String) -> Result<(), String> {
    if let Some(i) = ids.iter().position(|&id| id == 0) {
        return Err(format!("content resource {} has the id 0 (WP-F7 §3.1)", name(i)));
    }
    let mut all: Vec<(u64, usize)> = ids.iter().copied().zip(0..).collect();
    all.sort_unstable();
    for w in all.windows(2) {
        if w[0].0 == w[1].0 {
            return Err(format!("content resources {} and {} share the id {:#018x} (WP-F7 §3.1)", name(w[0].1), name(w[1].1), w[0].0));
        }
    }
    Ok(())
}
