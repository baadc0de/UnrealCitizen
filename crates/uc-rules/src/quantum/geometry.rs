//! The route's exact geometry (WP-F6 §5.2, §6.1, §6.2): the radius and range predicates in 256 bits, the arrival point
//! by the shifted construction, the route length by the shifted root, the path obstruction predicate on micrometre
//! points, and the calibration's angle and requirement. Positions are s-units (1/3,600 µm) as `i128` per axis.
use crate::flight::num::{U256, div_half_away};
use crate::position::{Exact, PER_UM};

/// `bitlen(|x|)` of the largest component.
fn bitlen_max(v: &Exact) -> u32 {
    v.iter().map(|c| 128 - c.unsigned_abs().leading_zeros()).max().unwrap_or(0)
}

/// `Σ dᵢ²` exactly (each `|dᵢ| < 2¹²⁷`).
pub fn sq_norm(d: &Exact) -> U256 {
    d.iter().fold(U256::ZERO, |s, c| s.add(U256::square(c.unsigned_abs())))
}

/// Refusal 10's predicate (§6.1): the ship lies within the arrival radius, `Σ dᵢ² ≤ R²` with `R = 3,600 r`.
pub fn within_radius(d: &Exact, radius_um: i64) -> bool {
    let r = (i128::from(radius_um) * PER_UM) as u128;
    sq_norm(d) <= U256::square(r)
}

/// A drive's range in s-units squared (§6.1, §9): `⌊(n · 2^e)²⌋` with `n = m × 3,600,000,000` from the `f32` bits
/// `m · 2^e`; `None` (unbounded) when `n · 2^e ≥ 2⁸⁷`.
pub fn range2_s(bits: u32) -> Option<U256> {
    let exp = (bits >> 23) & 0xff;
    let frac = bits & 0x7f_ffff;
    let (m, e) = if exp == 0 { (frac, -149i32) } else { (frac | 0x80_0000, exp as i32 - 150) };
    let n = u128::from(m) * 3_600_000_000;
    let nbits = 128 - n.leading_zeros() as i32;
    if n == 0 {
        return Some(U256::ZERO);
    }
    if nbits + e >= 88 {
        return None;
    }
    let sq = U256::square(n);
    Some(if e >= 0 { sq.shl((2 * e) as u32) } else { sq.shr((-2 * e) as u32) })
}

/// Refusal 21's predicate: `Σ dᵢ² > range2_s` (never for an unbounded drive).
pub fn beyond_range(d: &Exact, range2: Option<U256>) -> bool {
    range2.is_some_and(|r| sq_norm(d) > r)
}

/// The arrival point `A` (§6.1, row F6-6): `σ = max(0, bitlen(max |dᵢ|) − 62)`, `d′ = d >> σ`, `ρ = ⌊√Σ d′ᵢ²⌋`,
/// `Aᵢ = Mᵢ + round_half_away(R d′ᵢ ÷ ρ)`. `d = S − M` with `|d| > R ≥ 3,600` (refusal 10 has passed), so `ρ ≥ 1`.
pub fn arrival_point(marker: Exact, d: Exact, radius_um: i64) -> Exact {
    let r = i128::from(radius_um) * PER_UM;
    let sigma = bitlen_max(&d).saturating_sub(62);
    let dp = d.map(|c| c >> sigma);
    let rho = dp.iter().map(|c| c.unsigned_abs() * c.unsigned_abs()).sum::<u128>().isqrt() as i128;
    std::array::from_fn(|i| marker[i] + div_half_away(r * dp[i], rho))
}

/// The route length `L = ⌊√Σ (Δᵢ >> τ)²⌋ · 2^τ`, `τ = max(0, bitlen(max |Δᵢ|) − 62)` (§6.1).
pub fn route_length(delta: &Exact) -> i128 {
    let tau = bitlen_max(delta).saturating_sub(62);
    let s: u128 = delta.iter().map(|c| (c >> tau).unsigned_abs().pow(2)).sum();
    (s.isqrt() as i128) << tau
}

/// A position rounded half away to whole micrometres (§6.2's predicate points).
pub fn to_um(p: &Exact) -> [i128; 3] {
    p.map(|c| div_half_away(c, PER_UM))
}

/// The squared distance between two µm points (each difference at most 2⁶² by §9's cap, so in `i128`).
fn dist2(a: &[i128; 3], b: &[i128; 3]) -> i128 {
    (0..3).map(|i| (a[i] - b[i]) * (a[i] - b[i])).sum()
}

