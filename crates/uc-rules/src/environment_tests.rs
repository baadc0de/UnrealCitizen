//! WP-F5 PR 1 unit tests of the laws in `environment.rs` (§8 "Spin", "The client's law", "Combined boundary bound"):
//! the spin's sense, period and quarter turn, the body law's integer form against an exact rational oracle, the thin
//! shell, the exit band's exact comparison, the product predicate, the shortest admitted period, and the codec.
use super::*;
use crate::placement;

const KM: i64 = 1_000_000_000;

/// Hurston's law: R = 1,000 km, 10 km decay, 80 km atmosphere, −9.81 m/s², a 2,000 km grid.
fn hurston() -> BodyRule {
    BodyRule {
        terrain_radius_um: 1_000 * KM,
        surface_gravity_um_s2: -9_810_000,
        decay_altitude_um: 10 * KM,
        atmosphere_height_um: 80 * KM,
        r1_um: 1_010 * KM,
        r_out_um: 1_080 * KM,
        grid_radius_um: 2_000 * KM,
        period_ms: 8_928_000,
        omega: [0, 0, -2_419_355],
        atmosphere: None,
    }
}
fn s(um: i64) -> i128 {
    i128::from(um) * 3_600
}

// ---- Spin (§2.1–2.2) ----

#[test]
fn the_spin_is_the_clients_rotation_reflected() {
    // F3's map of a Cry quaternion (w, x, y, z) to the pack's (x, y, z, w) is [−y, −x, −z, w]: the client's
    // right-handed (cos h, 0, 0, sin h) about Cry +Z becomes spin(+Z, −θ), (0, 0, −sin h, cos h).
    for tick in [1, 1_000, 133_920, 267_840, 400_000, 535_679] {
        let d = 60.0 * 8_928_000.0;
        let h = (core::f64::consts::PI * ((1_000 * tick) as f64 % d)) / d;
        let cry = format!("{},{},{},{}", libm::cos(h), 0.0, 0.0, libm::sin(h));
        assert_eq!(placement::orientation(&cry).unwrap(), spin(8_928_000, tick), "tick {tick}");
    }
    // The reflection identity K R_a(θ) K⁻¹ = R_{Ka}(−θ) for K the swap of x and y (det −1), on spread axes and angles.
    let rot = |a: [f64; 3], t: f64| -> [[f64; 3]; 3] {
        let n = (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]).sqrt();
        let [x, y, z] = a.map(|c| c / n);
        let (c, s) = (t.cos(), t.sin());
        let k = 1.0 - c;
        [
            [c + x * x * k, x * y * k - z * s, x * z * k + y * s],
            [y * x * k + z * s, c + y * y * k, y * z * k - x * s],
            [z * x * k - y * s, z * y * k + x * s, c + z * z * k],
        ]
    };
    let mut seed = 0x0f5_5eed_u64;
    let mut next = || {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        (seed >> 11) as f64 / (1u64 << 53) as f64 - 0.5
    };
    for _ in 0..200 {
        let a = [next(), next(), next()];
        let t = next() * 6.0;
        let r = rot(a, t);
        // K R K⁻¹: swap rows 0 and 1, then columns 0 and 1.
        let p = [1, 0, 2];
        let krk: [[f64; 3]; 3] = std::array::from_fn(|i| std::array::from_fn(|j| r[p[i]][p[j]]));
        let want = rot([a[1], a[0], a[2]], -t);
        for i in 0..3 {
            for j in 0..3 {
                assert!((krk[i][j] - want[i][j]).abs() < 1e-12, "{a:?} {t}");
            }
        }
    }
}

#[test]
fn the_spin_repeats_exactly_and_turns_minus_90_degrees_in_a_quarter() {
    let p = 8_928_000;
    assert_eq!(spin(p, 0), Quat::IDENTITY);
    let mut seed = 0xabcdef_u64;
    for _ in 0..200 {
        seed = seed.wrapping_mul(6_364_136_223_846_793_005).wrapping_add(1);
        let t = seed >> 24;
        assert_eq!(spin(p, t + 535_680), spin(p, t), "tick {t}");
    }
    // The moon's 19,836,001 ms: D ÷ gcd(1,000, D) = 59,508,003 ticks.
    for t in [0, 1, 12_345_678] {
        assert_eq!(spin(19_836_001, t + 59_508_003), spin(19_836_001, t));
    }
    // A quarter revolution turns +X to −Y (−90° about pack +Z) and keeps +Z.
    let m = spin(p, 133_920).matrix();
    assert_eq!(m.rotate([1 << 40, 0, 0]), [0, -(1 << 40), 0]);
    assert_eq!(m.rotate([0, 0, 1 << 40]), [0, 0, 1 << 40]);
    // A static body keeps its epoch.
    let b = BodyRule { period_ms: 0, omega: [0; 3], ..hurston() };
    let q = Quat([0, 0, 1 << 29, 929_887_697]);
    assert_eq!(b.orientation(q, 99), q);
}

