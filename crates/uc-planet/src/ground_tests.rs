//! Edge, seed and level-of-detail checks on the witness body.
use super::{CORPUS_SEED, Planet, PostAddr, mix};
use crate::{Node, PatchFrame, lattice, owner, step};

#[path = "../tests/common/bounds.rs"]
mod tight_bounds;

fn edge_posts(planet: &Planet, mut check: impl FnMut(PostAddr, i32, i32)) {
    let n = 1 << planet.k();
    for face in 0..6 {
        for t in (0..=n).step_by(32) {
            for (i, j, di, dj) in [(0, t, -1, 0), (n, t, 1, 0), (t, 0, 0, -1), (t, n, 0, 1)] {
                check(
                    PostAddr::new(planet.body.id, face, planet.k(), i, j),
                    di,
                    dj,
                );
            }
        }
    }
}

#[test]
fn posts_agree_on_edges() {
    let planet = Planet::corpus(CORPUS_SEED);
    edge_posts(&planet, |a, _, _| {
        for detail in [0, planet.k() - 6, planet.k()] {
            assert_eq!(
                planet.post(a, detail),
                planet.post(owner(a), detail),
                "{a:?} at {detail}"
            );
        }
    });
}

#[test]
fn steps_across_edges() {
    let planet = Planet::corpus(CORPUS_SEED);
    let mut across = [0; 2];
    let mut inside = [0; 2];
    edge_posts(&planet, |a, di, dj| {
        let (body, face, level, i, j) = a.parts();
        let inwards = |offset: i32| {
            PostAddr::new(
                body,
                face,
                level,
                (i as i32 - di * offset) as u32,
                (j as i32 - dj * offset) as u32,
            )
        };
        let control = 2 + (mix(a.0) % ((1 << level) - 3)) as i32;
        for (index, detail) in [0, planet.k()].into_iter().enumerate() {
            let h = |at| planet.post(at, detail).height_mm;
            across[index] = across[index].max((h(step(a, di, dj)) - h(a)).abs());
            inside[index] =
                inside[index].max((h(inwards(control)) - h(inwards(control + 1))).abs());
        }
    });
    for (across, inside) in across.into_iter().zip(inside) {
        assert!(
            2 * across <= 3 * inside,
            "edge step {across} mm, inner step {inside} mm"
        );
    }
}

#[test]
fn coarse_levels_keep_the_table() {
    let planet = Planet::corpus(CORPUS_SEED);
    let k = planet.k();
    let mask = (1 << k) - 1;
    for q in 0..1024 {
        let r = mix(q + 1);
        let a = PostAddr::new(
            planet.body.id,
            (q % 6) as u8,
            k,
            r as u32 & mask,
            (r >> 32) as u32 & mask,
        );
        let full = planet.post(a, k).height_mm;
        for detail in 0..=k {
            let coarse = planet.post(a, detail).height_mm;
            assert!(
                (full - coarse).abs() <= planet.left_out_mm(detail),
                "{a:?} at {detail}: {full} vs {coarse}"
            );
        }
    }
}

#[test]
fn seeds_use_all_64_bits() {
    let low = Planet::corpus(CORPUS_SEED);
    let high = Planet::corpus(CORPUS_SEED ^ (1 << 60));
    let a = PostAddr::new(low.body.id, 0, 8, 77, 134);
    assert_ne!(low.post(a, low.k()), high.post(a, high.k()));
}

#[test]
fn bounds_hold() {
    let mut planet = Planet::corpus(CORPUS_SEED);
    let body = planet.body.id;
    let k = planet.k();
    tight_bounds::targeted(&planet, body);
    for (sea, relief) in [(0, 65_536), (-12_345, 16_384), (99, 0)] {
        planet.body.sea_mm = sea;
        planet.body.relief_q16 = relief;
        for level in [0, 4, 8, k] {
            let size = 1 << (k - level);
            let mask = (1 << level) - 1;
            for q in 0..24 {
                let r = mix(q + 1);
                let (i, j) = (r as u32 & mask, (r >> 32) as u32 & mask);
                let node = Node::new(body, (q % 6) as u8, level, i, j);
                let (lo, hi) = planet.bound(node);
                for (a, b) in [
                    (0, 0),
                    (size, 0),
                    (0, size),
                    (size, size),
                    (size / 2, size / 2),
                ] {
                    let post = PostAddr::new(body, (q % 6) as u8, k, i * size + a, j * size + b);
                    for detail in 0..=k {
                        let h = planet.post(post, detail).height_mm;
                        assert!(
                            (lo..=hi).contains(&h),
                            "{node:?} {post:?} detail {detail}, {h} outside {lo}..={hi}"
                        );
                    }
                }
            }
        }
    }
}

