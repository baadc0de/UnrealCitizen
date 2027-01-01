//! Neighbour checks at the map lookup seam and the edge of a small piece.

use super::{
    Body, Ground, NONE, PieceHit, Pieces, Q, RAIN_TILE, STARTS, Spot, Texel, coastal_base, maps,
};

#[test]
fn coastal_fit_keeps_running_through_the_old_cutoff() {
    let g = Ground::new(9, BODY, 16, 19, Arc::new(Pieces::sample()));
    let at = g.on_face([1024 * 10_000, 5000, 1000], 0);
    let sample = |height| {
        let mut rows = [[Texel {
            h: height + 100_000,
            ..Texel::default()
        }; 4]; 4];
        for row in &mut rows[1..3] {
            for texel in &mut row[1..3] {
                texel.h = height;
            }
        }
        let at = Spot {
            ti: 4,
            tj: 4,
            x: Q / 2,
            y: Q / 2,
            ..at
        };
        g.base(&at, &rows, true)
    };
    for z in [-390_000, 390_000] {
        assert!(sample(z - 1).abs_diff(sample(z)) < 10, "jump at {z} mm");
    }
}
use crate::{PostAddr, SurfaceFields, lattice, paint::RockKind, progress::NoProgress};
use std::{f64::consts::FRAC_PI_4, sync::Arc};

const BODY: Body = Body {
    id: 0,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65_536,
};

#[test]
fn a_diagonal_cut_with_no_river_leaves_no_ditch() {
    let ground = Ground::new(1, BODY, 16, 19, Arc::new(Pieces::sample()));
    let at = spot(&ground, 7 * Q + Q / 2, 7 * Q + Q / 2);
    let mut rows = [[Texel {
        h: 580_000,
        ..Texel::default()
    }; 4]; 4];
    rows[1][1].h = 480_000;
    rows[2][2].h = 420_000;
    let unditched = ground.base(&at, &rows, true);
    rows[1][1].link = 1 << 4;
    assert_eq!(ground.base(&at, &rows, true), unditched);
}

#[test]
fn diagonally_adjacent_lakebeds_leave_a_dry_sill() {
    let bed = Texel {
        h: 8000,
        over: 208,
        amp: 7,
        link: super::LAKE,
        ..Texel::default()
    };
    let bank = Texel {
        h: 11_000,
        ..Texel::default()
    };
    let cell = [bed, bank, bank, bed];
    assert!(super::lake_at(cell, Q / 2, Q / 2).is_none());
    assert!(super::lake_at(cell, Q / 4, Q / 4).is_some());
    assert!(super::lake_at(cell, 3 * Q / 4, 3 * Q / 4).is_some());
}

#[test]
fn coastal_fit_leaves_a_fully_wet_cell_submerged() {
    let rows = std::array::from_fn(|j| {
        std::array::from_fn(|i| Texel {
            h: if (1..=2).contains(&i) && (1..=2).contains(&j) {
                -250
            } else {
                40_000
            },
            ..Texel::default()
        })
    });
    assert!(coastal_base(&rows, Q / 2, Q / 2, -250, Q) < 0);
}

#[test]
fn shore_fit_does_not_stretch_a_shoal_along_face_diagonals() {
    let response = |x, y| {
        let rows = std::array::from_fn(|j| {
            std::array::from_fn(|i| Texel {
                h: if i == 0 && j == usize::from(y < Q) {
                    -10_000
                } else {
                    -70_000
                },
                ..Texel::default()
            })
        });
        coastal_base(&rows, x - Q, y % Q, -70_000, Q)
    };
    // Both samples are 1.55 texels from the crest, on an axis and a diagonal.
    assert!(response(101_581, 0).abs_diff(response(71_828, 71_828)) < 75);
}

fn unit(p: [f64; 3]) -> [f64; 3] {
    let length = libm::sqrt(p.iter().map(|x| x * x).sum());
    p.map(|x| x / length)
}

fn lookup_post(ground: &Ground, target: [f64; 3]) -> PostAddr {
    let target = unit(target);
    let mut direction = target;
    for _ in 0..28 {
        let p = lattice::place(direction, BODY.radius_m);
        let q = unit(ground.map_place(p).0.map(|x| x as f64));
        direction = unit(std::array::from_fn(|i| direction[i] + target[i] - q[i]));
    }
    let p = lattice::place(direction, BODY.radius_m);
    let face = Ground::home(p);
    let [x, y] = ground.on_face(p, face).tangents.map(|t| {
        let angle = libm::atan(t as f64 / f64::from(1 << 30));
        libm::round((angle / FRAC_PI_4 + 1.0) * f64::from(1 << 20)) as u32
    });
    PostAddr::new(BODY.id, face as u8, 21, x, y)
}

