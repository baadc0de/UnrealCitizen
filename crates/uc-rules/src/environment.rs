//! Stage 2 of the tick: the environment's laws (WP-F5 PR 1, `docs/work-packages/WP-F5-gravity-atmosphere.md`).
//! - [`BodyRule`]: a body frame's parameters in the rules (§4.5), derived from world schema 2 and admitted at session
//!   creation (§2.4, §3.1, §3.2, §4.2's table); its spin as a function of the tick (§2.1–2.2) and its angular velocity
//!   (row F5-5).
//! - The client's body gravity law in integers (§3.2, rows F5-1 to F5-3).
//! - The crossing band (§2.5) and the rotating-link product predicate (§2.4).
//! - [`Environment`]'s canonical codec: it is `Rules::CoreInput`, derived from state and content and never logged.
//!
//! - The density law (§4.2 steps 3–5, row F5-10): `p₀ (e + (p₀ lin − e) t)` atmospheres to the top, as mg/m³, with
//!   `e = exp(−h ÷ H)` and `lin = 1 − h ÷ top`.
//!
//! The walk, the sample and the crossings that use these live in `world.rs`.
//! Client laws are cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>`; the implementation is our own.
use crate::flight::{Environment, Quat, num::div_half_away};
use crate::position::{Exact, PER_UM};
use uc_core::ruleset::{CodecError, CoreCodec};
use uc_pack::world::{Body, Extent, Grid, Model, Raw};

/// The crossing margin `h` (§2.5, **declared**): an entity leaves a body frame beyond `r + h`, 1 m.
pub const EXIT_MARGIN_UM: i64 = 1_000_000;
/// The largest body grid sphere (§2.4 admission): 2⁴⁸ µm (281,475 km).
pub const BODY_GRID_MAX_UM: i64 = 1 << 48;
/// The largest authored grid gravity component and body surface gravity (§3.1, §3.2): 2³⁰ µm/s².
pub const GRAVITY_MAX_UM_S2: i64 = 1 << 30;
/// The rotating-link product bound (§2.4): `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²`.
pub const LINK_PRODUCT_MAX: u128 = 1 << 92;
/// A link's angular-rate bound (WP-F4 §2, unchanged): `‖Ω‖ ≤ 2⁴⁰` w-units.
pub const LINK_RATE_MAX: i128 = 1 << 40;
/// w-units per revolution per millisecond of period: `ω = 2.16 × 10¹³ ÷ P_ms` w-units (one w-unit is 1/60 µdeg/s, so
/// 360° per `P` ms is `360 × 10⁶ × 60 × 1,000 ÷ P`).
const W_PER_REVOLUTION_MS: i128 = 21_600_000_000_000;
/// The spin axis a body must carry (§2.1): the manifest's `planetAxis` along the frame's own +Z, ppm.
const SPIN_AXIS: [i32; 3] = [0, 0, 1_000_000];

/// Client constants (§4.2), engine constants, not game data; each a register row.
/// Pressure at the atmosphere's top, atm (`StarCitizen.exe 4.10.201.48085 sub_142674580`).
pub const TOP_PRESSURE_ATM: f64 = 1e-4;
/// Pascals per atmosphere (`StarCitizen.exe 4.10.201.48085 sub_143e71390`).
pub const PA_PER_ATM: f64 = 101_325.0;
/// The specific gas constant, J/(kg·K) (`StarCitizen.exe 4.10.201.48085 sub_143e71390`).
pub const GAS_CONSTANT: f64 = 287.058;
/// The largest density a body's air may have (§4.2 admission, **declared**), mg/m³: what the aerodynamics take.
const DENSITY_MAX_MG: f64 = (1u64 << 40) as f64;

/// `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²`, one exact `u128` product (§2.4): what `cross_term`'s arithmetic needs. Equality is
/// admitted; a product beyond `u128` is refused.
pub fn link_product_admitted(omega_max: u128, d_max: u128) -> bool {
    omega_max.checked_mul(d_max).is_some_and(|p| p <= LINK_PRODUCT_MAX)
}

