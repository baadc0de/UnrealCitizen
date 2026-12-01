//! The Hurston surface mesh (WP-F10 §7): a presentation mesh of a body's elevation map around a world frame, written as
//! binary glTF. Archive-free: it reads a bundle's `world` and `terrain` sections only. **Not collision:** F7's clearance
//! samples the `terrain` section through `uc_rules::terrain`; nothing reads this mesh's geometry for a rule.
//!
//! - **Resolution.** The frame is a world-section frame named by its structured path below the system root (the root
//!   segment, `frames[0].path`, is prepended); its parent chain (the frame itself included) must reach exactly one
//!   `Body` frame that has a `terrain` section. The radius is that body's world `Body` record's `terrain_radius_um`.
//! - **Centre.** The texel containing the direction of the frame's origin in the body frame (`uc_rules::terrain::texel`).
//! - **Vertices.** For each texel `(c, r)` with `|c − c₀| ≤ n` and `|r − r₀| ≤ n` (a row outside `[0, H)` is refused: the
//!   window must not reach a pole; columns wrap modulo `W` for the sample and stay unwrapped for the geometry, so the
//!   grid is contiguous across the seam): `u = (c + ½)/W`, `v = (r + ½)/H`, `λ = 2πu`, `φ = π(½ − v)`, Cry direction
//!   `d = (cos φ cos λ, cos φ sin λ, sin φ)` (the exact inverse of N7's projection at the texel centre), pack direction
//!   `K d = (d_y, d_x, d_z)`, point `p_body = (R + h) · K d`, `h` from `uc_rules::terrain::height_um`.
//! - **Into the frame.** The world links from the body down to the frame (`p_parent = T + R(q) p_child`, F3 §6) composed
//!   in `f64` from the exact `i64` translations and the canonical quaternions; `p_frame = R_totalᵀ (p_body − T_total)`,
//!   subtracting before rotating, so vertices are small numbers near the frame origin.
//! - **To glTF.** The pack writer maps glTF scene coordinates to the pack by `C = canonical()` (`sim_pack.rs`, columns
//!   `(Y, Z, −X)`): `p_pack = C p_gltf`. So the mesh is written as `p_gltf = C⁻¹ p_pack = (p_y, p_z, −p_x)` metres, then
//!   `f32`. `det C = −1`: the winding is decided after the mapping, each triangle counter-clockwise seen from outside the
//!   body (glTF's front face). Per-vertex normals are the area-weighted average of the adjacent faces'.
use crate::sim_pack::uc_pack::{self, Body as SectionBody, Bundle};
use anyhow::{Context, Result, bail, ensure};
use uc_pack::world::{Frame, FrameKind, Segment, World, path_id};

/// The largest half-width `n` of the window (texels from the centre), WP-F10 §2.
pub const MAX_TEXELS: u32 = 64;