fn offset(p: PostAddr, dx: i32, dy: i32) -> Option<PostAddr> {
    let (body, face, k, x, y) = p.parts();
    let (i, j) = (x as i32 + dx, y as i32 + dy);
    ((0..=1 << k).contains(&i) && (0..=1 << k).contains(&j))
        .then(|| PostAddr::new(body, face, k, i as u32, j as u32))
}

#[test]
fn coastal_lookup_crosses_all_edges_and_corners_smoothly() {
    let n = 64;
    let w = n + 3;
    let count = 6 * w * w;
    let cells = 6 * (n / RAIN_TILE).pow(2);
    let mut ground = Ground::new(9, BODY, n, w, Arc::new(Pieces::sample()));
    let mut heights = vec![0; count];
    for f in 0..6 {
        for j in 0..=n as i64 {
            for i in 0..=n as i64 {
                let [x, y, z] = lattice::direction(f as u8, i, j, n as i64);
                let shore = libm::round(18_000.0 * x * y * z) as i32;
                let inside = i.min(j).min(n as i64 - i).min(n as i64 - j);
                let headland = if inside == 0 {
                    0
                } else {
                    ((i + 2 * j + f as i64) % 5 - 2) as i32 * 25_000
                };
                heights[ground.index(f, i, j)] = shore + headland;
            }
        }
    }
    ground
        .load_maps(
            maps::Maps {
                n,
                w,
                h: heights,
                water: vec![0; count],
                rain: vec![10; cells],
                land: vec![0; 3 * cells],
                klass: vec![[0; 8]; count],
                amp: vec![0; count],
                cut: vec![0; count],
                lakes: Vec::new(),
            },
            1,
            1,
            &NoProgress,
        )
        .unwrap();
    // Keep the broad body-frame lookup shift and isolate the shore fit.
    ground.land.clear();

    let mut worst = (0, 0, 0, 0.0, [0; 4]);
    for a in 0..3 {
        for b in a + 1..3 {
            for sa in [-1.0, 1.0] {
                for sb in [-1.0, 1.0] {
                    let mut faces = [2 * a + usize::from(sa < 0.0), 2 * b + usize::from(sb < 0.0)];
                    faces.sort();
                    // The extreme cuts reach the three incident seams of each cube corner.
                    for along in [-0.999_97, -0.71, 0.71, 0.999_97] {
                        let mut target = [along; 3];
                        target[a] = sa;
                        target[b] = sb;
                        let centre = lookup_post(&ground, target);
                        let crossing = (-6..=6)
                            .find_map(|y| {
                                (-6..=6).find_map(|x| {
                                    let near = offset(centre, x, y)?;
                                    [(1, 0), (0, 1)].into_iter().find_map(|(dx, dy)| {
                                        let posts = [
                                            offset(near, -dx, -dy)?,
                                            near,
                                            offset(near, dx, dy)?,
                                            offset(near, 2 * dx, 2 * dy)?,
                                        ];
                                        let mut side = posts.map(|p| {
                                            Ground::home(ground.map_place(p.place(BODY.radius_m)).0)
                                        });
                                        let [a, b, c, d] = side;
                                        side.sort();
                                        (a == b && c == d && a != c && [side[0], side[3]] == faces)
                                            .then_some(posts)
                                    })
                                })
                            })
                            .unwrap_or_else(|| {
                                panic!("no crossing for {faces:?} at {along}, around {centre:?}")
                            });
                        let h = crossing.map(|p| ground.post(p.place(BODY.radius_m), 9));
                        let [a, b, c] = [h[1] - h[0], h[2] - h[1], h[3] - h[2]];
                        let jump = (b - a).abs().max((c - b).abs());
                        if jump > worst.0 {
                            worst = (jump, faces[0], faces[1], along, h);
                        }
                    }
                }
            }
        }
    }
    assert!(worst.0 <= 80, "coastal slope step {worst:?}");

    for sx in [-1, 1] {
        for sy in [-1, 1] {
            for sz in [-1, 1] {
                let q = lattice::place(unit([sx, sy, sz].map(f64::from)), BODY.radius_m);
                let h = [sx, sy, sz]
                    .into_iter()
                    .enumerate()
                    .map(|(axis, sign)| {
                        let at = ground.on_face(q, axis * 2 + usize::from(sign < 0));
                        ground.height::<false, false>(
                            &at,
                            q,
                            q,
                            9,
                            0,
                            &ground.rows(&at),
                            &mut SurfaceFields::default(),
                        )
                    })
                    .collect::<Vec<_>>();
                assert!(h.iter().all(|&value| value == h[0]), "corner {q:?}: {h:?}");
            }
        }
    }
}

fn spot(ground: &Ground, x: i64, y: i64) -> Spot {
    let lines = [x, y].map(|p| {
        let line = (p >> 16) as usize;
        ground.lines[line] + ((ground.lines[line + 1] - ground.lines[line]) * (p & (Q - 1)) >> 16)
    });
    Spot {
        f: 0,
        ti: x >> 16,
        tj: y >> 16,
        x: x & (Q - 1),
        y: y & (Q - 1),
        tangents: lines,
    }
}