/// The largest component magnitude.
pub fn max_abs<const N: usize>(v: [i128; N]) -> u128 {
    v.iter().map(|c| c.unsigned_abs()).max().unwrap_or(0)
}

/// A body's atmosphere at admission (§4.2's table, §4.5): the template's raw pressure and temperature, the falloff
/// interpolation, and the binary64 scale height and surface density computed once (row F5-10),
/// kept as their bits so the rule stays `Eq`. The density law ([`BodyRule::density_mg`]) reads them.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Atmosphere {
    /// The surface pressure's `F32` bits, atmospheres.
    pub p0_bits: u32,
    /// The base temperature's `F32` bits, kelvin.
    pub t_base_bits: u32,
    /// `t`'s `F32` bits, within `[0, 1]`: 0 is the exponential law, 1 the linear one.
    pub falloff_bits: u32,
    /// `H` in metres, binary64 bits.
    pub scale_height_bits: u64,
    /// `ρ₀` in kg/m³, binary64 bits.
    pub surface_density_bits: u64,
}
impl Atmosphere {
    pub fn scale_height_m(&self) -> f64 {
        f64::from_bits(self.scale_height_bits)
    }
    pub fn surface_density(&self) -> f64 {
        f64::from_bits(self.surface_density_bits)
    }
}

/// A body frame's parameters in the rules (§4.5). Integer fields are in their `si` units (µm, µm/s², ms, w-units).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct BodyRule {
    /// `R`, `fPlanetTerrainRadius`.
    pub terrain_radius_um: i64,
    /// `g₀`, `fGravity` (signed: negative points inward).
    pub surface_gravity_um_s2: i64,
    pub decay_altitude_um: i64,
    /// `top = 1,000 · AtmoHeight` m.
    pub atmosphere_height_um: i64,
    /// `r₁ = min(R + decay altitude, R_out)`.
    pub r1_um: i64,
    /// `R_out = R + top`: the gravity law's and the atmosphere's outer radius.
    pub r_out_um: i64,
    /// The body grid's sphere radius.
    pub grid_radius_um: i64,
    /// The spin period; zero for a static body.
    pub period_ms: i64,
    /// `Ω` in the parent frame, w-units (row F5-5); zero for a static body.
    pub omega: [i64; 3],
    /// `None` for an airless body.
    pub atmosphere: Option<Atmosphere>,
}

/// The `f32` value of a raw `F32`, widened exactly; `None` for a decimal.
fn f32_value(raw: Option<Raw>) -> Option<f64> {
    match raw {
        Some(Raw::F32 { bits }) => Some(f64::from(f32::from_bits(bits))),
        _ => None,
    }
}
fn raw_is_zero(raw: Option<Raw>) -> bool {
    match raw {
        Some(Raw::F32 { bits }) => bits & 0x7fff_ffff == 0,
        Some(Raw::Decimal { digits, .. }) => digits == 0,
        None => false,
    }
}

