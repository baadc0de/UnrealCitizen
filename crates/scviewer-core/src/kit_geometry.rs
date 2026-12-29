//! Mesh bounds, surface and contact in pack coordinates from the exported GLB.
use super::Mesh;
use crate::sim_pack::geometry::{mesh as physics_mesh, shape};
use anyhow::{Context, Result, ensure};
use glam::{DMat4, DVec3};
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};

pub(super) fn read(
    id: &str,
    path: &str,
    kind: &'static str,
    bytes: &[u8],
    sidecar: &Value,
) -> Result<Mesh> {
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
                for index in used {
                    let p = *positions
                        .get(index as usize)
                        .context("primitive index outside positions")?;
                    min = min.min(p);
                    max = max.max(p);
                    crown = crown.max(p.x.hypot(p.y));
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
                        let mm = p.map(to_mm);
                        if mm[0] == mm[1] || mm[0] == mm[2] || mm[1] == mm[2] {
                            continue;
                        }
                        triangles.push(mm.map(|point| {
                            *indices.entry(point).or_insert_with(|| {
                                let i = points_mm.len() as u32;
                                points_mm.push(point);
                                i
                            })
                        }));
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
    Ok(Mesh {
        id: id.into(),
        glb: path.into(),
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
    })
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
    Ok((0..8)
        .flat_map(|i| {
            let [a, b] = [ring[i], ring[(i + 1) % 8]];
            [
                [a - offset, b - offset, b + offset],
                [a - offset, b + offset, a + offset],
            ]
        })
        .collect())
}