#[test]
fn slope_relief_is_continuous_across_missing_small_pieces() {
    let n = 32;
    let w = n + 3;
    let cells = n / super::PIECE_SPACING;
    let body = Body {
        radius_m: 100_000,
        ..BODY
    };
    let mut ground = Ground::new(1, body, n, w, Arc::new(Pieces::sample()));
    ground.map = vec![
        Texel {
            over: 255,
            amp: 64,
            ..Texel::default()
        };
        6 * w * w
    ];
    ground.choice = vec![0; 6 * cells * cells];
    ground.lean = vec![[0; 2]; 2 * STARTS * STARTS];
    let land_cells = 6 * (n / RAIN_TILE).pow(2);
    ground.sand = vec![255; land_cells];

    let hits =
        |ground: &Ground, x, y| ground.gather::<true>(0, x, y, &mut [PieceHit::default(); 4]);
    let corner = (18, 19, 18);
    assert_eq!(hits(&ground, corner.0, corner.2), 0);
    assert!(hits(&ground, corner.1, corner.2) > 0);
    // A coastal cell's small piece can select its unoccupied seaward neighbour.
    for row in 0..cells {
        ground.choice[row * cells + 1] = NONE;
    }
    let (mut lo, mut hi, y) = (8 * Q..12 * Q)
        .step_by(Q as usize / 16)
        .find_map(|y| {
            (8 * Q..11 * Q).step_by(512).find_map(|x| {
                ((hits(&ground, x, y) != 0) != (hits(&ground, x + 512, y) != 0)).then_some((
                    x,
                    x + 512,
                    y,
                ))
            })
        })
        .expect("small piece changes to or from NONE");
    let occupied = |x| hits(&ground, x, y) != 0;
    while hi - lo > 1 {
        let middle = (lo + hi) / 2;
        if occupied(middle) == occupied(lo) {
            lo = middle;
        } else {
            hi = middle;
        }
    }
    assert!(
        [lo, hi]
            .into_iter()
            .all(|x| { ground.gather::<false>(0, x, y, &mut [PieceHit::default(); 4]) > 0 })
    );

    for (lo, hi, y) in [corner, (lo, hi, y)] {
        let rise = ground.slope_run_m * 520;
        for f in 0..6 {
            for j in -1..=n as i64 + 1 {
                for i in -1..=n as i64 + 1 {
                    let at = ground.index(f, i, j);
                    ground.map[at].h = ((i * Q - lo) * rise >> 16) as i32;
                }
            }
        }
        let spans = [lo - 1, lo, hi, hi + 1].map(|x| spot(&ground, x, y));
        let shifted = spans.each_ref().map(|at| {
            let [u, v] = at.tangents.map(|t| t as f64 / f64::from(1 << 30));
            lattice::place(lattice::direction_uv(at.f as u8, u, v), body.radius_m)
        });
        let mut worst = (0, 0);
        let mut seen = [false; 4];
        for lon in 0..8 {
            let p = lattice::place(unit([1.0, f64::from(lon) / 9.0, 0.1]), body.radius_m);
            for level in (42_000..172_000).step_by(2_000) {
                let rows = spans.each_ref().map(|at| {
                    ground.rows(at).map(|row| {
                        row.map(|mut t| {
                            t.h += level;
                            t
                        })
                    })
                });
                let sample = |ground: &Ground| {
                    std::array::from_fn::<_, 4, _>(|i| {
                        let mut fields = SurfaceFields::default();
                        let height = ground.height::<true, false>(
                            &spans[i],
                            shifted[i],
                            p,
                            16,
                            0,
                            &rows[i],
                            &mut fields,
                        );
                        (
                            height,
                            [fields.dune, fields.riser, fields.bench, fields.granite],
                        )
                    })
                };
                ground.land.clear();
                let base = sample(&ground);
                for (rock, sediment) in [(RockKind::Granite, 24), (RockKind::Limestone, 200)] {
                    ground.land = [rock as u8, sediment, 90].repeat(land_cells);
                    let samples = sample(&ground);
                    let [a, b, c, d] = std::array::from_fn(|i| samples[i].0 - base[i].0);
                    let ordinary = (b - a).abs().max((d - c).abs());
                    worst.0 = worst.0.max((c - b).abs() - ordinary);
                    for (i, seen) in seen.iter_mut().enumerate() {
                        let [a, b, c, d] = samples.map(|(_, fields)| i64::from(fields[i]));
                        *seen |= b.max(c) > 4;
                        let ordinary = (b - a).abs().max((d - c).abs());
                        worst.1 = worst.1.max((c - b).abs() - ordinary);
                    }
                }
            }
        }
        assert!(
            worst.0 <= 180 && worst.1 <= 4,
            "relief step at {lo}/{hi}, {y}: {worst:?}"
        );
        assert!(seen[1] && seen[2] && seen[3], "exercised fields: {seen:?}");
    }
}