impl BodyRule {
    /// Admit a body of world schema 2 on a frame with orientation `q_epoch` and grid `grid` (§2.4, §3.1, §3.2, §4.2's
    /// table). Every refusal names its rule; the caller adds the body's path.
    pub fn admit(b: &Body, grid: &Grid, q_epoch: Quat) -> Result<BodyRule, String> {
        let grid_radius_um = match grid.extent {
            Extent::Sphere { radius_um } if radius_um <= BODY_GRID_MAX_UM => radius_um,
            Extent::Sphere { .. } => return Err("its grid sphere exceeds 2⁴⁸ µm".into()),
            Extent::Box { .. } | Extent::WholeFrame => return Err("its grid is not a sphere".into()),
        };
        if b.spin_axis != SPIN_AXIS {
            return Err(format!("its spin axis {:?} is not the frame's +Z (0, 0, 10⁶)", b.spin_axis));
        }
        if b.rotation_phase_at_epoch.si != 0 {
            return Err("a nonzero stored rotation phase has no conversion".into());
        }
        let g0 = b.surface_gravity.si;
        if g0.unsigned_abs() > GRAVITY_MAX_UM_S2 as u64 {
            return Err("its surface gravity exceeds 2³⁰ µm/s²".into());
        }
        let (Some(height), Some(temperature), Some(falloff)) =
            (b.atmosphere_height, b.base_temperature, b.pressure_linear_falloff)
        else {
            return Err("a body needs world schema 2's fields".into());
        };
        let r = b.terrain_radius_um;
        let decay = b.gravity_decay_altitude.si;
        let top = height.si;
        if r <= 0 || decay < 0 {
            return Err("its terrain radius or decay altitude is out of range".into());
        }
        if top <= 0 {
            return Err("an atmosphere height of zero would end its gravity at the surface".into());
        }
        let r0 = r.checked_add(decay).ok_or("R + decay altitude overflows")?;
        let r_out = r.checked_add(top).ok_or("R + atmosphere height overflows")?;
        let r1 = r0.min(r_out);
        if r_out > BODY_GRID_MAX_UM {
            return Err("R_out exceeds 2⁴⁸ µm".into());
        }
        if r_out > grid_radius_um {
            return Err(format!("R_out {r_out} µm lies beyond its grid radius {grid_radius_um} µm"));
        }
        let period = b.rotation_period.si;
        if !(0..=1 << 53).contains(&period) {
            return Err("its period is out of range".into());
        }
        let omega = if period == 0 { [0; 3] } else { Self::omega_of(q_epoch, period)? };
        if period != 0 {
            let d_b = Self::exit_offset_bound(grid_radius_um);
            if !link_product_admitted(max_abs(omega.map(i128::from)), d_b) {
                return Err(format!("its rate and exit bound exceed 2⁹² (max |Ω| {:?}, D_b {d_b})", omega));
            }
        }
        let atmosphere = Self::atmosphere(b, height, temperature, falloff)?;
        Ok(BodyRule {
            terrain_radius_um: r,
            surface_gravity_um_s2: g0,
            decay_altitude_um: decay,
            atmosphere_height_um: top,
            r1_um: r1,
            r_out_um: r_out,
            grid_radius_um,
            period_ms: period,
            omega,
            atmosphere,
        })
    }

    /// `Ω = −(2.16 × 10¹³ ÷ P) · R_epoch e_z` in w-units, each component rounded half away once (row F5-5) from the
    /// exact rotation the stored quaternion represents (its homogeneous numerators over `q·q`). `‖Ω‖ ≤ 2⁴⁰` is
    /// required.
    fn omega_of(q_epoch: Quat, period_ms: i64) -> Result<[i64; 3], String> {
        let n = q_epoch.numerators();
        let den = i128::from(period_ms) * q_epoch.norm2();
        let omega: [i128; 3] = std::array::from_fn(|i| div_half_away(-W_PER_REVOLUTION_MS * n[i][2], den));
        let within = omega.iter().all(|c| c.abs() <= LINK_RATE_MAX)
            && omega.iter().map(|c| c * c).sum::<i128>() <= LINK_RATE_MAX * LINK_RATE_MAX;
        if !within {
            return Err(format!("its rate {omega:?} w-units exceeds 2⁴⁰"));
        }
        Ok(omega.map(|c| c as i64))
    }

