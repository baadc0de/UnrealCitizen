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
/// The pack codec, for callers that hold no dependency of their own on it (the CLI).
pub use uc_pack;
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
/// A vehicle-wide clip aperture (the landing gear, a door or panel of the root itself): its index, its closed and open
/// channels (bound to every instance's nodes by name) and whether it starts open.
struct ClipAperture {
    index: u32,
    closed: motion::Keys,
    open: motion::Keys,
    starts_open: bool,
}
struct Builder<'a, F> {
    files: F,
    clips: &'a [J],
    assets: BTreeMap<String, Rc<Asset>>,
    pack: Pack,
    clip_apertures: Vec<ClipAperture>,
    /// A seat's port path (JSON) -> the SeatState tag its empty pose plays (Deploy or Retract).
    seat_rest: BTreeMap<String, String>,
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
        // One reversible clip can carry both Open and Close: the game closes it by playing it backwards to its first frame.
        let close_clip = if door["transition_tag"].is_null() {
            close_tag
                .and_then(|tag| motion::clip(self.clips, owner, tag))
                .filter(|c| !clip.is_some_and(|open| std::ptr::eq(open, *c)))
        } else {
            None
        };
        let closed = motion::channels(close_clip.or(clip), &self.files, close_clip.is_some())?;
        let mut worlds: Vec<Mount> = Vec::new();
        let driven =
            aperture.filter(|_| asset.nodes.iter().any(|node| open.contains_key(&node.name)));
        let starts_open = door["is_opened"].as_bool() == Some(true);
        // Without a door of its own, an instance's nodes follow the vehicle-wide clip apertures (the landing gear, the
        // root's own doors and panels) that key them, node by node; an unkeyed node rides its parent.
        let clip_apertures = std::mem::take(&mut self.clip_apertures);
        // An empty seat rests as the seat runtime presents it (SCSeatRuntime: its SeatState fragment played to Deploy when
        // the entrance skips deploying, else to Retract), at that clip's last keys.
        // The clips are chosen as the runtime chooses them (`motion::fragment_play`: the SeatState fragment only, the seat's
        // own clips first, one option, each at the end its speed reaches).
        let rest_tag = serde_json::to_string(&record["port_path"])
            .ok()
            .and_then(|port| self.seat_rest.get(&port))
            .cloned();
        let mut none = motion::Keys::new();
        if let Some(tag) = rest_tag {
            let binds = |c: &J| {
                motion::channels(Some(c), &self.files, true)
                    .is_ok_and(|keys| asset.nodes.iter().any(|n| keys.contains_key(&n.name)))
            };
            for (clip, last) in motion::fragment_play(self.clips, owner, "SeatState", &tag, binds) {
                motion::layer(&mut none, motion::channels(Some(clip), &self.files, last)?);
            }
        }
        let base = if aperture.is_some() {
            Mount::fixed(anchor.initial())
        } else {
            anchor
        };
        for node in &asset.nodes {
            let parent = node.parent.map(|i| worlds[i]).unwrap_or(base);
            let own = clip_apertures
                .iter()
                .filter(|_| aperture.is_none())
                .find(|c| c.open.contains_key(&node.name));
            let (closed_keys, mount_open) = match (driven, own) {
                (Some(index), _) => (&closed, Some((index, &open, starts_open))),
                (None, Some(c)) => (&c.closed, Some((c.index, &c.open, c.starts_open))),
                (None, None) => (if aperture.is_some() { &closed } else { &none }, None),
            };
            let closed_m = parent.closed * motion::local(node, closed_keys, path)?;
            let mount = if let Some((index, keys, starts_open)) = mount_open {
                Mount {
                    closed: closed_m,
                    open: Some((
                        index,
                        parent.open.map_or(parent.closed, |(_, m)| m)
                            * motion::local(node, keys, path)?,
                    )),
                    starts_open,
                }
            } else {
                parent.then(motion::local(node, closed_keys, path)?)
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
        self.clip_apertures = clip_apertures;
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
        clip_apertures: vec![],
        seat_rest: BTreeMap::new(),
    };
    // The landing gear as an aperture (N6b), open as the prep step presents a parked ship (ASCVehicle::RestOnLandingGear):
    // every clip whose Landing_Gear fragment carries Compress, merged by name as the importer merges clips, at its last
    // keys, layered in order. Closed is the rest pose. A parked ship starts landed.
    let gear_clips = motion::fragment_names(b.clips, "Landing_Gear", "Compress");
    if !gear_clips.is_empty() {
        let mut landed = motion::Keys::new();
        for clip_name in &gear_clips {
            for clip in b
                .clips
                .iter()
                .filter(|c| motion::name(c) == Some(clip_name.as_str()))
            {
                motion::layer(&mut landed, motion::channels(Some(clip), &b.files, true)?);
            }
        }
        let index = b.pack.apertures.len().try_into()?;
        b.pack.apertures.push(Aperture {
            id: format!("{name}/Landing_Gear"),
            initial_open: Some(true),
            open_tag: Some("Compress".into()),
            close_tag: None,
        });
        b.clip_apertures.push(ClipAperture {
            index,
            closed: motion::Keys::new(),
            open: landed,
            starts_open: true,
        });
    }
    // The root's own doors and panels (N6b, the Golem's entry door and component panels): each fragment of a clip the
    // root entity owns that carries Open is an aperture `<root>/<fragment>`. Open is that clip's last keys; closed is a
    // separate Close clip's last keys, or the same clip's first keys when it carries both (played backwards to close).
    // They start closed, as the game spawns a door without data.
    // The root's own clips carry no owner in the decomposed scene (the importer gives them the root entity), or name it.
    let root_owned = |c: &J| {
        c["owner_entity"].as_str().is_none_or(|o| {
            o.is_empty()
                || o.eq_ignore_ascii_case(name)
                || name
                    .rsplit('.')
                    .next()
                    .is_some_and(|n| o.eq_ignore_ascii_case(n))
        })
    };
    let root_clips: Vec<&J> = b.clips.iter().filter(|c| root_owned(c)).collect();
    let tagged = |c: &J, fragment: &str, tag: &str| {
        arr(&c["fragments"]).iter().any(|f| {
            f["fragment"].as_str() == Some(fragment)
                && arr(&f["frag_tags"])
                    .iter()
                    .any(|v| v.as_str().is_some_and(|s| s.eq_ignore_ascii_case(tag)))
        })
    };
    let mut fragments: Vec<&str> = vec![];
    for c in &root_clips {
        for f in arr(&c["fragments"]) {
            if let Some(fragment) = f["fragment"].as_str()
                && fragment != "Landing_Gear"
                && tagged(c, fragment, "Open")
                && !fragments.contains(&fragment)
            {
                fragments.push(fragment);
            }
        }
    }
    for fragment in fragments {
        let Some(open_clip) = root_clips
            .iter()
            .copied()
            .find(|c| tagged(c, fragment, "Open"))
        else {
            continue;
        };
        let close_clip = root_clips
            .iter()
            .copied()
            .find(|c| tagged(c, fragment, "Close") && !std::ptr::eq(*c, open_clip));
        let open = motion::channels(Some(open_clip), &b.files, true)?;
        let closed = match close_clip {
            Some(c) => motion::channels(Some(c), &b.files, true)?,
            None => motion::channels(Some(open_clip), &b.files, false)?,
        };
        let index = b.pack.apertures.len().try_into()?;
        b.pack.apertures.push(Aperture {
            id: format!("{name}/{fragment}"),
            initial_open: None,
            open_tag: Some("Open".into()),
            close_tag: close_clip.map(|_| "Close".into()),
        });
        b.clip_apertures.push(ClipAperture {
            index,
            closed,
            open,
            starts_open: false,
        });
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
    // The seats' empty poses, from the seat access entrances that name them by port path.
    for c in arr(&scene["children"]) {
        for e in arr(&c["seat_access"]["entrances"]) {
            let skip = e.pointer("/enter/skip_state").and_then(J::as_str);
            let tag = if skip == Some("SkipDeploy") {
                "Deploy"
            } else {
                "Retract"
            };
            b.seat_rest
                .insert(serde_json::to_string(&e["seat_port_path"])?, tag.to_owned());
        }
    }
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
/// One section for the source: its contact frame, as a `vehicle` (an entity record) or an `environment` (a `.socpak`),
/// with the source as given as its id.
pub fn export(session: &Session, source: &str) -> Result<uc_pack::Section> {
    let id = source.to_string();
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
    Ok(uc_pack::Section::new(id, if environment { uc_pack::Body::Environment(pack) } else { uc_pack::Body::Vehicle(pack) }))
}

/// The pack the writer publishes for a source: its contact section, then, for a ship, its `flight` section (WP-F2,
/// `crate::flight_data`) and its `quantum` section (WP-F6 §3, `crate::quantum_data`), all three under the same id.
pub fn export_pack(session: &Session, source: &str) -> Result<uc_pack::Bundle> {
    let contact = export(session, source)?;
    let mut sections = Vec::new();
    if matches!(contact.body, uc_pack::Body::Vehicle(_)) {
        let hull = source.trim_start_matches("EntityClassDefinition.");
        let flight = crate::flight_data::flight(session, hull)?;
        let quantum = crate::quantum_data::quantum(session, hull)?;
        sections.push(contact.clone());
        sections.push(uc_pack::Section::new(contact.id.clone(), uc_pack::Body::Flight(flight)));
        sections.push(uc_pack::Section::new(contact.id, uc_pack::Body::Quantum(quantum)));
    } else {
        sections.push(contact);
    }
    Ok(uc_pack::Bundle { sections })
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
/// Atomically install the entire encoded pack (a v2 bundle) under a game-derived output root.
pub fn publish(
    path: &std::path::Path,
    cache: &std::path::Path,
    pack: &uc_pack::Bundle,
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
