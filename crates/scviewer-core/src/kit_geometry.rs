//! Mesh bounds, surface and contact in pack coordinates from the exported GLB.
use super::Mesh;

#[path = "kit_collision.rs"]
mod collision;
use collision::{Face, MIN_STEM_MM, Stem, measure_stem, prism_faces, rock_hull, stem_faces};

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum Contact {
    Authored,
    Estimated,
    Omitted,
    Unknown,
}
use crate::sim_pack::geometry::{mesh as physics_mesh, shape};
use anyhow::{Context, Result, ensure};
use glam::{DMat4, DVec3};
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};

#[derive(Clone, Copy)]
pub(super) struct ProxyLimits {
    pub scale_ppm: i32,
    pub leg_gap_um: u32,
}

pub(super) fn read(
    id: &str,
    path: &str,
    kind: &'static str,
    bytes: &[u8],
    sidecar: &Value,
    proxy: Option<ProxyLimits>,
) -> Result<(Mesh, Contact)> {
    let gltf = gltf::Gltf::from_slice_without_validation(bytes)?;
    let blob = gltf.blob.as_deref().context("mesh GLB has no BIN chunk")?;
    let scene = gltf
        .default_scene()
        .or_else(|| gltf.scenes().next())
        .context("GLB has no scene")?;
    let mut stack: Vec<_> = scene.nodes().map(|n| (n, DMat4::IDENTITY)).collect();
    stack.reverse();
    let mut visited = BTreeSet::new();
    let mut surfaces = BTreeMap::new();
    let mut collision_surface = None;
    let mut min = DVec3::splat(f64::INFINITY);
    let mut max = DVec3::splat(f64::NEG_INFINITY);
    let mut crown: f64 = 0.;
    let mut stem: f64 = 0.;
    let mut points_mm = Vec::new();
    let mut indices = BTreeMap::new();
    let mut triangles = Vec::new();
    let mut render = Vec::new();
    while let Some((node, parent)) = stack.pop() {
        ensure!(visited.insert(node.index()), "GLB has a repeated node");
        let transform = parent
            * DMat4::from_cols_array_2d(&node.transform().matrix().map(|col| col.map(f64::from)));
        let position = |v: DVec3| {
            let v = transform.transform_point3(v);
            DVec3::new(-v.z, v.x, v.y)
        };
        if let Some(mesh) = node.mesh() {
            for primitive in mesh.primitives() {
                let reader = primitive.reader(|buffer| (buffer.index() == 0).then_some(blob));
                let positions: Vec<_> = reader
                    .read_positions()
                    .context("primitive has no positions")?
                    .map(|p| position(DVec3::from_array(p.map(f64::from))))
                    .collect();
                let used: Vec<_> = reader.read_indices().map_or_else(
                    || (0..positions.len() as u32).collect(),
                    |i| i.into_u32().collect(),
                );
                ensure!(
                    primitive.mode() == gltf::mesh::Mode::Triangles && used.len().is_multiple_of(3),
                    "kit render geometry is not a triangle list"
                );
                let material = primitive.material();
                let extras = material
                    .extras()
                    .as_ref()
                    .map(|raw| serde_json::from_str::<Value>(raw.get()))
                    .transpose()?;
                let slot = extras
                    .as_ref()
                    .and_then(|v| v.pointer("/semantic/material_set_identity/submaterial_index"))
                    .and_then(Value::as_u64)
                    .map(|i| i as usize)
                    .or_else(|| material.index());
                if let Some(slot) = slot
                    && let Some(surface) = sidecar["submaterials"][slot]["surface_type"]
                        .as_str()
                        .filter(|s| !s.is_empty())
                {
                    *surfaces.entry(surface).or_insert(0) += used.len();
                }
                for triangle in used.chunks_exact(3) {
                    let mut face = [DVec3::ZERO; 3];
                    for (point, &index) in face.iter_mut().zip(triangle) {
                        let p = *positions
                            .get(index as usize)
                            .context("primitive index outside positions")?;
                        *point = p;
                        min = min.min(p);
                        max = max.max(p);
                        crown = crown.max(p.x.hypot(p.y));
                    }
                    render.push(face);
                }
            }
        }
        if let Some(raw) = node.extras() {
            let extras: Value = serde_json::from_str(raw.get())?;
            if let Some(shapes) = extras["sc_physics"].as_array() {
                for s in shapes {
                    if matches!(
                        s["class"].as_str(),
                        Some("interaction" | "tires_only" | "no_surface" | "grid_volume")
                    ) || matches!(s["kind"].as_str(), Some("sdf" | "damage_mesh"))
                    {
                        continue;
                    }
                    let faces = match s["kind"].as_str() {
                        Some("capsule" | "cylinder") => prism(s)?,
                        _ => shape(s, |i| physics_mesh(&gltf.document, blob, i))?,
                    };
                    let surface = &sidecar["collision_surfaces"];
                    let from_slot = s["material_slot"]
                        .as_u64()
                        .and_then(|i| surface.get(i as usize));
                    collision_surface = collision_surface.or_else(|| {
                        from_slot
                            .unwrap_or(surface)
                            .as_str()
                            .filter(|s| !s.is_empty())
                    });
                    let center = if matches!(s["kind"].as_str(), Some("box" | "sphere")) {
                        Some(DVec3::from_array(serde_json::from_value(
                            s["center"].clone(),
                        )?))
                    } else {
                        None
                    };
                    for mut face in faces {
                        if let Some(center) = center {
                            let [a, b, c] = face;
                            if (b - a).cross(c - a).dot((a + b + c) / 3. - center) < 0. {
                                face.swap(1, 2);
                            }
                        }
                        let mut p = face.map(position);
                        // The pack basis reflects glTF. A mirror in the node can cancel that reflection.
                        if transform.determinant() > 0. {
                            p.swap(1, 2);
                        }
                        push_face(&mut points_mm, &mut triangles, &mut indices, p);
                        for p in p {
                            stem = stem.max(p.x.hypot(p.y));
                        }
                    }
                }
            }
        }
        let children: Vec<_> = node.children().collect();
        stack.extend(children.into_iter().rev().map(|child| (child, transform)));
    }
    ensure!(
        min.is_finite() && max.is_finite(),
        "GLB has no render geometry"
    );
    let surface =
        collision_surface.or_else(|| surfaces.into_iter().max_by_key(|(_, n)| *n).map(|(s, _)| s));
    let mut mesh = Mesh {
        render_triangles: render.len(),
        id: id.into(),
        glb: path.into(),
        material: None,
        material_sidecar: None,
        kind,
        surface: surface.unwrap_or_default().into(),
        min_mm: to_mm(min),
        max_mm: to_mm(max),
        stem_mm: (stem * 1000.).round() as i32,
        crown_mm: if kind == "plant" {
            (crown * 1000.).round() as i32
        } else {
            0
        },
        points_mm,
        triangles,
    };
    let contact = match (mesh.triangles.is_empty(), proxy) {
        (false, _) => Contact::Authored,
        (true, None) => Contact::Omitted,
        (true, Some(_)) if kind == "rock" => {
            let faces = rock_hull(&render)?;
            mesh.stem_mm = (faces
                .iter()
                .flatten()
                .map(|p| p.x.hypot(p.y))
                .fold(0., f64::max)
                * 1000.)
                .round() as i32;
            append_contact(&mut mesh, &faces);
            Contact::Estimated
        }
        (true, Some(limits)) => infer_plant_contact(&mut mesh, &render, limits),
    };
    Ok((mesh, contact))
}

