//! Decode the mesh-asset side of the StarBreaker decomposed physics contract.
use super::*;
use anyhow::bail;
use gltf::{Document, binary::Glb};

pub(crate) type Faces = Vec<[V; 3]>;
pub(super) struct Node {
    pub gltf_index: usize,
    pub name: String,
    pub parent: Option<usize>,
    /// Whether the node receives clip channels: an exported skin helper alias (an identity child of an identically named
    /// ancestor, case-insensitively) does not, since driving both would apply a rotation twice (`SCMeshImporter.cpp:164`,
    /// `bAnimate`; review round 2, Terra finding 2).
    pub animate: bool,
    pub local: M,
    pub shapes: Vec<(String, Faces)>,
}
pub(super) struct Asset {
    pub nodes: Vec<Node>,
    pub root: M,
    pub attachment_root: M,
}
impl Asset {
    pub fn read(bytes: &[u8]) -> Result<Self> {
        let glb = Glb::from_slice(bytes)?;
        let doc = Document::from_json(gltf::json::deserialize::from_slice(&glb.json)?)?;
        let blob = glb.bin.as_deref().unwrap_or_default();
        let scene = doc
            .default_scene()
            .or_else(|| doc.scenes().next())
            .context("missing GLB scene")?;
        let mut nodes = Vec::new();
        let mut render = Vec::new();
        let mut has_physics = false;
        let mut stack: Vec<_> = scene.nodes().map(|n| (None, n)).collect();
        let root = if stack.len() == 1 && stack[0].1.mesh().is_none() {
            local(&stack[0].1)
        } else {
            M::IDENTITY
        };
        let mut seen = std::collections::BTreeSet::new();
        while let Some((parent, n)) = stack.pop() {
            ensure!(seen.insert(n.index()), "cyclic or repeated mesh node");
            let mut shapes = vec![];
            if let Some(raw) = n.extras() {
                let extras: J = serde_json::from_str(raw.get())?;
                has_physics |= extras["sc_physics"].is_array();
                for s in arr(&extras["sc_physics"]) {
                    if matches!(
                        s["class"].as_str(),
                        Some("interaction" | "tires_only" | "no_surface" | "grid_volume")
                    ) || matches!(s["kind"].as_str(), Some("sdf" | "damage_mesh"))
                    {
                        continue;
                    }
                    let faces = shape(s, |i| mesh(&doc, blob, i))?;
                    shapes.push((
                        s["part"]
                            .as_u64()
                            .context("missing physics part")?
                            .to_string(),
                        faces,
                    ));
                }
            }
            let index = nodes.len();
            if let Some(mesh) = n.mesh() {
                render.push((index, mesh.index()));
            }
            let name = n.name().map(str::to_owned).unwrap_or_else(|| format!("node{}", n.index()));
            let mut animate = true;
            let mut up = parent;
            while let Some(i) = up {
                let ancestor: &Node = &nodes[i];
                animate &= !ancestor.name.eq_ignore_ascii_case(&name);
                up = ancestor.parent;
            }
            nodes.push(Node {
                gltf_index: n.index(),
                name,
                parent,
                animate,
                local: local(&n),
                shapes,
            });
            let children: Vec<_> = n.children().collect();
            stack.extend(children.into_iter().rev().map(|c| (Some(index), c)));
        }
        // P3 uses the visible mesh for pawn collision only when the asset has no physics records.
        if !has_physics {
            for (i, m) in render {
                nodes[i]
                    .shapes
                    .push(("render".into(), mesh(&doc, blob, m)?));
            }
        }
        let mut children = nodes.iter().filter(|n| n.parent == Some(0));
        let attachment_root = match (children.next(), children.next()) {
            (Some(child), None) if nodes.iter().filter(|n| n.parent.is_none()).count() == 1 => {
                root * child.local
            }
            _ => root,
        };
        Ok(Self {
            nodes,
            root,
            attachment_root,
        })
    }
}
fn local(n: &gltf::Node) -> M {
    M::from_cols_array_2d(&n.transform().matrix().map(|col| col.map(f64::from)))
}
pub(crate) fn mesh(doc: &Document, blob: &[u8], index: usize) -> Result<Faces> {
    let mut faces = vec![];
    for p in doc
        .meshes()
        .nth(index)
        .context("invalid physics mesh index")?
        .primitives()
    {
        ensure!(
            p.mode() == gltf::mesh::Mode::Triangles,
            "invalid physics topology"
        );
        let read = p.reader(|b| if b.index() == 0 { Some(blob) } else { None });
        let vertices: Vec<_> = read
            .read_positions()
            .context("missing physics POSITION")?
            .map(|v| V::from_array(v.map(f64::from)))
            .collect();
        let indices: Vec<_> = read
            .read_indices()
            .context("missing physics indices")?
            .into_u32()
            .collect();
        ensure!(indices.len().is_multiple_of(3), "incomplete triangle");
        for t in indices.chunks_exact(3) {
            let vertex = |i: u32| {
                vertices
                    .get(i as usize)
                    .copied()
                    .context("invalid physics vertex")
            };
            faces.push([vertex(t[0])?, vertex(t[1])?, vertex(t[2])?]);
        }
    }
    Ok(faces)
}
pub(crate) fn shape(s: &J, mesh: impl FnOnce(usize) -> Result<Faces>) -> Result<Faces> {
    let kind = string(s, "kind")?;
    if kind == "trimesh" {
        if let Some(i) = s["mesh"].as_u64() {
            return mesh(i.try_into()?);
        }
        let vertices = arr(&s["vertices"])
            .iter()
            .map(vector)
            .collect::<Result<Vec<_>>>()?;
        return arr(&s["triangles"])
            .iter()
            .map(|t| {
                let [a, b, c]: [usize; 3] = serde_json::from_value(t.clone())?;
                let v = |i| vertices.get(i).copied().context("bad grid index");
                Ok([v(a)?, v(b)?, v(c)?])
            })
            .collect();
    }
    let c = vector(&s["center"])?;
    let mut faces = vec![];
    let mut quad = |a, b, c, d| faces.extend([[a, b, c], [a, c, d]]);
    if kind == "box" {
        let h = vector(&s["half_size"])?;
        let axes: [[f64; 3]; 3] = serde_json::from_value(s["axes"].clone())?;
        let [u, v, w] = axes.map(V::from_array);
        let p = |x: f64, y: f64, z: f64| c + u * (x * h.x) + v * (y * h.y) + w * (z * h.z);
        for sign in [-1., 1.] {
            quad(
                p(sign, -1., -1.),
                p(sign, 1., -1.),
                p(sign, 1., 1.),
                p(sign, -1., 1.),
            );
            quad(
                p(-1., sign, -1.),
                p(1., sign, -1.),
                p(1., sign, 1.),
                p(-1., sign, 1.),
            );
            quad(
                p(-1., -1., sign),
                p(1., -1., sign),
                p(1., 1., sign),
                p(-1., 1., sign),
            );
        }
    } else {
        // Same 16 segments and four rings per hemisphere as FSCMeshes::PhysicsShapeTriangles.
        use std::f64::consts::{FRAC_PI_2, TAU};
        let r = number(s, "radius")?;
        ensure!(r > 0., "invalid physics radius");
        let axis = if kind == "sphere" {
            V::Z
        } else {
            vector(&s["axis"])?.try_normalize().context("zero axis")?
        };
        let seed = if axis.z.abs() > axis.x.abs() && axis.z.abs() > axis.y.abs() {
            V::X
        } else {
            V::Z
        };
        let u = (seed - axis * seed.dot(axis)).normalize();
        let v = u.cross(axis);
        let profile = match kind {
            "sphere" => (0..=8)
                .map(|i| {
                    let a = FRAC_PI_2 * f64::from(i) / 4.;
                    (r * a.sin(), -r * a.cos())
                })
                .collect(),
            "cylinder" => {
                let h = number(s, "half_height")?;
                vec![(0., -h), (r, -h), (r, h), (0., h)]
            }
            "capsule" => {
                let h = number(s, "half_height")?;
                (0..=4)
                    .map(|i| {
                        let a = FRAC_PI_2 * f64::from(i) / 4.;
                        (r * a.sin(), -h - r * a.cos())
                    })
                    .chain((0..=4).map(|i| {
                        let a = FRAC_PI_2 * f64::from(i) / 4.;
                        (r * a.cos(), h + r * a.sin())
                    }))
                    .collect()
            }
            _ => bail!("unknown physics shape {kind}"),
        };
        for ring in profile.windows(2) {
            let point = |(radius, height): (f64, f64), i: u32| {
                let a = TAU * f64::from(i % 16) / 16.;
                c + axis * height + (u * a.cos() + v * a.sin()) * radius
            };
            for i in 0..16 {
                quad(
                    point(ring[0], i),
                    point(ring[0], i + 1),
                    point(ring[1], i + 1),
                    point(ring[1], i),
                );
            }
        }
    }
    Ok(faces)
}
pub(super) fn bake(faces: &[[V; 3]], world: M) -> Result<Vec<Triangle>> {
    let mut out = Vec::with_capacity(faces.len());
    for face in faces {
        let [a, b, c] = face.map(|p| quant(world.transform_point3(p), 1000.));
        let t = [a?, b?, c?];
        let [a, b, c] = t.map(|p| V::from_array(p.map(f64::from)));
        if (a - b).cross(c - b) != V::ZERO {
            out.push(t);
        }
    }
    Ok(out)
}
