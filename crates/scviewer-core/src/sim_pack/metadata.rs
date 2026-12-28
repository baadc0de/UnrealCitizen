//! Contact metadata omitted by the visual export: DataCore gear springs and authored SOC landing areas.
use super::*;
use starbreaker_chunks::ChunkFile;
use starbreaker_p4k::P4kArchive;

pub(super) fn gear_record(session: &Session, name: &str) -> Result<Option<J>> {
    let vehicle = session
        .datacore_components(name, &["VehicleComponentParams"])?
        .with_context(|| format!("no DataCore record {name}"))?;
    let pointer = arr(&vehicle["Components"])
        .iter()
        .find_map(|c| c["landingSystem"].as_str());
    pointer.map(|id| session.datacore_record(id)).transpose()
}
/// The support points: one per sprung gear of the landing system as read once (`crate::landing_data`), in record order
/// with null gear slots skipped, each the target-length endpoint of its spring in its authored helper frame (offset,
/// rotational offset, then the **sanitised** target along −Z; WP-F7 §2 "The join": the very springs the `landing`
/// section carries; review r1 of PR #111, finding 3).
pub(super) fn supports(pack: &mut Pack, frames: &mut Vec<(String, M)>, root: &Instance, parsed: &crate::landing_data::Parsed) -> Result<()> {
    ensure!(parsed.targets_m.len() == parsed.landing.n(), "one sanitised target per sprung gear");
    for ((gear, spring), target) in parsed.landing.sprung().zip(&parsed.targets_m) {
        let helper = root
            .helpers
            .get(&gear.bone.to_ascii_lowercase())
            .with_context(|| format!("missing gear helper {}", gear.bone))?;
        let frame = canonical() * helper.initial();
        pack.supports.push(Support { id: gear.support.clone(), point: quant(frame.transform_point3(spring_point(spring, *target)), 1000.)? });
        frames.push((gear.bone.clone(), frame));
    }
    Ok(())
}
/// A spring's target-length endpoint in its helper frame (metres): `offset + R(rotationalOffset) · (−Z · target)`, the
/// rotation `ZYX` from the record's `(x, y, z)` degrees, `target` the sanitised one the writer's one sanitation gave.
pub(super) fn spring_point(spring: &uc_pack::landing::Spring, target: f32) -> V {
    let v = |b: [uc_pack::flight::ext::Signed; 3]| V::new(f64::from(b[0].value()), f64::from(b[1].value()), f64::from(b[2].value()));
    let angles = v(spring.rotational_offset) * (std::f64::consts::PI / 180.);
    let rotation = Q::from_euler(glam::EulerRot::ZYX, angles.z, angles.y, angles.x);
    v(spring.offset) + rotation * (-V::Z * f64::from(target))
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

#[cfg(test)]
mod tests {
    //! WP-F7 §17 PR 1 "Writer" (review r1 of PR #111, finding 3): the support writer itself, on a synthetic record whose
    //! springs the sanitation changes (a reversed min and max, a target ≤ 0, a target above the max), against a point
    //! derived here independently from the hand-sanitised target; and both outputs from one reading.
    use super::*;
    use serde_json::json;

    fn spring(min: f32, target: f32, max: f32, offset: [f32; 3], rot: [f32; 3]) -> J {
        json!({"__type": "VehicleLandingGearSpring", "lengthMin": min, "lengthTarget": target, "lengthMax": max,
            "stiffness": 20.0, "damping": 1.5, "springBone": "", "followBoneAnimation": false,
            "offset": {"__type": "Vec3", "x": offset[0], "y": offset[1], "z": offset[2]},
            "rotationalOffset": {"__type": "Vec3", "x": rot[0], "y": rot[1], "z": rot[2]}})
    }
    fn gear(bone: &str, spring: J) -> J {
        json!({"__type": "VehicleLandingGear", "bone": bone, "mass": 10.0, "scopeContext": "", "vehicleScopeContext": "",
            "alwaysVisible": true, "geometry": {"__type": "GlobalResourceGeometry", "path": ""}, "spring": spring})
    }

    #[test]
    fn the_support_points_use_the_sanitised_target_of_the_springs_the_section_carries() {
        let record = json!({
            "__type": "VehicleLandingGearSystem", "__record_name": "VehicleLandingGearSystem.TEST_LandingSystem",
            "__record_id": "0cdff9f1-0643-4ad0-a7a7-b4096268dc94", "fragment": "", "fragmentDeploy": "",
            "fragmentRetract": "", "fragmentCompress": "", "altitudeToExtraGears": 20.0,
            "allowReverseDockingRequest": false, "commandModuleParams": null,
            "gears": [
                gear("Reversed", spring(1.0, 0.69, 0.3, [0.0, 0.75, 0.0], [0.0, 0.0, 10.0])),
                null,
                gear("ZeroTarget", spring(0.3, 0.0, 1.0, [0.25, 0.0, -0.5], [15.0, 0.0, 0.0])),
                gear("Spare", J::Null),
                gear("AboveMax", spring(0.3, 2.0, 1.0, [0.0, 0.0, 0.0], [0.0, -20.0, 5.0])),
            ]
        });
        let landing = crate::landing_data::from_record(Some(&record), "TEST").unwrap();
        // Each helper a different rigid frame (metres): a turn and an offset, so the point's frame is exercised.
        let helper = |k: f64| M::from_rotation_translation(Q::from_rotation_z(0.3 * k) * Q::from_rotation_x(0.1 * k), V::new(k, -2.0 * k, 0.5));
        let root = Instance {
            anchor: Mount::fixed(M::IDENTITY),
            attachment_root: None,
            helpers: [("reversed", 1.0), ("zerotarget", 2.0), ("abovemax", 3.0)].into_iter().map(|(n, k)| (n.to_owned(), Mount::fixed(helper(k)))).collect(),
        };
        let mut pack = Pack { frame: "TEST".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
        let mut frames = Vec::new();
        let parsed = crate::landing_data::parse(Some(&record), "TEST").unwrap();
        supports(&mut pack, &mut frames, &root, &parsed).unwrap();
        // Independently: the target sanitised by hand, the point by the formula written out here.
        for ((support, (bone, k, target, offset, rot)), (_, s)) in pack
            .supports
            .iter()
            .zip([
                ("Reversed", 1.0, 0.69f32, [0.0, 0.75, 0.0], [0.0, 0.0, 10.0]),
                ("ZeroTarget", 2.0, 0.3, [0.25, 0.0, -0.5], [15.0, 0.0, 0.0]),
                ("AboveMax", 3.0, 1.0, [0.0, 0.0, 0.0], [0.0, -20.0, 5.0]),
            ])
            .zip(landing.sprung())
        {
            let r = Q::from_euler(glam::EulerRot::ZYX, f64::to_radians(rot[2]), f64::to_radians(rot[1]), f64::to_radians(rot[0]));
            let local = V::from_array(offset) + r * V::new(0.0, 0.0, -f64::from(target));
            let p = ((canonical() * helper(k)).transform_point3(local) * 1000.0).round();
            assert_eq!(support.id, bone);
            assert_eq!(support.point, [p.x as i32, p.y as i32, p.z as i32], "{bone}: the point from the sanitised target");
            assert_eq!(uc_pack::landing::mm(target).unwrap(), s.lengths_mm[1], "{bone}: the section's target is the point's");
            // The raw target would have put it elsewhere.
            let raw = f64::from(s.raw_lengths[1].value());
            if raw != f64::from(target) {
                let q = ((canonical() * helper(k)).transform_point3(V::from_array(offset) + r * V::new(0.0, 0.0, -raw)) * 1000.0).round();
                assert_ne!(support.point, [q.x as i32, q.y as i32, q.z as i32], "{bone}: not the raw target");
            }
        }
        assert_eq!(pack.supports.len(), 3, "the null slot and the springless gear have no support");
        crate::landing_data::check_join("TEST", &pack, &landing).unwrap();
    }

    /// Review r3 of PR #111 (Astra, finding 6): the support writer takes the metre target of the one sanitation
    /// (`Parsed::targets_m`), never sanitising the raw bits again: a target changed in the parsed result moves the
    /// point, and the entry's millimetres are that same triple's.
    #[test]
    fn the_support_writer_takes_the_one_sanitations_target() {
        let record = json!({
            "__type": "VehicleLandingGearSystem", "__record_name": "VehicleLandingGearSystem.TEST_LandingSystem",
            "__record_id": "0cdff9f1-0643-4ad0-a7a7-b4096268dc94", "fragment": "", "fragmentDeploy": "",
            "fragmentRetract": "", "fragmentCompress": "", "altitudeToExtraGears": 20.0,
            "allowReverseDockingRequest": false, "commandModuleParams": null,
            "gears": [gear("Reversed", spring(1.0, 0.69, 0.3, [0.0, 0.0, 0.0], [0.0, 0.0, 0.0]))]
        });
        let mut parsed = crate::landing_data::parse(Some(&record), "TEST").unwrap();
        assert_eq!(parsed.targets_m, [0.69]);
        let entry = parsed.landing.sprung().next().unwrap().1.clone();
        assert_eq!(entry.lengths_mm, uc_pack::landing::sanitised_mm([0.3, 0.69, 1.0]).unwrap());
        let root = Instance {
            anchor: Mount::fixed(M::IDENTITY),
            attachment_root: None,
            helpers: [("reversed".to_owned(), Mount::fixed(M::IDENTITY))].into(),
        };
        let point = |parsed: &crate::landing_data::Parsed| {
            let mut pack = Pack { frame: "TEST".into(), objects: vec![], apertures: vec![], poses: vec![], supports: vec![] };
            supports(&mut pack, &mut Vec::new(), &root, parsed).unwrap();
            pack.supports[0].point
        };
        let at = point(&parsed);
        parsed.targets_m[0] = 0.5;
        assert_ne!(point(&parsed), at, "the writer reads the parsed target");
        let p = (canonical().transform_point3(V::new(0.0, 0.0, -0.5)) * 1000.0).round();
        assert_eq!(point(&parsed), [p.x as i32, p.y as i32, p.z as i32]);
    }
}