#[test]
fn the_rate_is_rounded_once_from_the_epochs_z_column() {
    // Hurston: 2.16 × 10¹³ ÷ 8,928,000 = 2,419,354.8…: (0, 0, −2,419,355).
    assert_eq!(BodyRule::omega_of(Quat::IDENTITY, 8_928_000).unwrap(), [0, 0, -2_419_355]);
    // An epoch turned 90° about X carries the axis to −Y: Ω = (0, +2,419,355, 0).
    let h = core::f64::consts::FRAC_PI_4;
    let q = Quat::normalise([libm::sin(h), 0.0, 0.0, libm::cos(h)]).unwrap();
    let o = BodyRule::omega_of(q, 8_928_000).unwrap();
    assert_eq!((o[0], o[2]), (0, 0));
    assert!((o[1] - 2_419_355).abs() <= 1, "{o:?}");
    // A period below about 19.6 ms exceeds 2⁴⁰ w-units.
    assert!(BodyRule::omega_of(Quat::IDENTITY, 19).is_err());
    assert!(BodyRule::omega_of(Quat::IDENTITY, 20).is_ok());
}

// ---- The body law (§3.2, rows F5-1 to F5-3) ----

/// The continuous law's magnitude at radius `r` µm, in binary64 (the accuracy budget's reference, not the lattice's).
fn oracle(b: &BodyRule, r_num: i128, r_den: i128) -> f64 {
    let g0 = b.surface_gravity_um_s2 as f64;
    let r = r_num as f64 / r_den as f64;
    let (r1, ro) = (b.r1_um as f64, b.r_out_um as f64);
    if r <= r1 {
        g0
    } else if r <= ro {
        g0 * ((ro - r) / (ro - r1)).powi(2)
    } else {
        0.0
    }
}

#[test]
fn the_law_tracks_the_continuous_law_within_its_budget() {
    let b = hurston();
    let budget = |b: &BodyRule| {
        (b.surface_gravity_um_s2.unsigned_abs() as f64) * (1.0 + 2.0 / 3_600.0) / ((b.r_out_um - b.r1_um) as f64) + 1.0
    };
    // On the axes the radius is exact: r₁ and one µm either side, R_out and one µm either side, the quantum arrival
    // radius (1,050 km: 9.81 × (30/70)²) and Lorville's pivot (866 m up: full gravity).
    for r in [
        b.r1_um - 1,
        b.r1_um,
        b.r1_um + 1,
        b.r_out_um - 1,
        b.r_out_um,
        b.r_out_um + 1,
        1_050 * KM,
        1_000 * KM + 866_000_000,
    ] {
        for axis in 0..3 {
            for sign in [1i128, -1] {
                let mut p = [0i128; 3];
                p[axis] = sign * s(r);
                let g = b.gravity(p);
                let want = oracle(&b, i128::from(r), 1);
                // Radial and exact on the axes: only the axis component, and the integer magnitude.
                for k in 0..3 {
                    if k != axis {
                        assert_eq!(g[k], 0, "r {r} axis {axis}");
                    }
                }
                let along = g[axis] as f64 * sign as f64;
                assert!((along - want).abs() <= budget(&b), "r {r}: {along} vs {want}");
            }
        }
    }
    assert_eq!(b.gravity([s(1_000 * KM + 866_000_000), 0, 0]), [-9_810_000, 0, 0]);
    assert_eq!(b.gravity([s(b.r1_um), 0, 0]), [-9_810_000, 0, 0]);
    assert_eq!(b.gravity([s(b.r_out_um), 0, 0]), [0, 0, 0]);
    assert_eq!(b.gravity([s(b.r_out_um) + 1, 0, 0]), [0, 0, 0]);
    assert_eq!(b.gravity([0, 0, s(1_050 * KM)]), [0, 0, -1_801_837]);
    // Off the axes: the magnitude and direction against the exact vector g(|p|) p ÷ |p|.
    for p in [[s(700 * KM), s(800 * KM), s(100 * KM)], [s(-600 * KM) + 7, s(400 * KM) - 3, s(-650 * KM) + 1]] {
        let n2: f64 = p.iter().map(|&c| (c as f64) * (c as f64)).sum();
        let r = n2.sqrt() / 3_600.0;
        let want = oracle(&b, (r * 1e6) as i128, 1_000_000);
        let g = b.gravity(p);
        // One norm (code review r11): the magnitude's budget along the radial, plus each component's direction rounding
        // (|g| ÷ ρ + ½, §3.2) across three components.
        let rho = n2.sqrt();
        let err = (0..3).map(|k| (g[k] as f64 - want * p[k] as f64 / rho).powi(2)).sum::<f64>().sqrt();
        let bound = budget(&b) + 3f64.sqrt() * (want.abs() / rho + 0.5);
        assert!(err <= bound, "{p:?}: {g:?} vs {want}: {err} > {bound}");
    }
}