    /// `D_b = 3,600 (r + h) + ⌈ε⌉ + 2⁶⁴` s-units (§2.4): the max-norm bound of an exit's offset, an admission quantity
    /// only. `ε = 3 · 2⁻³¹ · 3,600 (r + h) + √3/2` is F4's one-way reframe bound at the band's edge, and `⌈ε⌉` is the
    /// ceiling of that whole expression, decided exactly (code review r3): with `a = 3 · 3,600 (r + h) = q · 2³¹ + m`,
    /// `ε` lies in `(q, q + 2)`, and it is at most `q + 1` exactly when `m ÷ 2³¹ + √3/2 ≤ 1`, that is when
    /// `(2³¹ − m)² ≥ 3 · 2⁶⁰` (equality cannot occur: √3 is irrational).
    ///
    /// The stored-rotation bound is the sound one here (code review r4): an exit's offset is computed by the rules'
    /// own reframe through the link's stored q(t) and its quantised matrix, so only that arithmetic's error enters
    /// `D_b`. How far q(t) lies from the analytic spin (2⁻²⁸ rad, §2.4) changes where the body is, not the offset the
    /// reframe computes from the entity's stored position.
    pub fn exit_offset_bound(grid_radius_um: i64) -> u128 {
        let edge = 3_600u128 * (grid_radius_um as u128 + EXIT_MARGIN_UM as u128);
        let a = 3 * edge;
        let (q, m) = (a >> 31, a & ((1 << 31) - 1));
        let eps = if ((1u128 << 31) - m).pow(2) >= 3 << 60 { q + 1 } else { q + 2 };
        edge + eps + (1u128 << 64)
    }

    /// §4.2's admission table: an airless body (surface pressure raw exactly zero), or an atmosphere on `Atmospheres`
    /// `F32` within `10⁻⁴ < p₀ ≤ 1,000` atm, `Kelvin` `F32` within `1 ≤ T ≤ 10,000` K, a decimal height, and `t` within
    /// `[0, 1]`; then `H` and `ρ₀` in binary64, in the brief's order (row F5-10), finite and positive. The density is
    /// greatest at the datum, `ρ₀ (1 + (p₀ − 1) t)`, and stays below [`DENSITY_MAX_MG`].
    fn atmosphere(
        b: &Body,
        height: uc_pack::world::Interpreted,
        temperature: uc_pack::world::Interpreted,
        falloff: uc_pack::world::Interpreted,
    ) -> Result<Option<Atmosphere>, String> {
        if raw_is_zero(b.surface_pressure.raw) {
            return Ok(None);
        }
        let p0 = match (b.surface_pressure.model, b.surface_pressure.raw) {
            (Model::Atmospheres, Some(Raw::F32 { bits })) => (bits, f32_value(Some(Raw::F32 { bits })).unwrap()),
            _ => return Err("an atmosphere's surface pressure must be Atmospheres on an f32".into()),
        };
        if !(p0.1 > TOP_PRESSURE_ATM && p0.1 <= 1_000.0) {
            return Err(format!("its surface pressure {} atm is outside (10⁻⁴, 1,000]", p0.1));
        }
        let t_base = match (temperature.model, temperature.raw) {
            (Model::Kelvin, Some(Raw::F32 { bits })) => (bits, f32_value(Some(Raw::F32 { bits })).unwrap()),
            _ => return Err("its base temperature must be Kelvin on an f32".into()),
        };
        if !(1.0..=10_000.0).contains(&t_base.1) {
            return Err(format!("its base temperature {} K is outside [1, 10,000]", t_base.1));
        }
        if !matches!((height.model, height.raw), (Model::Kilometres, Some(Raw::Decimal { .. }))) {
            return Err("its atmosphere height must be Kilometres on a decimal".into());
        }
        let t = match (falloff.model, falloff.raw) {
            (Model::Fraction, Some(Raw::F32 { bits })) => (bits, f32_value(Some(Raw::F32 { bits })).unwrap()),
            _ => return Err("its pressure falloff must be a Fraction on an f32".into()),
        };
        if !(0.0..=1.0).contains(&t.1) {
            return Err(format!("its PressureLinearFalloffInterpolation {} is outside [0, 1]", t.1));
        }
        // Row F5-10, once per body: top in metres, H = top ÷ ln(p₀ ÷ 10⁻⁴), ρ₀ = (p₀ × 101,325) ÷ (287.058 × T).
        let top_m = height.si as f64 / 1_000_000.0;
        let h = top_m / libm::log(p0.1 / TOP_PRESSURE_ATM);
        let rho0 = (p0.1 * PA_PER_ATM) / (GAS_CONSTANT * t_base.1);
        if !(h.is_finite() && h > 0.0 && rho0.is_finite() && rho0 > 0.0) {
            return Err("its scale height or surface density is not finite and positive".into());
        }
        if rho0 * (1.0 + (p0.1 - 1.0) * t.1) * 1_000_000.0 > DENSITY_MAX_MG {
            return Err("its density at the datum exceeds 2⁴⁰ mg/m³".into());
        }
        Ok(Some(Atmosphere {
            p0_bits: p0.0,
            t_base_bits: t_base.0,
            falloff_bits: t.0,
            scale_height_bits: h.to_bits(),
            surface_density_bits: rho0.to_bits(),
        }))
    }

