//! Compile decomposed scene instances and their CryPhysics records into local millimetres.
mod geometry;
mod metadata;
mod motion;
use crate::{DecomposedOptions, Materials, Session};
use anyhow::{Context, Result, bail, ensure};
use geometry::{Asset, bake};
use glam::{DMat4 as M, DQuat as Q, DVec3 as V};
use serde_json::Value as J;
use std::{collections::BTreeMap, rc::Rc};
use uc_pack::{Aperture, Layer, Object, Pack, Point, Pose, PoseKind, Support, Triangle};
fn arr(v: &J) -> &[J] {
    v.as_array().map(Vec::as_slice).unwrap_or_default()
}
fn string<'a>(v: &'a J, k: &str) -> Result<&'a str> {
    v[k].as_str().with_context(|| format!("missing {k}"))
}
fn number(v: &J, k: &str) -> Result<f64> {
    v[k].as_f64().with_context(|| format!("missing {k}"))
}
fn vector(v: &J) -> Result<V> {
    Ok(V::from_array(serde_json::from_value(v.clone())?))
}
fn mat(v: &J) -> Result<M> {
    if v.is_null() {
        return Ok(M::IDENTITY);
    }
    Ok(M::from_cols_array_2d(&serde_json::from_value(v.clone())?))
}
fn basis(x: V, y: V, z: V) -> M {
    M::from_cols(x.extend(0.), y.extend(0.), z.extend(0.), glam::DVec4::W)
}
fn cry() -> M {
    basis(V::X, -V::Z, V::Y)
}
fn canonical() -> M {
    basis(V::Y, V::Z, -V::X)
}
fn quant(p: V, scale: f64) -> Result<Point> {
    let v = (p * scale).round();
    ensure!(
        v.is_finite()
            && v.min_element() >= f64::from(i32::MIN)
            && v.max_element() <= f64::from(i32::MAX),
        "frame coordinate outside v1 range"
    );
    Ok(v.to_array().map(|x| x as i32))
}
/// Input matrix maps Cry local metres to glTF scene metres; both ends of the pose use canonical axes.
fn transform(m: M) -> Result<uc_pack::Transform> {
    let p = canonical() * m * (canonical() * cry()).inverse();
    let [a, b, c] = [V::X, V::Y, V::Z].map(|v| quant(p.transform_vector3(v), 1e6));
    Ok(uc_pack::Transform {
        origin: quant(p.transform_point3(V::ZERO), 1000.)?,
        axes: [a?, b?, c?],
    })
}
fn pose(id: String, kind: PoseKind, m: Mount) -> Result<Pose> {
    let motion = m
        .open
        .map(|(aperture, open)| -> Result<_> {
            Ok(uc_pack::PoseMotion {
                aperture,
                open: transform(open)?,
                closed: transform(m.closed)?,
            })
        })
        .transpose()?;
    Ok(Pose {
        id,
        kind,
        initial: transform(m.initial())?,
        motion,
        dimensions_mm: None,
    })
}

