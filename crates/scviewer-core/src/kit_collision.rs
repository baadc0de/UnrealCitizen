//! Contact proxies derived from the visible mesh when an asset has no authored collider.
use anyhow::{Context, Result, ensure};
use glam::DVec3;
use std::collections::{BTreeMap, BTreeSet};

pub(super) type Face = [DVec3; 3];

pub(super) const MIN_STEM_MM: i32 = 20;
const STEM_SLICES: usize = 16;

#[derive(Clone, Copy)]
pub(in crate::kit_export) struct Stem {
    pub radius_mm: i32,
    pub bottom_mm: i32,
    pub top_mm: i32,
}

/// Follow the closed section enclosing the plant's pivot. It ends where the
/// section opens or spreads beyond twice the basal radius.
pub(super) fn measure_stem(faces: &[Face], bottom_mm: i32, top_mm: i32) -> Option<Stem> {
    let step = (f64::from(top_mm) - f64::from(bottom_mm)) / f64::from(STEM_SLICES as u32);
    if step <= 0. {
        return None;
    }
    let level = |i| f64::from(bottom_mm) + step * (f64::from(i as u32) + 0.5);
    let radius = section_radius(faces, level(0))?;
    let end = (1..STEM_SLICES)
        .find(|&i| section_radius(faces, level(i)).is_none_or(|r| r > 2. * radius))
        .unwrap_or(STEM_SLICES);
    // A single closed slice can also come from crossing cards.
    if end == 1 {
        return None;
    }
    Some(Stem {
        radius_mm: radius.round() as i32,
        bottom_mm,
        top_mm: (f64::from(bottom_mm) + step * f64::from(end as u32)).round() as i32,
    })
}

fn section_radius(faces: &[Face], z_mm: f64) -> Option<f64> {
    let z = z_mm / 1000.;
    let mut edges = BTreeMap::<[i32; 2], BTreeSet<[i32; 2]>>::new();
    for &[a, b, c] in faces {
        let hits: Vec<_> = [(a, b), (b, c), (c, a)]
            .into_iter()
            .filter_map(|(a, b)| {
                if (a.z < z) == (b.z < z) {
                    return None;
                }
                let p = a.lerp(b, (z - a.z) / (b.z - a.z));
                Some([(p.x * 1000.).round() as i32, (p.y * 1000.).round() as i32])
            })
            .collect();
        if let [a, b] = hits.as_slice()
            && a != b
        {
            edges.entry(*a).or_default().insert(*b);
            edges.entry(*b).or_default().insert(*a);
        }
    }

    let mut seen = BTreeSet::new();
    let mut radii = Vec::new();
    for &start in edges.keys() {
        let mut current = start;
        let mut previous = None;
        let mut area = 0.;
        let mut encloses_pivot = false;
        while edges[&current].len() == 2 && seen.insert(current) {
            let next = *edges[&current].iter().find(|&&p| Some(p) != previous)?;
            let [ax, ay] = current.map(f64::from);
            let [bx, by] = next.map(f64::from);
            let cross = ax * by - ay * bx;
            area += cross;
            if (ay > 0.) != (by > 0.) && cross / (by - ay) > 0. {
                encloses_pivot = !encloses_pivot;
            }
            previous = Some(current);
            current = next;
            if current == start {
                if encloses_pivot {
                    radii.push((area.abs() / (2. * std::f64::consts::PI)).sqrt());
                }
                break;
            }
        }
    }
    // If projected contours overlap, the innermost shell is the stem.
    radii.into_iter().min_by(f64::total_cmp)
}

pub(super) fn prism_faces(c: DVec3, axis: DVec3, radius: f64, half_height: f64) -> Vec<Face> {
    let direction = if axis.x.abs() < axis.z.abs() {
        DVec3::X
    } else {
        DVec3::Z
    };
    let u = direction.cross(axis).normalize();
    let v = axis.cross(u);
    let ring: [DVec3; 8] = std::array::from_fn(|i| {
        let (sin, cos) = (std::f64::consts::TAU * i as f64 / 8.).sin_cos();
        c + radius * (cos * u + sin * v)
    });
    let offset = half_height * axis;
    (0..8)
        .flat_map(|i| {
            let [a, b] = [ring[i], ring[(i + 1) % 8]];
            [
                [a - offset, b - offset, b + offset],
                [a - offset, b + offset, a + offset],
            ]
        })
        .collect()
}

pub(super) fn stem_faces(stem: Stem) -> Vec<Face> {
    let [bottom, top] = [stem.bottom_mm, stem.top_mm].map(|z| f64::from(z) / 1000.);
    prism_faces(
        DVec3::Z * ((top + bottom) / 2.),
        DVec3::Z,
        f64::from(stem.radius_mm) / 1000.,
        (top - bottom) / 2.,
    )
}

