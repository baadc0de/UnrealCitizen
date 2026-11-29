//! Contact metadata omitted by the visual export: DataCore gear springs and authored SOC landing areas.
use super::*;
use starbreaker_chunks::ChunkFile;
use starbreaker_p4k::P4kArchive;

pub(super) fn gear_record(session: &Session, name: &str) -> Result<Option<J>> {
    let vehicle = session.datacore_record(name)?;
    let pointer = arr(&vehicle["Components"])
        .iter()
        .find_map(|c| c["landingSystem"].as_str());
    pointer.map(|id| session.datacore_record(id)).transpose()
}
fn xyz(value: &J) -> Result<V> {
    Ok(V::new(
        number(value, "x")?,
        number(value, "y")?,
        number(value, "z")?,
    ))
}
pub(super) fn supports(pack: &mut Pack, root: &Instance, landing: &J) -> Result<()> {
    for gear in arr(&landing["gears"]) {
        let bone = string(gear, "bone")?;
        let spring = &gear["spring"];
        if spring.is_null() {
            continue;
        }
        let helper = root
            .helpers
            .get(&bone.to_ascii_lowercase())
            .with_context(|| format!("missing gear helper {bone}"))?;
        let offset = xyz(&spring["offset"])?;
        let angles = xyz(&spring["rotationalOffset"])? * (std::f64::consts::PI / 180.);
        let rotation = Q::from_euler(glam::EulerRot::ZYX, angles.z, angles.y, angles.x);
        let point = offset + rotation * (-V::Z * number(spring, "lengthTarget")?);
        pack.supports.push(Support {
            id: bone.into(),
            point: quant(
                (canonical() * helper.initial()).transform_point3(point),
                1000.,
            )?,
        });
    }
    Ok(())
}
fn components<const N: usize>(s: &str) -> Result<[f64; N]> {
    let values = s
        .split(',')
        .map(|v| v.trim().parse())
        .collect::<std::result::Result<Vec<_>, _>>()?;
    values
        .try_into()
        .map_err(|_| anyhow::anyhow!("expected {N} components"))
}
pub(super) fn offset(a: &J) -> Result<M> {
    let [w, x, y, z]: [f64; 4] = serde_json::from_value(a["offset_rotation"].clone())?;
    Ok(M::from_scale_rotation_translation(
        vector(&a["offset_scale"])?,
        Q::from_xyzw(x, y, z, w).normalize(),
        vector(&a["offset_position"])?,
    ))
}
pub(super) fn pads(
    session: &Session,
    source: &str,
    pack: &mut Pack,
    placed: &Placed,
) -> Result<()> {
    // The visual exporter also walks external child SOCpaks depth first. Pair each
    // occurrence with its placed frame; two mounts of one asset remain distinct.
    let tree = starbreaker_3d::inspect_socpak_hierarchy(&session.loaded()?.p4k, source)?;
    let mut stack = vec![tree];
    let mut frames = pack
        .poses
        .iter()
        .filter(|p| p.kind == PoseKind::Frame)
        .skip(1);
    let mut by_path: BTreeMap<String, Vec<Pose>> = BTreeMap::new();
    while let Some(node) = stack.pop() {
        let frame = frames
            .next()
            .context("more SOC mounts than exported frames")?;
        ensure!(
            frame
                .id
                .split_once(':')
                .is_some_and(|(_, name)| name.eq_ignore_ascii_case(&node.name)),
            "SOC hierarchy {} disagrees with placed frame {}",
            node.path,
            frame.id
        );
        by_path.entry(node.path).or_default().push(frame.clone());
        stack.extend(node.children.into_iter().rev());
    }
    ensure!(
        frames.next().is_none(),
        "missing SOC mounts for exported frames"
    );
    for (path, frames) in by_path {
        read_pads(session, &path, pack, placed, &frames)?;
    }
    Ok(())
}
fn read_pads(
    session: &Session,
    source: &str,
    pack: &mut Pack,
    placed: &Placed,
    frames: &[Pose],
) -> Result<()> {
    let bytes = session.p4k_read(source)?;
    let zip = P4kArchive::from_bytes(&bytes)?;
    for member in zip
        .entries()
        .iter()
        .filter(|e| e.name.to_ascii_lowercase().ends_with(".soc"))
    {
        // The primary SOC and any SOC chunks embedded in this mount share its frame.
        let raw = zip.read(member)?;
        let ChunkFile::CrCh(chunks) = ChunkFile::from_bytes(&raw)? else {
            continue;
        };
        for chunk in chunks.chunks() {
            let payload = chunks.chunk_data(chunk);
            if !starbreaker_cryxml::is_cryxmlb(payload) {
                continue;
            }
            let xml = starbreaker_cryxml::from_bytes(payload)?.to_string();
            let doc = roxmltree::Document::parse(&xml)?;
            for entity in doc
                .descendants()
                .filter(|n| n.attribute("EntityClass") == Some("LandingArea"))
            {
                let id = entity
                    .attribute("EntityCryGUID")
                    .context("landing area without id")?;
                let pos = V::from_array(components(entity.attribute("Pos").unwrap_or("0,0,0"))?);
                let [w, x, y, z] = components(entity.attribute("Rotate").unwrap_or("1,0,0,0"))?;
                let q = Q::from_xyzw(x, y, z, w).normalize();
                let dims = entity.descendants().find(|n| n.has_tag_name("dimensions"));
                let dimensions = if let Some(d) = dims {
                    let attr = |name| -> Result<f64> {
                        Ok(d.attribute(name)
                            .context("pad dimension missing")?
                            .parse()?)
                    };
                    Some(quant(V::new(attr("y")?, attr("x")?, attr("z")?), 1000.)?)
                } else {
                    None
                };
                // Each occurrence of the same SOC in the visual assembly has its own frame.

                for f in frames {
                    let axes = f
                        .initial
                        .axes
                        .map(|a| V::from_array(a.map(f64::from)) / 1e6);
                    let mut world = basis(axes[0], axes[1], axes[2]);
                    world.w_axis =
                        (V::from_array(f.initial.origin.map(f64::from)) / 1000.).extend(1.);
                    let attached = entity
                        .attribute("ParentEntityCryGUID")
                        .zip(entity.attribute("AttachmentTarget"))
                        .and_then(|(guid, bone)| {
                            let index =
                                f.id.strip_prefix("interior/")?
                                    .split_once(':')?
                                    .0
                                    .parse()
                                    .ok()?;
                            placed
                                .get(&(index, guid.to_ascii_lowercase()))?
                                .helpers
                                .get(&bone.to_ascii_lowercase())
                        });
                    let mount = if let Some(m) = attached {
                        let [w, x, y, z] =
                            components(entity.attribute("ParentOffsetRot").unwrap_or("1,0,0,0"))?;
                        let p = V::from_array(components(
                            entity.attribute("ParentOffsetPos").unwrap_or("0,0,0"),
                        )?);
                        let s = entity.attribute("ParentOffsetScale").unwrap_or("1");
                        let scale = if s.contains(',') {
                            V::from_array(components(s)?)
                        } else {
                            V::splat(s.parse()?)
                        };
                        m.then(M::from_scale_rotation_translation(
                            scale,
                            Q::from_xyzw(x, y, z, w).normalize(),
                            p,
                        ))
                    } else {
                        Mount::fixed(
                            canonical().inverse()
                                * world
                                * canonical()
                                * cry()
                                * M::from_rotation_translation(q, pos),
                        )
                    };
                    let mut pad = pose(format!("{}/{id}", f.id), PoseKind::Pad, mount)?;
                    pad.dimensions_mm = dimensions;
                    pack.poses.push(pad);
                }
            }
        }
    }
    Ok(())
}