/// A rigid transform in `f64`: `p_parent = t + r · p_child`, translations in micrometres, `r` row-major.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Rigid64 {
    pub t_um: [f64; 3],
    pub r: [[f64; 3]; 3],
}
impl Rigid64 {
    pub const IDENTITY: Rigid64 = Rigid64 { t_um: [0.0; 3], r: [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]] };
    /// A world frame's link to its parent: the exact `i64` translation as `f64`, the canonical quaternion's rotation.
    pub fn of_frame(f: &Frame) -> Rigid64 {
        Rigid64 { t_um: f.translation_um.map(|v| v as f64), r: quat_matrix(f.orientation) }
    }
    /// `self ∘ child`: `child` maps C into B, `self` maps B into A.
    pub fn then(self, child: Rigid64) -> Rigid64 {
        let rt = mul_v(&self.r, child.t_um);
        Rigid64 { t_um: std::array::from_fn(|i| self.t_um[i] + rt[i]), r: mul_m(&self.r, &child.r) }
    }
    /// `t + r p`.
    pub fn point(&self, p: [f64; 3]) -> [f64; 3] {
        let rp = mul_v(&self.r, p);
        std::array::from_fn(|i| self.t_um[i] + rp[i])
    }
    /// `rᵀ (p − t)`: subtracted first, then rotated.
    pub fn inverse_point(&self, p: [f64; 3]) -> [f64; 3] {
        let d: [f64; 3] = std::array::from_fn(|i| p[i] - self.t_um[i]);
        std::array::from_fn(|j| (0..3).map(|i| self.r[i][j] * d[i]).sum())
    }
    /// The rotation as a quaternion `(x, y, z, w)` (unit, `w ≥ 0`), for callers that place a level by it.
    pub fn quaternion(&self) -> [f64; 4] {
        let m = &self.r;
        let trace = m[0][0] + m[1][1] + m[2][2];
        let q = if trace > 0.0 {
            let s = (trace + 1.0).sqrt() * 2.0;
            [(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s]
        } else if m[0][0] > m[1][1] && m[0][0] > m[2][2] {
            let s = (1.0 + m[0][0] - m[1][1] - m[2][2]).sqrt() * 2.0;
            [0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s]
        } else if m[1][1] > m[2][2] {
            let s = (1.0 + m[1][1] - m[0][0] - m[2][2]).sqrt() * 2.0;
            [(m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s]
        } else {
            let s = (1.0 + m[2][2] - m[0][0] - m[1][1]).sqrt() * 2.0;
            [(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s]
        };
        let n = q.iter().map(|c| c * c).sum::<f64>().sqrt();
        let sign = if q[3] < 0.0 { -1.0 } else { 1.0 };
        q.map(|c| sign * c / n)
    }
}
/// The rotation matrix of F4's quaternion `(x, y, z, w)` at 2³⁰, divided by its actual `q·q` (row 5's formula in `f64`).
pub fn quat_matrix(q: [i32; 4]) -> [[f64; 3]; 3] {
    let [x, y, z, w] = q.map(f64::from);
    let n = x * x + y * y + z * z + w * w;
    [
        [(w * w + x * x - y * y - z * z) / n, 2.0 * (x * y - w * z) / n, 2.0 * (x * z + w * y) / n],
        [2.0 * (x * y + w * z) / n, (w * w - x * x + y * y - z * z) / n, 2.0 * (y * z - w * x) / n],
        [2.0 * (x * z - w * y) / n, 2.0 * (y * z + w * x) / n, (w * w - x * x - y * y + z * z) / n],
    ]
}
fn mul_v(m: &[[f64; 3]; 3], v: [f64; 3]) -> [f64; 3] {
    std::array::from_fn(|i| m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2])
}
fn mul_m(a: &[[f64; 3]; 3], b: &[[f64; 3]; 3]) -> [[f64; 3]; 3] {
    std::array::from_fn(|i| std::array::from_fn(|j| (0..3).map(|k| a[i][k] * b[k][j]).sum()))
}

/// The one `world` section of a bundle.
pub fn world_of(bundle: &Bundle) -> Result<&World> {
    let worlds: Vec<&World> =
        bundle.sections.iter().filter_map(|s| if let SectionBody::World(w) = &s.body { Some(w) } else { None }).collect();
    match worlds.as_slice() {
        [w] => Ok(w),
        _ => bail!("the bundle holds {} world sections, not one", worlds.len()),
    }
}
/// A frame's index from its structured path below the system root (the root segment prepended), compared segment by
/// segment; kept frames only.
pub fn frame_index(world: &World, below_root: &[Segment]) -> Result<u32> {
    let root = &world.frames.first().context("a world without frames")?.path;
    let mut path = root.clone();
    path.extend(below_root.iter().cloned());
    let found: Vec<usize> = world.frames.iter().enumerate().filter(|(_, f)| f.path == path).map(|(i, _)| i).collect();
    match found.as_slice() {
        [i] => Ok(*i as u32),
        [] => bail!("{} is not a frame of the world section", path_id(&path)),
        _ => bail!("{} names {} frames of the world section", path_id(&path), found.len()),
    }
}
/// The link from `ancestor` down to `descendant` (`p_ancestor = t + r p_descendant`), composed outermost first; refused
/// when `ancestor` is not on `descendant`'s parent chain.
pub fn link(world: &World, ancestor: u32, descendant: u32) -> Result<Rigid64> {
    let mut chain = Vec::new();
    let mut at = descendant;
    while at != ancestor {
        let f = world.frames.get(at as usize).with_context(|| format!("frame {at} out of range"))?;
        chain.push(at);
        at = f.parent.with_context(|| format!("frame {ancestor} is not an ancestor of frame {descendant}"))?;
    }
    Ok(chain.iter().rev().fold(Rigid64::IDENTITY, |acc, &i| acc.then(Rigid64::of_frame(&world.frames[i as usize]))))
}

/// What the command resolved, and the centre vertex as written (the archive test and the prep log read these).
#[derive(Clone, Debug, PartialEq)]
pub struct Info {
    pub frame: u32,
    pub body: u32,
    pub body_id: String,
    pub width: u32,
    pub height: u32,
    pub radius_um: i64,
    pub texels: u32,
    pub centre: (u32, u32),
    pub centre_sample: u16,
    pub centre_height_um: i64,
    /// The centre vertex in the frame, pack basis, metres (`f64`, before the glTF mapping).
    pub centre_vertex_m: [f64; 3],
    /// The centre vertex's distance from the body centre, metres, recomputed from the frame-space vertex.
    pub centre_distance_m: f64,
    /// The frame origin's position in the body frame, metres.
    pub frame_origin_body_m: [f64; 3],
}
/// A terrain patch in the frame: positions in the pack basis (metres, `f64`), triangles indexing them.
#[derive(Clone, Debug)]
pub struct Patch {
    pub info: Info,
    pub positions_m: Vec<[f64; 3]>,
    /// Triangles, already wound counter-clockwise from outside the body in glTF coordinates.
    pub triangles: Vec<[u32; 3]>,
    /// The body centre in the frame, pack basis, metres (the winding reference).
    pub body_centre_m: [f64; 3],
}

/// The pack direction of texel `(c, r)`'s centre (`c` unwrapped), the exact inverse of N7's projection there.
pub fn texel_direction(width: u32, height: u32, c: i64, r: i64) -> [f64; 3] {
    let u = (c as f64 + 0.5) / f64::from(width);
    let v = (r as f64 + 0.5) / f64::from(height);
    let lambda = 2.0 * std::f64::consts::PI * u;
    let phi = std::f64::consts::PI * (0.5 - v);
    let d = [phi.cos() * lambda.cos(), phi.cos() * lambda.sin(), phi.sin()];
    // K: Cry (x, y, z) → pack (y, x, z).
    [d[1], d[0], d[2]]
}

/// Resolve the frame and its body, and compute the `(2n+1)²` vertices and the triangles.
pub fn patch(bundle: &Bundle, frame_below_root: &[Segment], texels: u32) -> Result<Patch> {
    ensure!((1..=MAX_TEXELS).contains(&texels), "texels {texels} is not 1 to {MAX_TEXELS}");
    let world = world_of(bundle)?;
    let frame = frame_index(world, frame_below_root)?;
    // The parent chain, the frame itself included: exactly one Body frame with a terrain section.
    let mut chain = vec![frame];
    while let Some(p) = world.frames[*chain.last().unwrap() as usize].parent {
        chain.push(p);
    }
    let terrain_of = |i: u32| {
        bundle.sections.iter().find_map(|s| match &s.body {
            SectionBody::Terrain(t) if t.body == world.frames[i as usize].path => Some(t),
            _ => None,
        })
    };
    let bodies: Vec<u32> = chain.iter().copied().filter(|&i| world.frames[i as usize].kind == FrameKind::Body).collect();
    ensure!(!bodies.is_empty(), "{} has no body frame on its parent chain", path_id(&world.frames[frame as usize].path));
    let with_terrain: Vec<u32> = bodies.iter().copied().filter(|&i| terrain_of(i).is_some()).collect();
    let body = match with_terrain.as_slice() {
        [b] => *b,
        [] => bail!(
            "no body frame on the parent chain of {} has a terrain section (bodies: {})",
            path_id(&world.frames[frame as usize].path),
            bodies.iter().map(|&b| path_id(&world.frames[b as usize].path)).collect::<Vec<_>>().join(", ")
        ),
        _ => bail!("{} body frames with a terrain section on the parent chain, not one", with_terrain.len()),
    };
    let terrain = terrain_of(body).unwrap();
    let record = world.bodies.iter().find(|b| b.frame == body).context("the body frame has no Body record")?;
    let radius_um = record.terrain_radius_um;
    ensure!(radius_um > 0, "the body's terrain radius is not positive");
    let (w, h) = (terrain.width, terrain.height);
    let body_from_frame = link(world, body, frame)?;
    let origin = body_from_frame.t_um;
    let (c0, r0) = uc_rules::terrain::texel(w, h, origin).context("the frame's origin is at the body centre")?;
    let n = i64::from(texels);
    let (c0, r0) = (i64::from(c0), i64::from(r0));
    ensure!(
        r0 - n >= 0 && r0 + n < i64::from(h),
        "the window rows {}..={} reach a pole (the raster has rows 0..{h})",
        r0 - n,
        r0 + n
    );
    let side = (2 * n + 1) as usize;
    let mut positions_m = Vec::with_capacity(side * side);
    let mut centre = None;
    for r in r0 - n..=r0 + n {
        for c in c0 - n..=c0 + n {
            let col = c.rem_euclid(i64::from(w)) as usize;
            let sample = terrain.samples[r as usize * w as usize + col];
            let h_um = uc_rules::terrain::height_um(sample, terrain.negative_offset.si, terrain.scale_h.si)
                .context("a height out of range")?;
            let d = texel_direction(w, h, c, r);
            // A radius the pack's ranges allow can still overflow with its height (review r1): checked, and positive.
            let r_um = radius_um
                .checked_add(h_um)
                .filter(|&r| r > 0)
                .with_context(|| format!("texel ({c}, {r}): the surface radius {radius_um} + {h_um} µm is not a positive i64"))?;
            let s = r_um as f64;
            let p_body = d.map(|v| s * v);
            let p = body_from_frame.inverse_point(p_body).map(|v| v / 1e6);
            if (c, r) == (c0, r0) {
                centre = Some((sample, h_um, p));
            }
            positions_m.push(p);
        }
    }
    let body_centre_m = body_from_frame.inverse_point([0.0; 3]).map(|v| v / 1e6);
    // Two triangles per quad, the diagonal from (c, r) to (c+1, r+1), wound in glTF coordinates (C⁻¹ has det −1):
    // counter-clockwise seen from outside the body, judged on the reference sphere so relief never decides it.
    let sphere = |c: i64, r: i64| {
        let d = texel_direction(w, h, c, r);
        gltf(body_from_frame.inverse_point(d.map(|v| v * radius_um as f64)).map(|v| v / 1e6))
    };
    let centre_gltf = gltf(body_centre_m);
    let index = |c: i64, r: i64| ((r - (r0 - n)) * (2 * n + 1) + (c - (c0 - n))) as u32;
    let mut triangles = Vec::with_capacity((side - 1) * (side - 1) * 2);
    for r in r0 - n..r0 + n {
        for c in c0 - n..c0 + n {
            for tri in [[(c, r), (c + 1, r), (c + 1, r + 1)], [(c, r), (c + 1, r + 1), (c, r + 1)]] {
                let [a, b, d] = tri.map(|(c, r)| sphere(c, r));
                let normal = cross(sub(b, a), sub(d, a));
                let outward = sub(a, centre_gltf);
                let ids = tri.map(|(c, r)| index(c, r));
                triangles.push(if dot(normal, outward) > 0.0 { ids } else { [ids[0], ids[2], ids[1]] });
            }
        }
    }
    let (centre_sample, centre_height_um, centre_vertex_m) = centre.unwrap();
    let centre_distance_m = {
        let p = body_from_frame.point(centre_vertex_m.map(|v| v * 1e6));
        (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]).sqrt() / 1e6
    };
    Ok(Patch {
        info: Info {
            frame,
            body,
            body_id: path_id(&world.frames[body as usize].path),
            width: w,
            height: h,
            radius_um,
            texels,
            centre: (c0 as u32, r0 as u32),
            centre_sample,
            centre_height_um,
            centre_vertex_m,
            centre_distance_m,
            frame_origin_body_m: origin.map(|v| v / 1e6),
        },
        positions_m,
        triangles,
        body_centre_m,
    })
}