    /// The frame's orientation in its parent for the state labelled `tick` (§2.1): `q(t) = q_epoch ⊗ spin(+Z, −θ(t))`,
    /// `θ = 2π n ÷ D` with `D = 60 P` and `n = 1,000 t mod D` exact in `u128`. In binary64: `h = (π × n) ÷ D`, the
    /// components `(0, 0, −sin h, cos h)` by `libm`, F4's normalisation (row 8), then the composition with `q_epoch`.
    /// A static body (period zero) keeps `q_epoch`.
    pub fn orientation(&self, q_epoch: Quat, tick: u64) -> Quat {
        if self.period_ms == 0 {
            return q_epoch;
        }
        q_epoch.compose(spin(self.period_ms, tick))
    }

    /// The gravity of the client's law at `s` (s-units, body frame), in the body frame, µm/s² (§3.2's integer form,
    /// rows F5-1 to F5-3). The caller guarantees `s` lies inside the body grid's sphere (each `|sᵢ| ≤ 3,600 · 2⁴⁸`).
    /// Beyond `R_out` the law is zero.
    pub fn gravity(&self, s: Exact) -> [i64; 3] {
        let sq: i128 = s.iter().map(|c| c * c).sum();
        let r_out = 3_600 * i128::from(self.r_out_um);
        if sq > r_out * r_out {
            return [0; 3];
        }
        let rho = (sq as u128).isqrt() as i128; // F5-1
        let r1 = 3_600 * i128::from(self.r1_um);
        let g0 = i128::from(self.surface_gravity_um_s2);
        let g = if sq <= r1 * r1 {
            g0
        } else {
            // F5-2: the exact radius rounded once (half up), clamped into the falloff.
            let r_hat = (rho + 1_800) / 3_600;
            let (lo, hi) = (i128::from(self.r1_um), i128::from(self.r_out_um));
            let rc = r_hat.clamp(lo, hi);
            div_half_away(g0 * (hi - rc) * (hi - rc), (hi - lo) * (hi - lo)) // F5-3
        };
        if rho == 0 {
            return [0; 3];
        }
        s.map(|c| div_half_away(g * c, rho) as i64)
    }

    /// Whether `s` (body frame) lies beyond the exit band, `|s| > r + h`, decided exactly (§2.5): per axis first, then
    /// in `i128` squares (each `|sᵢ| ≤ b < 2⁶⁰` there).
    pub fn beyond_exit_band(&self, s: Exact) -> bool {
        let b = 3_600 * (i128::from(self.grid_radius_um) + i128::from(EXIT_MARGIN_UM));
        s.iter().any(|c| c.abs() > b) || s.iter().map(|c| c * c).sum::<i128>() > b * b
    }

    /// Whether `s` lies outside the atmosphere's sphere of radius `R_out` (§4.2 steps 1–2): per axis before any
    /// squaring, then the squares.
    pub fn beyond_atmosphere(&self, s: Exact) -> bool {
        let b = 3_600 * i128::from(self.r_out_um);
        s.iter().any(|c| c.abs() > b) || s.iter().map(|c| c * c).sum::<i128>() > b * b
    }