#[test]
fn the_law_is_continuous_constant_beyond_decay_and_signed() {
    let b = hurston();
    // Continuity at r₁ in the integers: the falloff's first micrometre, and a point whose rounded radius is r₁.
    assert_eq!(b.gravity([s(b.r1_um) + 1, 0, 0]), [-9_810_000, 0, 0]);
    assert_eq!(b.gravity([s(b.r1_um + 1), 0, 0]), [-9_810_000, 0, 0]);
    // r₀ ≥ R_out: a constant law to R_out, zero beyond.
    let c = BodyRule { r1_um: 1_080 * KM, ..hurston() };
    assert_eq!(c.gravity([s(1_079_999_999_999), 0, 0]), [-9_810_000, 0, 0]);
    assert_eq!(c.gravity([s(1_080 * KM), 0, 0]), [-9_810_000, 0, 0]);
    assert_eq!(c.gravity([s(1_080 * KM) + 1, 0, 0]), [0, 0, 0]);
    // A positive fGravity points outward; the centre is zero.
    let up = BodyRule { surface_gravity_um_s2: 9_810_000, ..hurston() };
    assert_eq!(up.gravity([0, s(1_000 * KM), 0]), [0, 9_810_000, 0]);
    assert_eq!(b.gravity([0; 3]), [0; 3]);
}

#[test]
fn the_thin_shell_and_the_small_radius_budget() {
    // r₁ = 4 µm, R_out = 5 µm, at (3.4, 2.4, 0) µm: S = 224,467,200, ρ = 14,982, r̂ = 4 = r_c: exactly g₀.
    let g0 = -1_000_000;
    let b = BodyRule { surface_gravity_um_s2: g0, r1_um: 4, r_out_um: 5, terrain_radius_um: 1, ..hurston() };
    let p = [12_240, 8_640, 0];
    let sq: i128 = p.iter().map(|c| c * c).sum();
    assert_eq!((sq, (sq as u128).isqrt()), (224_467_200, 14_982));
    let g = b.gravity(p);
    // The magnitude used is g₀ (not the 4 g₀ that rounding the components to µm first gave): each component is
    // round(g₀ sᵢ ÷ ρ).
    assert_eq!(g, [-816_980, -576_692, 0]);
    let mag = ((g[0] * g[0] + g[1] * g[1]) as f64).sqrt();
    // Within the budget |g₀|(1 + 2/3,600) ÷ (R_out − r₁) + ½ of the exact 0.703 g₀.
    let exact = 1e6 * (5.0 - (sq as f64).sqrt() / 3_600.0).powi(2);
    assert!((mag - exact).abs() <= 1e6 * (1.0 + 2.0 / 3_600.0) + 0.5, "{mag} vs {exact}");
    // The direction against the exact unit vector, within |g| ÷ ρ + ½ per component.
    let n = (sq as f64).sqrt();
    for k in 0..2 {
        assert!((g[k] as f64 - g0 as f64 * p[k] as f64 / n).abs() <= 1e6 / 14_982.0 + 0.5);
    }
    // g = 15 at (19, 11, 0) s-units: ρ = 21, x = round(15 · 19 ÷ 21) = 14 against the exact 12.98.
    let small = BodyRule { surface_gravity_um_s2: 15, ..hurston() };
    let g = small.gravity([19, 11, 0]);
    assert_eq!(g[0], 14);
    assert!((14.0 - 15.0 * 19.0 / (19f64 * 19.0 + 121.0).sqrt()).abs() <= 15.0 / 21.0 + 0.5);
}

// ---- The exit band, the predicate and D_b (§2.4–2.5) ----

