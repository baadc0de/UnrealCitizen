//! Portable deterministic contact script. Probe sizes are test inputs in millimetres.
use std::fmt::Write;
use uc_pack::{Body, Bundle, Digest, Kind, Layer, Pack, Point, PoseKind, Triangle};
use uc_rules::contact::{Hit, Shape, support, sweep};

fn midpoint(t: Triangle) -> Point {
    std::array::from_fn(|i| {
        ((i64::from(t[0][i]) + i64::from(t[1][i]) + i64::from(t[2][i])) / 3) as i32
    })
}
fn area(t: Triangle) -> [i128; 3] {
    let edge =
        |p: Point| std::array::from_fn::<_, 3, _>(|i| i128::from(p[i]) - i128::from(t[0][i]));
    let a = edge(t[1]);
    let b = edge(t[2]);
    std::array::from_fn(|i| a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3])
}
fn line(pack: &Pack, hit: Option<Hit>) -> String {
    hit.map(|h| {
        format!(
            "hit={} tri={} clearance_mm={} normal_ppm={:?}",
            pack.objects[h.object].id, h.triangle, h.distance_mm, h.normal_ppm
        )
    })
    .unwrap_or_else(|| "miss".into())
}
pub fn report(pack: &Pack, digest: Digest) -> Result<String, String> {
    let mut rows = format!("contact-v2 digest={digest}");
    for layer in [Layer::Hull, Layer::Deck] {
        let t = pack
            .objects
            .iter()
            .filter(|o| o.layer == layer)
            .flat_map(|o| &o.triangles)
            .max_by_key(|&&t| area(t)[2].abs());
        let Some(&t) = t else { continue };
        let p = midpoint(t);
        let mut a = p;
        let mut b = p;
        a[2] = p[2].saturating_add(1000);
        b[2] = p[2].saturating_sub(1000);
        for (name, shape) in [
            (
                "capsule",
                Shape::Capsule {
                    radius: 50,
                    half_segment: 100,
                },
            ),
            (
                "box",
                Shape::Box {
                    half: [50, 50, 100],
                },
            ),
        ] {
            let hit = sweep(pack, layer, shape, a, b, &[]);
            writeln!(rows).unwrap();
            write!(
                rows,
                "{layer:?} {name} {a:?} -> {b:?} blocked={} {}",
                hit.is_some(),
                line(pack, hit)
            )
            .unwrap();
        }
    }
    for (i, door) in pack.apertures.iter().enumerate() {
        let candidate = pack
            .objects
            .iter()
            .filter(|o| o.aperture == Some(i as u32) && o.open_triangles.is_some())
            .flat_map(|o| &o.triangles)
            .max_by_key(|&&t| area(t).map(i128::abs).into_iter().max());
        let Some(&t) = candidate else {
            writeln!(rows).unwrap();
            write!(rows, "aperture={} unresolved", door.id).unwrap();
            continue;
        };
        let n = area(t);
        let axis = (0..3).max_by_key(|&k| n[k].abs()).unwrap();
        let p = midpoint(t);
        let mut a = p;
        let mut b = p;
        a[axis] = p[axis].saturating_add(500);
        b[axis] = p[axis].saturating_sub(500);
        let mut states: Vec<_> = pack
            .apertures
            .iter()
            .map(|d| d.initial_open.unwrap_or(false))
            .collect();
        for open in [false, true] {
            states[i] = open;
            let hit = sweep(
                pack,
                Layer::Deck,
                Shape::Capsule {
                    radius: 20,
                    half_segment: 40,
                },
                a,
                b,
                &states,
            );
            writeln!(rows).unwrap();
            write!(
                rows,
                "aperture={} open={open} {a:?} -> {b:?} blocked={} {}",
                door.id,
                hit.is_some(),
                line(pack, hit)
            )
            .unwrap();
        }
    }
    for (id, p) in pack
        .poses
        .iter()
        .filter(|p| p.kind == PoseKind::Pad)
        .map(|p| (&p.id, p.initial.origin))
    {
        let mut start = p;
        start[2] = start[2].saturating_add(1000);
        let hit = support(pack, start, 2000);
        writeln!(rows).unwrap();
        write!(
            rows,
            "support={id} from={start:?} reach_mm=2000 landed={} {}",
            hit.is_some(),
            line(pack, hit)
        )
        .unwrap();
    }
    if let Some((center, half)) = uc_rules::contact::hull_box(pack) {
        let grid = uc_rules::contact::in_grid(pack, center, half[2]);
        writeln!(rows).unwrap();
        write!(
            rows,
            "hull_center={center:?} half_mm={half:?} axis_touches_grid={grid}"
        )
        .unwrap();
    }
    Ok(rows)
}
/// Compare across asset frames. Align the vehicle axes to the authored pad and place
/// its lowest nominal gear point one metre above the pad origin, then probe two metres.
pub fn landing(ship: &Pack, station: &Pack) -> Result<String, String> {
    let lowest = ship
        .supports
        .iter()
        .map(|s| s.point[2])
        .min()
        .ok_or("vehicle has no gear points")?;
    let mut rows = Vec::new();
    for pad in station.poses.iter().filter(|p| p.kind == PoseKind::Pad) {
        let mut landed = true;
        let position = |p: Point, drop: i64| {
            pad.initial
                .point([
                    i64::from(p[0]),
                    i64::from(p[1]),
                    i64::from(p[2]) - i64::from(lowest) + 1000 - drop,
                ])
                .ok_or("probe outside frame")
        };
        let mut pose = pad.initial.clone();
        pose.origin = position([0; 3], 0)?;
        let end_origin = position([0; 3], 2000)?;
        let hull = uc_rules::contact::sweep_hull(ship, station, &pose, end_origin, &[])?;
        rows.push(format!(
            "pad={} hull {:?} -> {end_origin:?} blocked={} {}",
            pad.id,
            pose.origin,
            hull.is_some(),
            line(station, hull)
        ));
        for gear in &ship.supports {
            let start = position(gear.point, 0)?;
            let end = position(gear.point, 2000)?;
            let hit = sweep(station, Layer::Deck, Shape::Ray, start, end, &[]);
            let supported = hit.is_some_and(|h| {
                h.normal_ppm
                    .iter()
                    .zip(pad.initial.axes[2])
                    .map(|(&n, axis)| i128::from(n) * i128::from(axis))
                    .sum::<i128>()
                    > 0
            });
            landed &= supported;
            rows.push(format!(
                "pad={} gear={} {start:?} -> {end:?} supported={supported} {}",
                pad.id,
                gear.id,
                line(station, hit)
            ));
        }
        rows.push(format!("pad={} all_gear_supported={landed}", pad.id));
    }
    if rows.is_empty() {
        return Err("environment has no pads".into());
    }
    Ok(rows.join("\n"))
}
/// Read a pack file and take its one contact section of `kind` (a merged bundle may be passed for both roles), with
/// the bundle's digest: the content identity a session is configured with.
pub fn read_contact(path: &str, kind: Kind) -> Result<(Pack, Digest), String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
    let (bundle, digest) = Bundle::decode(&bytes).map_err(|e| format!("{path}: {e}"))?;
    let (_, pack) = bundle.contact(kind).map_err(|e| format!("{path}: {e}"))?;
    Ok((pack.clone(), digest))
}
pub fn fixture() -> Result<String, String> {
    let fixture = |s: &str, id: &str, kind: Kind| -> Result<_, String> {
        let pack: Pack = serde_json::from_str(s).map_err(|e| e.to_string())?;
        let body = match kind {
            Kind::Vehicle => Body::Vehicle(pack),
            Kind::Environment => Body::Environment(pack),
            Kind::Flight | Kind::World | Kind::Terrain | Kind::Quantum | Kind::Actor | Kind::Interior | Kind::Landing => {
                return Err("a contact fixture is a vehicle or an environment".into());
            }
        };
        let bytes = Bundle::single(id, body)
            .encode()
            .map_err(|e| e.to_string())?;
        let (bundle, digest) = Bundle::decode(&bytes).map_err(|e| e.to_string())?;
        let (_, pack) = bundle.contact(kind).map_err(|e| e.to_string())?;
        Ok((pack.clone(), digest))
    };
    let (room, rid) = fixture(
        include_str!("../../uc-pack/fixtures/platform.json"),
        "platform",
        Kind::Environment,
    )?;
    let (ship, sid) = fixture(
        include_str!("../../uc-pack/fixtures/vehicle.json"),
        "vehicle",
        Kind::Vehicle,
    )?;
    let actual = [
        report(&room, rid)?,
        report(&ship, sid)?,
        landing(&ship, &room)?,
    ]
    .join("\n");
    let expected = include_str!("../corpus/contact.txt");
    if !actual.lines().eq(expected.lines()) {
        return Err(format!("synthetic contact witnesses differ\n{actual}"));
    }
    Ok(actual)
}
pub fn pair(ship: &str, station: &str) -> Result<String, String> {
    let (ship, sid) = read_contact(ship, Kind::Vehicle)?;
    let (station, pid) = read_contact(station, Kind::Environment)?;
    Ok(format!(
        "landing-v1 vehicle={sid} station={pid}\n{}",
        landing(&ship, &station)?
    ))
}
/// `uc-bot --pack FILE`: `pack-v2 digest=<bundle digest> sections=<n>` first (scripts read it), every section's
/// summary, then each contact section's probe report.
pub fn file(path: &str) -> Result<String, String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
    let (bundle, digest) = Bundle::decode(&bytes).map_err(|e| format!("{path}: {e}"))?;
    let mut out = vec![
        format!("pack-v2 digest={digest} sections={}", bundle.sections.len()),
        bundle.summary().map_err(|e| e.to_string())?,
    ];
    for section in &bundle.sections {
        if let Some(pack) = section.body.contact() {
            out.push(report(pack, digest)?);
        }
    }
    Ok(out.join("\n"))
}