    /// The air's density at `s` (s-units, body frame), mg/m³ (§4.2 steps 3–5, row F5-10), for a position the caller
    /// found inside the atmosphere's sphere ([`Self::beyond_atmosphere`] false) of a body with an atmosphere:
    /// - the radius from the exact s-unit norm, rounded once to µm (rows F5-1, F5-2) and capped at `R_out`;
    /// - the altitude `h = max(0, r̂ − R)` in integer µm (the client's offset declared 0);
    /// - in binary64, `h_m = h ÷ 10⁶`, `e = exp(−(h_m ÷ H))`, `lin = max(0, 1 − h_m ÷ top)`, the client's factor
    ///   `f = e + (p₀ × lin − e) × t` (`StarCitizen.exe 5.0.205.51942 sub_1429d0900`) and `ρ = (ρ₀ × f) × 10⁶`, rounded half away
    ///   once. With `t` = 0 the factor is `e`, bit for bit. (The client's own form: with `t` > 0 the pressure at the
    ///   datum is `p₀ (1 + (p₀ − 1) t)`, not `p₀`.)
    ///
    /// Both laws fall with altitude, so it is greatest at the datum, below 2⁴⁰ by admission. Zero for an airless body.
    pub fn density_mg(&self, s: Exact) -> i64 {
        let Some(air) = self.atmosphere else { return 0 };
        let sq: i128 = s.iter().map(|c| c * c).sum();
        let r_hat = (((sq as u128).isqrt() as i128 + 1_800) / 3_600).min(i128::from(self.r_out_um));
        let h_um = (r_hat - i128::from(self.terrain_radius_um)).max(0) as i64;
        let h_m = h_um as f64 / 1_000_000.0;
        let e = libm::exp(-(h_m / air.scale_height_m()));
        let lin = (1.0 - h_m / (self.atmosphere_height_um as f64 / 1_000_000.0)).max(0.0);
        let (p0, t) = (f64::from(f32::from_bits(air.p0_bits)), f64::from(f32::from_bits(air.falloff_bits)));
        let factor = e + (p0 * lin - e) * t;
        libm::round((air.surface_density() * factor) * 1_000_000.0) as i64
    }

    /// The grid sphere's radius in s-units.
    pub fn grid_radius(&self) -> i128 {
        i128::from(self.grid_radius_um) * PER_UM
    }
}

/// `spin(+Z, −θ)` for the state labelled `tick` of a body of period `period_ms` (> 0), F4's canonical quaternion.
pub fn spin(period_ms: i64, tick: u64) -> Quat {
    let d = 60 * u128::try_from(period_ms).expect("a positive period");
    let n = (1_000 * u128::from(tick)) % d;
    let h = (core::f64::consts::PI * n as f64) / d as f64;
    Quat::normalise([0.0, 0.0, -libm::sin(h), libm::cos(h)]).expect("a unit spin quaternion")
}

impl CoreCodec for Environment {
    /// Gravity, the atmosphere flag, density and wind, little-endian; derived from state and content, never logged.
    fn encode(&self, out: &mut Vec<u8>) {
        for g in self.gravity {
            out.extend(g.to_le_bytes());
        }
        out.push(u8::from(self.in_atmosphere));
        out.extend(self.density.to_le_bytes());
        for w in self.wind {
            out.extend(w.to_le_bytes());
        }
    }
    fn decode(bytes: &[u8]) -> Result<Self, CodecError> {
        if bytes.len() != 24 + 1 + 8 + 24 {
            return Err(CodecError("environment sample length"));
        }
        let word = |at: usize| i64::from_le_bytes(bytes[at..at + 8].try_into().unwrap());
        let in_atmosphere = match bytes[24] {
            0 => false,
            1 => true,
            _ => return Err(CodecError("environment flag")),
        };
        Ok(Environment {
            gravity: [word(0), word(8), word(16)],
            in_atmosphere,
            density: word(25),
            wind: [word(33), word(41), word(49)],
        })
    }
}

#[cfg(test)]
#[path = "environment_tests.rs"]
mod tests;