/// Whether a sphere about `c` (µm) of radius `r` (µm) is relevant to the segment `[s, a]` (§9, review r15 and r17): not
/// discarded by the distance from its centre to the segment's bounding box (per axis first, then `Σ gᵢ² > r²`).
pub fn relevant(s: &[i128; 3], a: &[i128; 3], c: &[i128; 3], r: i128) -> bool {
    let g: [i128; 3] = std::array::from_fn(|i| 0.max(s[i].min(a[i]) - c[i]).max(c[i] - s[i].max(a[i])));
    if g.iter().any(|&x| x > r) {
        return false;
    }
    g.iter().map(|x| (x * x) as u128).sum::<u128>() <= (r * r) as u128
}

/// Whether the µm point `p` lies strictly inside the sphere `(c, r)`.
pub fn strictly_inside(p: &[i128; 3], c: &[i128; 3], r: i128) -> bool {
    dist2(p, c) < r * r
}

/// §6.2's path test for one relevant sphere on µm points: refused when the closed segment `[s, a]` comes strictly
/// closer than `r` to `c`, skipped when `s` lies inside the sphere; and the endpoint test, never skipped.
pub fn obstructs(s: &[i128; 3], a: &[i128; 3], c: &[i128; 3], r: i128) -> bool {
    if strictly_inside(a, c, r) {
        return true;
    }
    if strictly_inside(s, c, r) {
        return false;
    }
    let w: [i128; 3] = std::array::from_fn(|i| c[i] - s[i]);
    let d: [i128; 3] = std::array::from_fn(|i| a[i] - s[i]);
    let wd: i128 = (0..3).map(|i| w[i] * d[i]).sum();
    let dd: i128 = (0..3).map(|i| d[i] * d[i]).sum();
    if wd <= 0 {
        return dist2(c, s) < r * r;
    }
    if wd >= dd {
        return dist2(c, a) < r * r;
    }
    let ww: i128 = (0..3).map(|i| w[i] * w[i]).sum();
    // |w|²|d|² − (w·d)² < r²|d|², in 256 bits (each square below 2¹²⁶).
    let lhs = U256::mul(ww as u128, dd as u128);
    let wd2 = U256::square(wd.unsigned_abs());
    let rhs = U256::mul((r * r) as u128, dd as u128).add(wd2);
    lhs < rhs
}

/// The angle sample (§5.2): `cos_ppm` and the floor root `ρ` and shift `σ_w` of `w = M − p_F`, with `f` the forward
/// axis (body +X: the first column of the quantised matrix) in the route frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Aim {
    pub cos_ppm: i32,
    pub rho: u128,
    pub sigma: u32,
}
pub fn aim(f: [i64; 3], w: &Exact) -> Aim {
    let sigma = bitlen_max(w).saturating_sub(60);
    let wp = w.map(|c| c >> sigma);
    let rho = wp.iter().map(|c| c.unsigned_abs() * c.unsigned_abs()).sum::<u128>().isqrt();
    if rho == 0 {
        return Aim { cos_ppm: 0, rho, sigma };
    }
    let dot: i128 = (0..3).map(|i| i128::from(f[i]) * wp[i]).sum();
    let c = div_half_away(1_000_000 * dot, (1i128 << 30) * rho as i128).clamp(-1_000_000, 1_000_000);
    Aim { cos_ppm: c as i32, rho, sigma }
}

/// The requirement (§5.2, row F6-13): `distance_m = (ρ · 2^σ_w) ÷ 3,600,000,000.0`, `ratio = clamp(distance_m ÷ range,
/// 0, 1)` with the range the `f32` widened, then `min_ppm + round_half_away((max_ppm − min_ppm) × ratio)`, the sum in
/// integers after the rounding.
pub fn requirement(aim: &Aim, jump_range_bits: u32, min_ppm: i64, max_ppm: i64) -> u64 {
    let distance_m = ((aim.rho << aim.sigma) as f64) / 3_600_000_000.0;
    let range = f64::from(f32::from_bits(jump_range_bits));
    let ratio = (distance_m / range).max(0.0).min(1.0);
    let inc = libm::round(((max_ppm - min_ppm) as f64) * ratio) as i64;
    (min_ppm + inc) as u64
}