/// A source frame can ride one independently controlled aperture. A nested door
/// starts in its parent's authored initial pose, then follows its own controls.
#[derive(Clone, Copy)]
struct Mount {
    closed: M,
    open: Option<(u32, M)>,
    starts_open: bool,
}
impl Mount {
    fn fixed(m: M) -> Self {
        Self {
            closed: m,
            open: None,
            starts_open: false,
        }
    }
    fn initial(self) -> M {
        if self.starts_open {
            self.open.map_or(self.closed, |(_, m)| m)
        } else {
            self.closed
        }
    }
    fn then(self, m: M) -> Self {
        Self {
            closed: self.closed * m,
            open: self.open.map(|(id, world)| (id, world * m)),
            ..self
        }
    }
}
#[derive(Clone)]
struct Instance {
    anchor: Mount,
    attachment_root: Option<Mount>,
    helpers: BTreeMap<String, Mount>,
}
type Placed = BTreeMap<(usize, String), Rc<Instance>>;
impl Instance {
    fn parent(&self, name: Option<&str>) -> (Mount, bool) {
        name.filter(|n| !n.is_empty())
            .and_then(|n| {
                self.helpers
                    .get(&n.to_ascii_lowercase())
                    .copied()
                    .or(self.attachment_root)
            })
            .map(|m| (m, true))
            .unwrap_or((self.anchor, false))
    }
}
/// The landing gear's aperture: its index, the retracted (closed) and landed (open) channels.
type Gear = (u32, motion::Keys, motion::Keys);
struct Builder<'a, F> {
    files: F,
    clips: &'a [J],
    assets: BTreeMap<String, Rc<Asset>>,
    pack: Pack,
    gear: Option<Gear>,
}
impl<'a, F: Fn(&str) -> Result<&'a [u8]>> Builder<'_, F> {
    fn place(
        &mut self,
        id: String,
        record: &J,
        parent: Mount,
        helper: bool,
        local: M,
        layer: Layer,
    ) -> Result<Instance> {
        let Some(path) = record["mesh_asset"].as_str() else {
            return Ok(Instance {
                anchor: parent.then(local),
                attachment_root: None,
                helpers: BTreeMap::new(),
            });
        };
        let asset = if let Some(asset) = self.assets.get(path) {
            asset.clone()
        } else {
            let asset = Rc::new(
                Asset::read((self.files)(path)?).with_context(|| format!("reading {path}"))?,
            );
            self.assets.insert(path.into(), asset.clone());
            asset
        };
        let anchor = parent.then(if helper {
            local * asset.root.inverse()
        } else {
            cry() * local * cry().inverse()
        });
        let mut instance = Instance {
            attachment_root: Some(anchor.then(asset.attachment_root)),
            anchor,
            helpers: BTreeMap::new(),
        };
        let door = &record["door"];
        // SOC placements identify a shared clip owner by source geometry. Loadout and
        // promoted children identify their controller by entity class.
        let owner = record["cgf_path"]
            .as_str()
            .map(|p| p.strip_prefix("Data/").unwrap_or(p))
            .or(record["entity_name"].as_str())
            .unwrap_or_default();
        let open_tag = door["transition_tag"]
            .as_str()
            .or(door["open_tag"].as_str());
        let close_tag = door["close_tag"]
            .as_str()
            .or_else(|| motion::clip(self.clips, owner, "Close").map(|_| "Close"));
        let clip = if door.is_object() || close_tag.is_some() {
            motion::clip(self.clips, owner, open_tag.unwrap_or("Open"))
        } else {
            None
        };
        let aperture = if door.is_object() || clip.is_some() {
            let index = self.pack.apertures.len().try_into()?;
            self.pack.apertures.push(Aperture {
                id: id.clone(),
                initial_open: door["is_opened"].as_bool(),
                open_tag: open_tag.or(clip.map(|_| "Open")).map(str::to_owned),
                close_tag: close_tag.map(str::to_owned),
            });
            Some(index)
        } else {
            None
        };
        let open = motion::channels(clip, &self.files, true)?;
        let close_clip = if door["transition_tag"].is_null() {
            close_tag.and_then(|tag| motion::clip(self.clips, owner, tag))
        } else {
            None
        };
        let closed = motion::channels(close_clip.or(clip), &self.files, close_clip.is_some())?;
        let mut worlds: Vec<Mount> = Vec::new();
        let binds =
            |keys: &motion::Keys| asset.nodes.iter().any(|node| keys.contains_key(&node.name));
        let driven = aperture.filter(|_| binds(&open));
        // An instance without a door of its own whose nodes the landing gear's clip binds follows the gear aperture.
        let gear = self.gear.take();
        let geared = gear
            .as_ref()
            .filter(|(_, _, landed)| aperture.is_none() && binds(landed));
        let (driven, open, closed, starts_open) = match geared {
            Some((index, retracted, landed)) => (Some(*index), landed, retracted, true),
            None => (
                driven,
                &open,
                &closed,
                door["is_opened"].as_bool() == Some(true),
            ),
        };
        let base = if aperture.is_some() {
            Mount::fixed(anchor.initial())
        } else {
            anchor
        };
        for node in &asset.nodes {
            let parent = node.parent.map(|i| worlds[i]).unwrap_or(base);
            let closed_m = parent.closed * motion::local(node, closed, path)?;
            let mount = if let Some(index) = driven {
                Mount {
                    closed: closed_m,
                    open: Some((
                        index,
                        parent.open.map_or(parent.closed, |(_, m)| m)
                            * motion::local(node, open, path)?,
                    )),
                    starts_open,
                }
            } else {
                parent.then(motion::local(node, closed, path)?)
            };
            worlds.push(mount);
            instance
                .helpers
                .entry(node.name.to_ascii_lowercase())
                .or_insert(mount);
            for (part, faces) in &node.shapes {
                let triangles = bake(faces, canonical() * closed_m)?;
                if triangles.is_empty() {
                    continue;
                }
                self.pack.objects.push(Object {
                    id: format!("{id}/{}:{}#{part}", node.gltf_index, node.name),
                    layer,
                    triangles,
                    aperture: aperture.or(mount.open.map(|(i, _)| i)),
                    open_triangles: mount
                        .open
                        .map(|(_, m)| bake(faces, canonical() * m))
                        .transpose()?,
                });
            }
        }
        self.gear = gear;
        if let Some(bone) = record.pointer("/seat/attachment/bone").and_then(J::as_str)
            && let Some(m) = instance.helpers.get(&bone.to_ascii_lowercase())
        {
            self.pack
                .poses
                .push(pose(format!("{id}/{bone}"), PoseKind::Seat, *m)?);
        }
        Ok(instance)
    }
}