/// `C⁻¹ p_pack = (p_y, p_z, −p_x)`: pack basis to glTF scene coordinates.
pub fn gltf(p: [f64; 3]) -> [f64; 3] {
    [p[1], p[2], -p[0]]
}
fn sub(a: [f64; 3], b: [f64; 3]) -> [f64; 3] {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}
fn cross(a: [f64; 3], b: [f64; 3]) -> [f64; 3] {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}
fn dot(a: [f64; 3], b: [f64; 3]) -> f64 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}

/// glTF positions (`f64`, before `f32`) and the per-vertex normals: area-weighted averages of the adjacent faces'
/// normals in glTF coordinates, normalised.
pub fn gltf_vertices(patch: &Patch) -> (Vec<[f64; 3]>, Vec<[f64; 3]>) {
    let positions: Vec<[f64; 3]> = patch.positions_m.iter().map(|&p| gltf(p)).collect();
    let mut normals = vec![[0.0f64; 3]; positions.len()];
    for t in &patch.triangles {
        let [a, b, c] = t.map(|i| positions[i as usize]);
        let n = cross(sub(b, a), sub(c, a));
        for &i in t {
            for k in 0..3 {
                normals[i as usize][k] += n[k];
            }
        }
    }
    for n in &mut normals {
        let l = dot(*n, *n).sqrt();
        if l > 0.0 {
            *n = n.map(|v| v / l);
        }
    }
    (positions, normals)
}