/// Hull of the render points, reduced to directional extrema for complex
/// meshes. Up to 34 hull vertices give at most 64 triangles.
pub(super) fn rock_hull(faces: &[Face]) -> Result<Vec<Face>> {
    let ordered: BTreeSet<_> = faces
        .iter()
        .flatten()
        .map(|p| {
            p.to_array()
                .map(|coordinate| (coordinate * 1000.).round() as i32)
        })
        .collect();
    let mut points: Vec<_> = ordered
        .into_iter()
        .map(|p| DVec3::from_array(p.map(f64::from)))
        .collect();
    let score = |a: f64, b: f64| a.total_cmp(&b);
    let p0 = *points.first().context("rock has no hull vertices")?;
    let p1 = *points
        .iter()
        .max_by(|a, b| score(a.distance_squared(p0), b.distance_squared(p0)))
        .unwrap();
    let axis = p1 - p0;
    let p2 = *points
        .iter()
        .max_by(|a, b| {
            score(
                axis.cross(**a - p0).length_squared(),
                axis.cross(**b - p0).length_squared(),
            )
        })
        .unwrap();
    let normal = axis.cross(p2 - p0);
    ensure!(normal != DVec3::ZERO, "rock hull is collinear");
    let p3 = *points
        .iter()
        .max_by(|a, b| score(normal.dot(**a - p0).abs(), normal.dot(**b - p0).abs()))
        .unwrap();
    let seeds = [p0, p1, p2, p3];

    if points.len() > 34 {
        let mut support = seeds.to_vec();
        for x in -1..=1 {
            for y in -1..=1 {
                for z in -1..=1 {
                    let dir = DVec3::new(f64::from(x), f64::from(y), f64::from(z));
                    if dir != DVec3::ZERO {
                        support.push(
                            *points
                                .iter()
                                .max_by(|a, b| score(dir.dot(**a), dir.dot(**b)))
                                .unwrap(),
                        );
                    }
                }
            }
        }
        points = support;
    }
    if normal.dot(p3 - p0) == 0. {
        return Ok(planar_hull(points, normal));
    }

    let inside = seeds.into_iter().sum::<DVec3>() / 4.;
    let orient = |mut face: Face| {
        if above(face, inside) {
            face.swap(1, 2);
        }
        face
    };
    let mut hull = [[p0, p1, p2], [p0, p3, p1], [p1, p3, p2], [p2, p3, p0]]
        .map(orient)
        .to_vec();
    for p in points {
        let mut horizon = Vec::new();
        hull.retain(|&face| {
            if !above(face, p) {
                return true;
            }
            for (a, b) in [(face[0], face[1]), (face[1], face[2]), (face[2], face[0])] {
                if let Some(i) = horizon.iter().position(|&(x, y)| x == b && y == a) {
                    horizon.swap_remove(i);
                } else {
                    horizon.push((a, b));
                }
            }
            false
        });
        hull.extend(horizon.into_iter().map(|(a, b)| orient([a, b, p])));
    }
    Ok(hull
        .into_iter()
        .map(|face| face.map(|p| p / 1000.))
        .collect())
}

fn above([a, b, c]: Face, p: DVec3) -> bool {
    (b - a).cross(c - a).dot(p - a) > 0.
}

fn planar_hull(mut points: Vec<DVec3>, normal: DVec3) -> Vec<Face> {
    let n = normal.abs();
    let axis = if n.x == n.max_element() {
        0
    } else if n.y == n.max_element() {
        1
    } else {
        2
    };
    let xy = |p: DVec3| (p[(axis + 1) % 3] as i32, p[(axis + 2) % 3] as i32);
    points.sort_by_key(|&p| xy(p));
    points.dedup();
    let half = |mut ring: Vec<DVec3>, p: DVec3| {
        while let [.., a, b] = ring.as_slice() {
            if (*b - *a).cross(p - *a).dot(normal) > 0. {
                break;
            }
            ring.pop();
        }
        ring.push(p);
        ring
    };
    let mut lower = points.iter().copied().fold(Vec::new(), half);
    let mut upper = points.into_iter().rev().fold(Vec::new(), half);
    lower.pop();
    upper.pop();
    lower.extend(upper);
    let a = lower[0];
    lower[1..]
        .windows(2)
        .flat_map(|p| [[a, p[0], p[1]], [a, p[1], p[0]]].map(|face| face.map(|v| v / 1000.)))
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn plant_stem_blocks_but_grass_card_does_not() {
        use super::super::{Contact, ProxyLimits, infer_plant_contact};
        use crate::kit_export::Mesh;

        let plant = |height| Mesh {
            material: None,
            material_sidecar: None,
            id: "synthetic".into(),
            glb: String::new(),
            kind: "plant",
            surface: String::new(),
            min_mm: [-80, -80, 0],
            max_mm: [80, 80, height],
            stem_mm: 0,
            crown_mm: 80,
            render_triangles: 0,
            points_mm: Vec::new(),
            triangles: Vec::new(),
        };
        let visible = prism_faces(DVec3::Z * 0.5, DVec3::Z, 0.08, 0.5);
        let actor: uc_pack::actor::Actor =
            serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap();
        let limits = ProxyLimits {
            scale_ppm: 1_000_000,
            leg_gap_um: actor.stances[uc_pack::actor::STAND].leg_gap_um().unwrap(),
        };
        let mut tree = plant(1000);
        assert!(infer_plant_contact(&mut tree, &visible, limits) == Contact::Estimated);
        assert!(tree.stem_mm >= MIN_STEM_MM);
        assert_eq!(tree.points_mm.iter().map(|p| p[2]).max(), Some(1000));
        assert_eq!(tree.triangles.len(), 16);
        let grass = [[DVec3::ZERO, DVec3::X * 0.08, DVec3::Z * 0.3]];
        let mut grass_mesh = plant(300);
        assert!(infer_plant_contact(&mut grass_mesh, &grass, limits) == Contact::Unknown);
        assert!(grass_mesh.triangles.is_empty());
    }

    #[test]
    fn dense_rock_hull_keeps_extrema_within_the_face_budget() -> Result<()> {
        let points: Vec<_> = (0..5)
            .flat_map(|x| {
                (0..5).flat_map(move |y| {
                    (0..5).map(move |z| DVec3::new(f64::from(x), f64::from(y), f64::from(z)))
                })
            })
            .collect();
        let samples: Vec<_> = points.iter().map(|&p| [p; 3]).collect();
        let hull = rock_hull(&samples)?;
        assert!(hull.len() >= 12 && hull.len() <= 64);
        assert!(
            hull.iter()
                .all(|&face| points.iter().all(|&p| !above(face, p)))
        );
        Ok(())
    }
}