#[test]
fn the_exit_band_is_decided_exactly() {
    let b = hurston();
    let edge = 3_600 * (i128::from(b.grid_radius_um) + i128::from(EXIT_MARGIN_UM));
    assert!(!b.beyond_exit_band([edge, 0, 0]));
    assert!(b.beyond_exit_band([edge + 1, 0, 0]));
    assert!(!b.beyond_exit_band([0, 0, -edge]));
    // Off the axis: a Pythagorean point exactly on the band's sphere, then one s-unit outward.
    let (x, y) = (edge / 5 * 3, edge / 5 * 4);
    assert_eq!(edge % 5, 0);
    assert!(!b.beyond_exit_band([x, y, 0]));
    assert!(b.beyond_exit_band([x, y + 1, 0]));
    // Far out: decided per axis, no squaring.
    assert!(b.beyond_exit_band([1 << 64, 0, 0]));
    assert!(b.beyond_exit_band([crate::position::MAX; 3]));
    assert!(b.beyond_exit_band([i128::MAX, i128::MIN + 1, 0]));
}

#[test]
fn the_product_predicate_admits_exactly_two_to_the_92() {
    assert!(link_product_admitted(1 << 40, 1 << 52));
    assert!(link_product_admitted(1, 1 << 92));
    assert!(!link_product_admitted(1, (1 << 92) + 1));
    assert!(!link_product_admitted(1 << 40, (1 << 52) + 1));
    assert!(!link_product_admitted(u128::MAX, 2));
    // Every link F4 admitted (‖Ω‖ ≤ 2⁴⁰, ‖d‖ ≤ 2⁵²) has max-norms within the product.
    assert!(link_product_admitted(1 << 40, 1 << 52));
}

#[test]
fn the_shortest_admitted_period_is_found_by_its_rounded_rate() {
    // For an admitted spinning radius 2⁶⁴ < D_b < 2⁶⁵, so no integer rate makes the product exactly 2⁹².
    for r in [1, 2_000 * KM, BODY_GRID_MAX_UM] {
        let d = BodyRule::exit_offset_bound(r);
        assert!(d > 1 << 64 && d < 1 << 65, "{r}: {d}");
    }
    let d = BodyRule::exit_offset_bound(2_000 * KM);
    let rate = |p: i64| BodyRule::omega_of(Quat::IDENTITY, p).map(|o| o[2].unsigned_abs() as u128);
    let ok = |p: i64| rate(p).is_ok_and(|w| link_product_admitted(w, d));
    // P*: the shortest whole-millisecond period whose rounded rate passes; its rate is at most ⌊2⁹² ÷ D_b⌋.
    let star = (20..i64::MAX).find(|&p| ok(p)).unwrap();
    assert!(ok(star) && !ok(star - 1));
    assert!(rate(star).unwrap() <= LINK_PRODUCT_MAX / d);
    println!("UCRULES_F5_PSTAR grid_um={} D_b={d} P*={star} ms", 2_000 * KM);
}

#[test]
fn the_sample_codec_round_trips() {
    let e = Environment { gravity: [i64::MIN, -1, i64::MAX], in_atmosphere: true, density: 983_072, wind: [5, -6, 7] };
    let bytes = e.to_canonical();
    assert_eq!(Environment::decode(&bytes).unwrap(), e);
    let mut bad = bytes.clone();
    bad[24] = 2;
    assert!(Environment::decode(&bad).is_err());
    assert!(Environment::decode(&bytes[1..]).is_err());
}

#[test]
fn the_exit_bound_takes_the_ceiling_of_the_whole_error() {
    // Astra r3: a 2,385,094,050 µm grid, an 80,000 ms period and q_epoch (0, 57798189, 0, 1072185093). ε = 3 · 2⁻³¹ ·
    // 3,600 (r + h) + √3/2 has ceiling 12,001 (not ⌈3 · 3,600 (r + h) ÷ 2³¹⌉ + 1 = 12,002), which leaves the product
    // 231,564,669 below 2⁹²: admitted.
    let r = 2_385_094_050;
    let edge = 3_600u128 * (r as u128 + EXIT_MARGIN_UM as u128);
    let d_b = BodyRule::exit_offset_bound(r);
    assert_eq!(d_b - edge - (1 << 64), 12_001);
    let omega = BodyRule::omega_of(Quat([0, 57_798_189, 0, 1_072_185_093]), 80_000).unwrap();
    assert_eq!(max_abs(omega.map(i128::from)), 268_435_331);
    assert_eq!(LINK_PRODUCT_MAX - 268_435_331 * d_b, 231_564_669);
    assert!(link_product_admitted(268_435_331, d_b));
    // The ceiling against an exact check: n − 1 < ε ≤ n, with ε's irrational √3/2 compared in squares.
    for r in [1, 1_000, 2_000 * KM, r, BODY_GRID_MAX_UM] {
        let a = 3 * 3_600u128 * (r as u128 + EXIT_MARGIN_UM as u128); // ε = a ÷ 2³¹ + √3/2
        let n = BodyRule::exit_offset_bound(r) - 3_600 * (r as u128 + EXIT_MARGIN_UM as u128) - (1 << 64);
        // n ≥ ε  ⇔  n · 2³¹ − a ≥ √3 · 2³⁰  ⇔  (n · 2³¹ − a)² ≥ 3 · 2⁶⁰ (left side positive)
        let above = |n: u128| n << 31 > a && ((n << 31) - a).pow(2) >= 3 << 60;
        assert!(above(n) && !above(n - 1), "r {r}: ⌈ε⌉ = {n}");
    }
}