/// A binary glTF 2.0 file of one mesh: `POSITION` and `NORMAL` (`f32`), `u32` indices, one node at the root.
pub fn write_glb(positions: &[[f64; 3]], normals: Option<&[[f64; 3]]>, triangles: &[[u32; 3]], name: &str) -> Result<Vec<u8>> {
    ensure!(!positions.is_empty() && !triangles.is_empty(), "an empty mesh");
    ensure!(normals.is_none_or(|n| n.len() == positions.len()), "one normal per position");
    let to_f32 = |p: &[f64; 3]| -> Result<[f32; 3]> {
        let v = p.map(|c| c as f32);
        ensure!(v.iter().all(|c| c.is_finite()), "a coordinate outside f32");
        Ok(v)
    };
    let pos32: Vec<[f32; 3]> = positions.iter().map(to_f32).collect::<Result<_>>()?;
    let mut bin = Vec::new();
    let mut min = [f32::INFINITY; 3];
    let mut max = [f32::NEG_INFINITY; 3];
    for p in &pos32 {
        for k in 0..3 {
            min[k] = min[k].min(p[k]);
            max[k] = max[k].max(p[k]);
            bin.extend_from_slice(&p[k].to_le_bytes());
        }
    }
    let pos_len = bin.len();
    let nrm_len = if let Some(normals) = normals {
        for n in normals {
            for c in to_f32(n)? {
                bin.extend_from_slice(&c.to_le_bytes());
            }
        }
        bin.len() - pos_len
    } else {
        0
    };
    let idx_offset = bin.len();
    for t in triangles {
        for &i in t {
            ensure!((i as usize) < positions.len(), "an index outside the positions");
            bin.extend_from_slice(&i.to_le_bytes());
        }
    }
    let idx_len = bin.len() - idx_offset;
    while bin.len() % 4 != 0 {
        bin.push(0);
    }
    let count = positions.len();
    let mut attributes = serde_json::json!({ "POSITION": 0 });
    let mut accessors = vec![serde_json::json!({
        "bufferView": 0, "componentType": 5126, "count": count, "type": "VEC3",
        "min": min.map(f64::from), "max": max.map(f64::from)
    })];
    let mut views = vec![serde_json::json!({ "buffer": 0, "byteOffset": 0, "byteLength": pos_len, "target": 34962 })];
    if nrm_len > 0 {
        attributes["NORMAL"] = 1.into();
        accessors.push(serde_json::json!({ "bufferView": 1, "componentType": 5126, "count": count, "type": "VEC3" }));
        views.push(serde_json::json!({ "buffer": 0, "byteOffset": pos_len, "byteLength": nrm_len, "target": 34962 }));
    }
    let index_view = views.len();
    accessors.push(serde_json::json!({
        "bufferView": index_view, "componentType": 5125, "count": triangles.len() * 3, "type": "SCALAR"
    }));
    views.push(serde_json::json!({ "buffer": 0, "byteOffset": idx_offset, "byteLength": idx_len, "target": 34963 }));
    let json = serde_json::json!({
        "asset": { "version": "2.0", "generator": "scviewer terrain-mesh (WP-F10)" },
        "scene": 0,
        "scenes": [ { "nodes": [0] } ],
        "nodes": [ { "mesh": 0, "name": name } ],
        "meshes": [ { "name": name, "primitives": [ { "attributes": attributes, "indices": accessors.len() - 1, "mode": 4 } ] } ],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [ { "byteLength": bin.len() } ]
    });
    let mut text = serde_json::to_vec(&json)?;
    while text.len() % 4 != 0 {
        text.push(b' ');
    }
    let total = 12 + 8 + text.len() + 8 + bin.len();
    let mut out = Vec::with_capacity(total);
    out.extend_from_slice(b"glTF");
    out.extend_from_slice(&2u32.to_le_bytes());
    out.extend_from_slice(&u32::try_from(total)?.to_le_bytes());
    out.extend_from_slice(&u32::try_from(text.len())?.to_le_bytes());
    out.extend_from_slice(b"JSON");
    out.extend_from_slice(&text);
    out.extend_from_slice(&u32::try_from(bin.len())?.to_le_bytes());
    out.extend_from_slice(b"BIN\0");
    out.extend_from_slice(&bin);
    Ok(out)
}