/// Read a decomposed scene using package-root mesh paths and manifest-relative animation paths.
pub fn from_files<'a>(scene: &[u8], files: impl Fn(&str) -> Result<&'a [u8]>) -> Result<Pack> {
    Ok(assemble(scene, files, None)?.0)
}
fn assemble<'a>(
    scene: &[u8],
    files: impl Fn(&str) -> Result<&'a [u8]>,
    gears: Option<&J>,
) -> Result<(Pack, Placed)> {
    let scene: J = serde_json::from_slice(scene)?;
    ensure!(
        matches!(scene["version"].as_u64(), Some(1 | 2))
            && scene["export_kind"]
                .as_str()
                .is_some_and(|s| s.eq_ignore_ascii_case("decomposed")),
        "unknown scene format"
    );
    let root = &scene["root_entity"];
    let name = string(root, "entity_name")?;
    let mut b = Builder {
        files,
        clips: arr(&root["animations"]),
        assets: BTreeMap::new(),
        pack: Pack {
            frame: name.into(),
            objects: vec![],
            apertures: vec![],
            poses: vec![pose(name.into(), PoseKind::Frame, Mount::fixed(cry()))?],
            supports: vec![],
        },
        gear: None,
    };
    // The landing gear as an aperture (N6b): retracted at its reversible Deploy clip's first keys, landed at its last
    // keys with the Compress clip's last keys over them, as the prep step presents a parked ship (ASCVehicle::
    // RestOnLandingGear). A parked ship starts landed.
    if let Some(deploy) = motion::fragment_clip(b.clips, "Landing_Gear", "Deploy") {
        let retracted = motion::channels(Some(deploy), &b.files, false)?;
        let mut landed = motion::channels(Some(deploy), &b.files, true)?;
        if let Some(compress) = motion::fragment_clip(b.clips, "Landing_Gear", "Compress") {
            motion::layer(
                &mut landed,
                motion::channels(Some(compress), &b.files, true)?,
            );
        }
        let index = b.pack.apertures.len().try_into()?;
        b.pack.apertures.push(Aperture {
            id: format!("{name}/landing_gear"),
            initial_open: Some(true),
            open_tag: Some("Deploy".into()),
            close_tag: Some("Retract".into()),
        });
        b.gear = Some((index, retracted, landed));
    }
    let root_instance = b.place(
        name.into(),
        root,
        Mount::fixed(M::IDENTITY),
        false,
        M::IDENTITY,
        Layer::Hull,
    )?;
    if let Some(gears) = gears {
        metadata::supports(&mut b.pack, &root_instance, gears)?;
    }
    for (i, s) in arr(&root["physics_grid"]["shapes"]).iter().enumerate() {
        let faces = geometry::shape(s, |_| bail!("grid requires inline vertices"))?;
        b.pack.objects.push(Object {
            id: format!("{name}/grid/{i}"),
            layer: Layer::Grid,
            triangles: bake(&faces, canonical() * cry())?,
            aperture: None,
            open_triangles: None,
        });
    }
    let mut entities = BTreeMap::from([(name.to_ascii_lowercase(), root_instance.clone())]);
    entities.insert(String::new(), root_instance.clone());
    let mut ports = BTreeMap::new();
    let mut placed = Placed::new();
    for (i, c) in arr(&scene["children"]).iter().enumerate() {
        let path = arr(&c["port_path"]);
        let parent_path = path
            .split_last()
            .map(|(_, parents)| serde_json::to_string(parents))
            .transpose()?;
        let named = c["parent_entity_name"].as_str().unwrap_or_default();
        let parent = parent_path
            .and_then(|key| ports.get(&key))
            .or_else(|| entities.get(&named.to_ascii_lowercase()))
            .with_context(|| format!("unresolved parent {named} for child {i}"))?;
        let (parent, helper) = parent.parent(c["parent_node_name"].as_str());
        let entity = string(c, "entity_name")?;
        let instance = b.place(
            format!("child/{i}:{entity}"),
            c,
            parent,
            helper,
            mat(&c["local_transform_sc"])?,
            Layer::Deck,
        )?;
        if let (Some(interior), Some(guid)) = (
            c.pointer("/placement/interior").and_then(J::as_u64),
            c.pointer("/placement/entity_id").and_then(J::as_str),
        ) {
            placed.insert(
                (interior.try_into()?, guid.to_ascii_lowercase()),
                Rc::new(instance.clone()),
            );
        }
        if !path.is_empty() {
            ports.insert(serde_json::to_string(path)?, instance.clone());
        }
        entities.insert(entity.to_ascii_lowercase(), instance);
    }
    for (i, container) in arr(&scene["interiors"]).iter().enumerate() {
        let parent_name = container["parent_entity_name"].as_str().unwrap_or_default();
        let owner = entities
            .get(&parent_name.to_ascii_lowercase())
            .with_context(|| format!("unresolved parent {parent_name} for container {i}"))?;
        let (parent, helper) = owner.parent(container["parent_node_name"].as_str());
        let local = mat(&container["container_transform"])?;
        let anchor = parent.then(if helper {
            local
        } else {
            cry() * local * cry().inverse()
        });
        let frame = if helper { anchor } else { anchor.then(cry()) };
        let id = format!("interior/{i}:{}", string(container, "name")?);
        b.pack.poses.push(pose(id.clone(), PoseKind::Frame, frame)?);
        for (j, p) in arr(&container["placements"]).iter().enumerate() {
            let label = p["entity_name"]
                .as_str()
                .or(p["mesh_asset"].as_str())
                .unwrap_or_default();
            let attachment = &p["parent_attachment"];
            let attached = attachment["parent_entity_id"]
                .as_str()
                .and_then(|guid| placed.get(&(i, guid.to_ascii_lowercase())))
                .and_then(|instance| {
                    attachment["attachment_target"]
                        .as_str()
                        .and_then(|n| instance.helpers.get(&n.to_ascii_lowercase()))
                });
            let (parent, helper, local) = if let Some(m) = attached {
                (*m, true, metadata::offset(attachment)?)
            } else {
                (anchor, helper, mat(&p["transform"])?)
            };
            let instance = b.place(
                format!("{id}/{j}:{label}"),
                p,
                parent,
                helper,
                local,
                Layer::Deck,
            )?;
            if let Some(guid) = p["entity_id"].as_str() {
                placed.insert((i, guid.to_ascii_lowercase()), Rc::new(instance));
            }
        }
    }
    Ok((b.pack, placed))
}
pub fn export(session: &Session, source: &str) -> Result<Pack> {
    let mut options = DecomposedOptions::default();
    options.geometry.materials = Materials::None;
    options.geometry.lights = false;
    let environment = source.to_ascii_lowercase().ends_with(".socpak");
    let qualified;
    let source = if environment || source.contains('.') {
        source
    } else {
        qualified = format!("EntityClassDefinition.{source}");
        &qualified
    };
    let bytes = if environment {
        session
            .export_environment_decomposed_mem_cached(source, &options, None)?
            .value
    } else {
        session.export_entity_decomposed_mem(
            source
                .split_once('.')
                .context("expected entity record name")?
                .1,
            &options,
            None,
        )?
    };
    let mut files = BTreeMap::new();
    let mut scene = None;
    for entry in tar::Archive::new(bytes.as_slice()).entries()? {
        let entry = entry?;
        let path = entry.path()?.to_string_lossy().replace('\\', "/");
        let start = usize::try_from(entry.raw_file_position())?;
        let len = usize::try_from(entry.size())?;
        let data = bytes
            .get(start..start.checked_add(len).context("tar size overflow")?)
            .context("truncated package")?;
        if path.ends_with("/scene.json") {
            ensure!(scene.is_none(), "multiple manifests");
            scene = Some((path.clone(), data));
        }
        ensure!(files.insert(path, data).is_none(), "duplicate package path");
    }
    let (path, scene) = scene.context("no scene.json")?;
    let prefix = path.strip_suffix("scene.json").unwrap();
    let gears = if environment {
        None
    } else {
        metadata::gear_record(session, source)?
    };
    let (mut pack, placed) = assemble(
        scene,
        |p| {
            let key = p
                .split(['/', '\\'])
                .filter(|s| !s.is_empty())
                .collect::<Vec<_>>()
                .join("/");
            files
                .get(&key)
                .or_else(|| files.get(&format!("{prefix}{key}")))
                .copied()
                .with_context(|| format!("missing package file {p}"))
        },
        gears.as_ref(),
    )?;
    if environment {
        metadata::pads(session, source, &mut pack, &placed)?;
    }
    Ok(pack)
}