/// ⌊√n⌋ by bisection, independent of `u128::isqrt`.
fn floor_sqrt(n: u128) -> u128 {
    let (mut lo, mut hi) = (0u128, 1u128 << 64);
    while lo + 1 < hi {
        let mid = (lo + hi) / 2;
        if mid * mid <= n { lo = mid } else { hi = mid }
    }
    lo
}
/// `a ÷ b` rounded half away from zero (`b > 0`), by comparing the remainder with its complement.
fn round_div(a: i128, b: i128) -> i128 {
    let (q, r) = (a.unsigned_abs() / b as u128, a.unsigned_abs() % b as u128);
    let m = (if r >= b as u128 - r { q + 1 } else { q }) as i128;
    if a < 0 { -m } else { m }
}
/// §3.2's integer form, written out again from the brief: the region from the exact `S`, `ρ = ⌊√S⌋`, the radius
/// rounded once, the clamped falloff and each component, all half away from zero.
fn lattice(b: &BodyRule, s: [i128; 3]) -> [i64; 3] {
    let sq: i128 = s.iter().map(|c| c * c).sum();
    let (r1, ro, g0) = (i128::from(b.r1_um), i128::from(b.r_out_um), i128::from(b.surface_gravity_um_s2));
    if sq > (3_600 * ro) * (3_600 * ro) {
        return [0; 3];
    }
    let rho = floor_sqrt(sq as u128) as i128;
    let g = if sq <= (3_600 * r1) * (3_600 * r1) {
        g0
    } else {
        let rc = ((rho + 1_800) / 3_600).max(r1).min(ro);
        round_div(g0 * (ro - rc) * (ro - rc), (ro - r1) * (ro - r1))
    };
    if rho == 0 {
        return [0; 3];
    }
    s.map(|c| round_div(g * c, rho) as i64)
}

#[test]
fn the_law_equals_an_independent_integer_oracle() {
    let b = hurston();
    let mut points: Vec<[i128; 3]> = vec![[0; 3]];
    for r in [b.r1_um - 1, b.r1_um, b.r1_um + 1, b.r_out_um - 1, b.r_out_um, b.r_out_um + 1, 1_050 * KM, 1_000 * KM + 866_000_000] {
        for axis in 0..3 {
            for sign in [1i128, -1] {
                let mut p = [0i128; 3];
                p[axis] = sign * s(r);
                points.push(p);
            }
        }
    }
    points.extend([
        [s(700 * KM), s(800 * KM), s(100 * KM)],
        [s(-600 * KM) + 7, s(400 * KM) - 3, s(-650 * KM) + 1],
        [s(-752_434_615_701), s(-328_989_165_269), s(572_120_273_853)],
        [s(1_040 * KM) + 123_456_789, -987_654, s(30 * KM)],
    ]);
    for p in &points {
        assert_eq!(b.gravity(*p), lattice(&b, *p), "{p:?}");
    }
    // One µm inside R_out the magnitude rounds to exactly zero (9.81 × 10⁶ ÷ (7 × 10¹⁰)² of a µm/s²).
    assert_eq!(b.gravity([s(b.r_out_um - 1), 0, 0]), [0; 3]);
    // Half-away ties. The magnitude: r₁ = 4, R_out = 6, g₀ = −2 at r̂ = 5 is −2 × 1² ÷ 2² = −0.5 → −1.
    let tie = BodyRule { surface_gravity_um_s2: -2, r1_um: 4, r_out_um: 6, terrain_radius_um: 1, ..hurston() };
    assert_eq!(tie.gravity([18_000, 0, 0]), [-1, 0, 0]);
    assert_eq!(lattice(&tie, [18_000, 0, 0]), [-1, 0, 0]);
    // A component: g₀ = −15 at (2, 1, 0) s-units (ρ = 2) is (−15, −7.5 → −8, 0).
    let c = BodyRule { surface_gravity_um_s2: -15, ..hurston() };
    assert_eq!(c.gravity([2, 1, 0]), [-15, -8, 0]);
    assert_eq!(lattice(&c, [2, 1, 0]), [-15, -8, 0]);
}