pub(super) fn infer_plant_contact(mesh: &mut Mesh, faces: &[Face], limits: ProxyLimits) -> Contact {
    let Some(stem) = measure_stem(faces, mesh.min_mm[2], mesh.max_mm[2]) else {
        return Contact::Unknown;
    };
    if install_stem(mesh, stem, limits) {
        Contact::Estimated
    } else {
        Contact::Omitted
    }
}

pub(super) fn peer_stem(mesh: &Mesh, peer: &Mesh) -> Option<Stem> {
    let height = f64::from(peer.max_mm[2]) - f64::from(peer.min_mm[2]);
    let render_height = f64::from(mesh.max_mm[2]) - f64::from(mesh.min_mm[2]);
    if height <= 0. || render_height <= 0. {
        return None;
    }
    let peak = peer
        .points_mm
        .iter()
        .map(|p| p[2])
        .max()
        .unwrap_or(peer.min_mm[2]);
    let fraction = ((f64::from(peak) - f64::from(peer.min_mm[2])) / height).clamp(0., 1.);
    Some(Stem {
        radius_mm: (f64::from(peer.stem_mm) * render_height / height).round() as i32,
        bottom_mm: mesh.min_mm[2],
        top_mm: (f64::from(mesh.min_mm[2]) + fraction * render_height).round() as i32,
    })
}

pub(super) fn install_stem(mesh: &mut Mesh, stem: Stem, limits: ProxyLimits) -> bool {
    // Compare the scaled top and leg gap without rounding the top to millimetres.
    if i64::from(stem.top_mm) * i64::from(limits.scale_ppm) < i64::from(limits.leg_gap_um) * 1000 {
        mesh.stem_mm = 0;
        return false;
    }
    mesh.stem_mm = stem.radius_mm;
    if stem.radius_mm < MIN_STEM_MM || stem.bottom_mm >= stem.top_mm {
        return false;
    }
    append_contact(mesh, &stem_faces(stem));
    true
}

fn append_contact(mesh: &mut Mesh, faces: &[Face]) {
    let mut indices = BTreeMap::new();
    for &face in faces {
        push_face(&mut mesh.points_mm, &mut mesh.triangles, &mut indices, face);
    }
}

fn push_face(
    points: &mut Vec<[i32; 3]>,
    faces: &mut Vec<[u32; 3]>,
    indices: &mut BTreeMap<[i32; 3], u32>,
    face: Face,
) {
    let mm = face.map(to_mm);
    if mm[0] == mm[1] || mm[0] == mm[2] || mm[1] == mm[2] {
        return;
    }
    faces.push(mm.map(|p| {
        *indices.entry(p).or_insert_with(|| {
            let i = points.len() as u32;
            points.push(p);
            i
        })
    }));
}

fn to_mm(v: DVec3) -> [i32; 3] {
    v.to_array().map(|v| (v * 1000.).round() as i32)
}

fn prism(s: &Value) -> Result<Vec<[DVec3; 3]>> {
    let field = |key: &str| {
        s[key]
            .as_f64()
            .with_context(|| format!("missing cylinder {key}"))
    };
    let c = DVec3::from_array(serde_json::from_value(s["center"].clone())?);
    let axis = DVec3::from_array(serde_json::from_value(s["axis"].clone())?)
        .try_normalize()
        .context("zero cylinder axis")?;
    let radius = field("radius")?;
    let half_height = field("half_height")?;
    ensure!(
        radius > 0. && half_height >= 0.,
        "invalid cylinder dimensions"
    );
    let extent = if s["kind"] == "capsule" {
        half_height + radius
    } else {
        half_height
    };
    Ok(prism_faces(c, axis, radius, extent))
}
