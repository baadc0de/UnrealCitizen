//! Portable deterministic contact script. Probe sizes are test inputs in millimetres.
use std::fmt::Write;
use uc_pack::{Digest, Layer, Pack, Point, PoseKind, Triangle};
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
    let mut rows = format!("contact-v1 digest={digest}");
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
pub fn fixture() -> Result<String, String> {
    let fixture = |s: &str| -> Result<_, String> {
        let pack: Pack = serde_json::from_str(s).map_err(|e| e.to_string())?;
        Pack::decode(&pack.encode().map_err(|e| e.to_string())?).map_err(|e| e.to_string())
    };
    let (room, rid) = fixture(include_str!("../../uc-pack/fixtures/platform.json"))?;
    let (ship, sid) = fixture(include_str!("../../uc-pack/fixtures/vehicle.json"))?;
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
    let read = |path: &str| {
        Pack::decode(&std::fs::read(path).map_err(|e| format!("{path}: {e}"))?)
            .map_err(|e| e.to_string())
    };
    let (ship, sid) = read(ship)?;
    let (station, pid) = read(station)?;
    Ok(format!(
        "landing-v1 vehicle={sid} station={pid}\n{}",
        landing(&ship, &station)?
    ))
}
pub fn file(path: &str) -> Result<String, String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{path}: {e}"))?;
    let (pack, digest) = Pack::decode(&bytes).map_err(|e| e.to_string())?;
    report(&pack, digest)
}