/// Resolve existing ancestors (including symlinks) before creating any output directories.
pub fn destination(path: &std::path::Path, cache: &std::path::Path) -> Result<std::path::PathBuf> {
    use std::path::{Component, Path, PathBuf};
    fn resolved(path: &Path) -> Result<PathBuf> {
        let absolute = std::path::absolute(path)?;
        ensure!(
            !absolute.components().any(|c| c == Component::ParentDir),
            "parent traversal in pack destination"
        );
        if absolute.try_exists()? {
            return Ok(absolute.canonicalize()?);
        }
        if std::fs::symlink_metadata(&absolute).is_ok() {
            bail!("unresolved link in output path");
        }
        let parent = absolute.parent().context("missing output root")?;
        Ok(resolved(parent)?.join(absolute.file_name().context("missing output name")?))
    }
    let path = resolved(path)?;
    ensure!(
        [resolved(Path::new("out"))?, resolved(cache)?]
            .iter()
            .any(|root| path != *root && path.starts_with(root)),
        "pack destination must be under ./out/ or the cache"
    );
    Ok(path)
}
/// Atomically install the entire encoded pack under a game-derived output root.
pub fn publish(
    path: &std::path::Path,
    cache: &std::path::Path,
    pack: &Pack,
) -> Result<(uc_pack::Digest, usize)> {
    use std::io::Write;
    let path = destination(path, cache)?;
    let bytes = pack.encode()?;
    let digest = uc_pack::Digest::from_bytes(bytes[bytes.len() - 32..].try_into()?);
    let parent = path.parent().context("missing destination directory")?;
    std::fs::create_dir_all(parent)?;
    let mut file = tempfile::NamedTempFile::new_in(parent)?;
    file.write_all(&bytes)?;
    file.persist(path)?;
    Ok((digest, bytes.len()))
}