/// WP-F8 §8 (finding r12-3) — `uc-bot --resting VEHICLE ENVIRONMENT PAD`: the placement's resting transform
/// (`uc_rules::placement::resting`) on the environment pack's `Pad` pose, as one JSON object the contact gate hands its PIE
/// half: the root translation (µm and mm), F4's quaternion and its rotation's columns (unit, from the quantised matrix),
/// the vehicle's gear supports (mm, in its own frame) and each gear point's clearance above the `Deck` surface (µm).
pub fn resting(vehicle: &str, environment: &str, pad: &str) -> Result<String, String> {
    let contact = |path: &str| -> Result<Pack, String> {
        let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
        let (bundle, _) = Bundle::decode(&bytes).map_err(|e| format!("{path}: {e}"))?;
        bundle.sections.iter().find_map(|s| s.body.contact().cloned()).ok_or_else(|| format!("{path}: no contact section"))
    };
    let (v, e) = (contact(vehicle)?, contact(environment)?);
    let (r, clearance) = uc_rules::placement::resting(&v, &e, pad)?;
    let m = r.q.matrix();
    let one = 1i128 << 30;
    let cols: Vec<serde_json::Value> = (0..3)
        .map(|j| {
            let mut unit = [0i128; 3];
            unit[j] = one;
            let c = m.rotate(unit);
            serde_json::json!(c.map(|x| x as f64 / one as f64))
        })
        .collect();
    let out = serde_json::json!({
        "pad": pad,
        "t_um": r.t_um,
        "t_mm": r.t_um.map(|v| v as f64 / 1000.0),
        "q": r.q.0,
        "axes": cols,
        "lowest": r.lowest,
        "supports_mm": v.supports.iter().map(|s| s.point).collect::<Vec<_>>(),
        "clearance_um": clearance,
    });
    Ok(out.to_string())
}