/// The patch as a binary glTF file.
pub fn glb(patch: &Patch) -> Result<Vec<u8>> {
    let (positions, normals) = gltf_vertices(patch);
    write_glb(&positions, Some(&normals), &patch.triangles, "terrain")
}

/// The basis witness (§7): three markers written by the same glTF writer, each a small triangle whose centroid is 1 m
/// along pack `+X`, `+Y`, `+Z` (in that order). Imported by the environments' importer they must land at
/// `(100, 0, 0)`, `(0, 100, 0)` and `(0, 0, 100)` cm.
pub fn basis_witness() -> Result<Vec<u8>> {
    let mut positions = Vec::new();
    let mut triangles = Vec::new();
    for axis in 0..3 {
        let (u, v) = ((axis + 1) % 3, (axis + 2) % 3);
        let mut p = [0.0; 3];
        p[axis] = 1.0;
        let mut a = p;
        a[u] += 0.01;
        let mut b = p;
        b[v] += 0.01;
        let mut c = p;
        c[u] -= 0.01;
        c[v] -= 0.01;
        let base = positions.len() as u32;
        positions.extend([a, b, c].map(gltf));
        triangles.push([base, base + 1, base + 2]);
    }
    write_glb(&positions, None, &triangles, "basis_witness")
}

/// Parse the `--frame` argument: the definition's structured path (`[{"kind", "name", "occurrence"}, …]`), unknown keys
/// refused.
pub fn parse_frame(text: &str) -> Result<Vec<Segment>> {
    #[derive(serde::Deserialize)]
    #[serde(deny_unknown_fields)]
    struct Seg {
        kind: uc_pack::world::SegmentKind,
        name: String,
        occurrence: u32,
    }
    let segs: Vec<Seg> = serde_json::from_str(text).context("--frame is not a JSON list of {kind, name, occurrence}")?;
    ensure!(!segs.is_empty(), "--frame is an empty path");
    Ok(segs.into_iter().map(|s| Segment { kind: s.kind, name: s.name, occurrence: s.occurrence }).collect())
}

#[cfg(test)]
#[path = "terrain_mesh_tests.rs"]
mod tests;