#[test]
fn chunk_alone() {
    let planet = Planet::corpus(CORPUS_SEED);
    let (body, k) = (planet.body.id, planet.k());
    let frame = PatchFrame::new(body, 0, 1, 0, 0);
    let left = planet
        .chunk(frame, Node::new(body, 0, k - 4, 0, 0))
        .unwrap();
    let right = planet
        .chunk(frame, Node::new(body, 0, k - 4, 1, 0))
        .unwrap();
    let [x, y, z, origin] = frame.axes(planet.body.radius_m);
    let expected = |i, j| {
        let address = PostAddr::new(body, 0, k, i, j);
        let d = address.direction();
        let radius =
            i64::from(planet.body.radius_m) * 1000 + i64::from(planet.post(address, k).height_mm);
        let offset = std::array::from_fn(|axis| d[axis] * radius as f64 - origin[axis]);
        [x, y, z].map(|axis| libm::round(lattice::dot(offset, axis)) as i32)
    };
    for (column, chunk) in [(0, left), (16, right)] {
        assert_eq!(chunk.triangles.len(), 512);
        let mut z = (i32::MAX, i32::MIN);
        for j in 0..16 {
            for i in 0..16 {
                let i0 = i + column;
                let [a, b, c, d] = [
                    expected(i0, j),
                    expected(i0 + 1, j),
                    expected(i0 + 1, j + 1),
                    expected(i0, j + 1),
                ];
                let start = (j * 32 + i * 2) as usize;
                assert_eq!(&chunk.triangles[start..start + 2], &[[a, b, c], [a, c, d]]);
                for p in [a, b, c, d] {
                    z = (z.0.min(p[2]), z.1.max(p[2]));
                }
            }
        }
        assert_eq!(chunk.z, z);
    }
    let distant = PatchFrame::new(body, 1, 1, 0, 0);
    assert!(
        planet
            .chunk(distant, Node::new(body, 0, k - 4, 0, 0))
            .is_none()
    );
}

#[test]
fn probe_covers_heights_outside_the_patch_limit() {
    let mut planet = Planet::corpus(CORPUS_SEED);
    let normal = planet.probe_hash();
    planet.body.sea_mm = 100_000_000;
    let frame = PatchFrame::new(planet.body.id, 0, 1, 0, 0);
    let node = Node::new(planet.body.id, 0, planet.k() - 4, 0, 0);
    assert!(planet.chunk(frame, node).is_none());
    assert_ne!(planet.probe_hash(), normal);
}

#[test]
fn post_scales_about_sea_level() {
    let mut planet = Planet::corpus(CORPUS_SEED);
    let at = PostAddr::new(planet.body.id, 0, 8, 77, 134);
    let full = planet.post(at, planet.k()).height_mm;
    assert_ne!(full, 0);
    planet.body.sea_mm = 123_456;
    planet.body.relief_q16 = 32_768;
    assert_eq!(planet.post(at, planet.k()).height_mm, 123_456 + (full >> 1));
    planet.body.relief_q16 = 0;
    assert_eq!(planet.post(at, planet.k()).height_mm, 123_456);
    assert_eq!(planet.left_out_mm(0), 0);
}

#[test]
fn signed_shear_across_edges() {
    let measure_planet = |planet: &Planet, detail: u8, span_frac: f64| -> (f64, f64) {
        let k = planet.k();
        let r = f64::from(planet.body.radius_m);
        let dot = lattice::dot;
        let cross = |a: [f64; 3], b: [f64; 3]| {
            [
                a[1] * b[2] - a[2] * b[1],
                a[2] * b[0] - a[0] * b[2],
                a[0] * b[1] - a[1] * b[0],
            ]
        };
        let unit = |v: [f64; 3]| {
            let l = libm::sqrt(dot(v, v));
            v.map(|c| c / l)
        };
        let height = |d: [f64; 3]| -> f64 {
            let a = [0, 1, 2]
                .into_iter()
                .max_by(|&x, &y| d[x].abs().total_cmp(&d[y].abs()))
                .unwrap();
            let s = if d[a] < 0.0 { -1.0 } else { 1.0 };
            let face = 2 * a as u8 + u8::from(d[a] < 0.0);
            let n = f64::from(1u32 << k);
            let line = |v: f64| {
                let t = (libm::atan(v) / std::f64::consts::FRAC_PI_4 + 1.0) * (n * 0.5);
                libm::round(t).clamp(0.0, n) as u32
            };
            let u = d[(a + 1) % 3] / d[a].abs();
            let v = s * d[(a + 2) % 3] / d[a].abs();
            let addr = PostAddr::new(planet.body.id, face, k, line(u), line(v));
            f64::from(planet.post(addr, detail).height_mm) * 0.001
        };
        let (mut a_xx, mut a_xy, mut a_yy) = (0.0, 0.0, 0.0);
        let (mut b_xx, mut b_xy, mut b_yy) = (0.0, 0.0, 0.0);
        let step_m = r * std::f64::consts::FRAC_PI_2 * span_frac / 64.0;
        for axis in 0..3usize {
            for sa in [-1.0, 1.0] {
                for sb in [-1.0, 1.0] {
                    for &v in &[-0.80, -0.55, 0.55, 0.80] {
                        let mut c = [0.0; 3];
                        c[axis] = v;
                        c[(axis + 1) % 3] = sa;
                        c[(axis + 2) % 3] = sb;
                        let centre = unit(c);
                        let mut hint = [0.0; 3];
                        hint[axis] = 1.0;
                        let d_h = dot(hint, centre);
                        let along = unit([0, 1, 2].map(|i| hint[i] - d_h * centre[i]));
                        let across = unit(cross(centre, along));
                        let p_plus = unit([0, 1, 2].map(|i| centre[i] + 0.05 * across[i]));
                        let ax = [0, 1, 2]
                            .into_iter()
                            .max_by(|&x, &y| p_plus[x].abs().total_cmp(&p_plus[y].abs()))
                            .unwrap();
                        let sgn_face = if p_plus[ax] < 0.0 { -1.0 } else { 1.0 };
                        let face = 2 * ax as u8 + u8::from(p_plus[ax] < 0.0);
                        let u0 = p_plus[(ax + 1) % 3] / p_plus[ax].abs();
                        let v0 = sgn_face * p_plus[(ax + 2) % 3] / p_plus[ax].abs();
                        let p0 = lattice::direction_uv(face, u0, v0);
                        let tu = unit(
                            [0, 1, 2]
                                .map(|i| lattice::direction_uv(face, u0 + 1e-3, v0)[i] - p0[i]),
                        );
                        let tv = unit(
                            [0, 1, 2]
                                .map(|i| lattice::direction_uv(face, u0, v0 + 1e-3)[i] - p0[i]),
                        );
                        let cross_t = if dot(tu, across).abs() > dot(tv, across).abs() {
                            tu
                        } else {
                            tv
                        };
                        let flip_sign = if dot(cross_t, along) * dot(cross_t, across) >= 0.0 {
                            1.0
                        } else {
                            -1.0
                        };
                        for iy in [-10i32, -8, -6, -4, 4, 6, 8, 10] {
                            let y = f64::from(iy) * step_m / r;
                            for ix in [-5i32, -3, -1, 1, 3, 5] {
                                let x = f64::from(ix) * step_m / r;
                                let p = unit(
                                    [0, 1, 2].map(|i| centre[i] + x * along[i] + y * across[i]),
                                );
                                if height(p) <= 10.0 {
                                    continue;
                                }
                                let eps = step_m / r;
                                let gx = (height(unit([0, 1, 2].map(|i| p[i] + eps * along[i])))
                                    - height(unit([0, 1, 2].map(|i| p[i] - eps * along[i]))))
                                    / (2.0 * step_m);
                                let gy = (height(unit([0, 1, 2].map(|i| p[i] + eps * across[i])))
                                    - height(unit([0, 1, 2].map(|i| p[i] - eps * across[i]))))
                                    / (2.0 * step_m);
                                let gy = gy * flip_sign;
                                if iy > 0 {
                                    a_xx += gx * gx;
                                    a_xy += gx * gy;
                                    a_yy += gy * gy;
                                } else {
                                    b_xx += gx * gx;
                                    b_xy += gx * gy;
                                    b_yy += gy * gy;
                                }
                            }
                        }
                    }
                }
            }
        }
        let sa = 2.0 * a_xy / (a_xx + a_yy).max(1e-9);
        let sb = 2.0 * b_xy / (b_xx + b_yy).max(1e-9);
        (sa, sb)
    };
    let moon = Planet::corpus_body(
        CORPUS_SEED,
        crate::Body {
            id: 0,
            radius_m: 100_000,
            sea_mm: 0,
            relief_q16: 65_536,
        },
        4,
    );
    let (ma, mb) = measure_planet(&moon, 9, 0.25);
    let (fa, fb) = measure_planet(&moon, moon.k(), 0.25);
    assert!(
        (ma - mb).abs() < 0.08 && (fa - fb).abs() < 0.08,
        "signed shear flip across edges: maps={:+.4}, full={:+.4}",
        ma - mb,
        fa - fb
    );
}
