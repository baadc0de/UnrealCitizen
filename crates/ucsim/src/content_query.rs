//! WP-F9 §7.2 (UC_CAP_CONTENT): the session's content as items the game reads once at scenario start (vehicles,
//! environments, destinations, bodies, seats, content frames), every field copied or exactly derived from
//! `uc_rules::Content`; and the shape checks of a registration's rows (§7.1). Pads are F9 Part B's.
use crate::{host::Host, records::*};
use uc_pack::PoseKind;
use uc_protocol::PersistId;
use uc_rules::{
    Content,
    content::ContentFrame,
    grants::{INDEX_LIMIT, Row, ShipKind},
};

/// A registration's rows (§7.1), each a plain input element fixed for the major: size and version exact, a ship kind,
/// index below 2²⁴, pilot 0 or 1 and only on a seat, reserved zero, and `(kind, index)` pairs distinct.
pub(crate) fn ship_rows(rows: &[UcShipResource]) -> Result<Vec<Row>, u32> {
    let mut out = Vec::with_capacity(rows.len());
    for r in rows {
        let kind = match r.kind {
            UC_SHIP_SEAT => ShipKind::Seat,
            UC_SHIP_DOOR => ShipKind::Door,
            UC_SHIP_LIFT => ShipKind::Lift,
            _ => return Err(UC_INVALID),
        };
        if r.size != UC_SHIP_RESOURCE_SIZE_V3_0
            || r.version != UC_ABI_VERSION
            || r.reserved != 0
            || r.index >= INDEX_LIMIT
            || r.pilot > 1
            || (r.pilot == 1 && kind != ShipKind::Seat)
        {
            return Err(UC_INVALID);
        }
        out.push(Row { kind, index: r.index, pilot: r.pilot == 1 });
    }
    let mut keys: Vec<_> = out.iter().map(|r| (r.kind, r.index)).collect();
    keys.sort();
    if keys.windows(2).any(|w| w[0] == w[1]) {
        return Err(UC_INVALID);
    }
    Ok(out)
}

/// Whether ship incarnation `(ship, generation)` is live in the session (a generation above `u32::MAX` names none).
pub(crate) fn live(host: &Host, ship: u64, generation: u64) -> bool {
    host.world
        .entities()
        .get(&PersistId(ship))
        .is_some_and(|e| e.ship.is_some() && u64::from(e.generation) == generation)
}

/// Each vehicle's `Seat` poses: (vehicle ordinal, index in its complete pose array, pose id), vehicle by vehicle in
/// ordinal order, then by index (§2.4).
fn seats(content: &Content) -> Vec<(u32, u32, &str)> {
    (0..content.vehicles() as u32)
        .flat_map(|v| {
            content.vehicle(v).into_iter().flat_map(move |pack| {
                pack.poses
                    .iter()
                    .enumerate()
                    .filter(|(_, p)| p.kind == PoseKind::Seat)
                    .map(move |(i, p)| (v, i as u32, p.id.as_str()))
            })
        })
        .collect()
}

fn bodies(content: &Content) -> Vec<&ContentFrame> {
    content.frames().iter().filter(|f| f.body.is_some()).collect()
}

/// The world section's path id of content frame `id` (world frame `id − 1`), if the bundle has a world section.
fn frame_path(content: &Content, id: u32) -> Option<String> {
    let w = content.bundle().sections.iter().find_map(|s| match &s.body {
        uc_pack::Body::World(w) => Some(w),
        _ => None,
    })?;
    let f = w.frames.get(id.checked_sub(1)? as usize)?;
    Some(uc_pack::world::path_id(&f.path))
}

pub(crate) fn count(content: &Content, kind: u32) -> Result<u32, u32> {
    let n = match kind {
        UC_CONTENT_VEHICLE => content.vehicles(),
        UC_CONTENT_ENVIRONMENT => content.environments().len(),
        UC_CONTENT_PAD => return Err(UC_UNSUPPORTED),
        UC_CONTENT_DESTINATION => content.destinations().len(),
        UC_CONTENT_BODY => bodies(content).len(),
        UC_CONTENT_SEAT => seats(content).len(),
        UC_CONTENT_FRAME => content.frames().len(),
        _ => return Err(UC_INVALID),
    };
    u32::try_from(n).map_err(|_| UC_INVALID)
}

fn floor_mm(um: i64) -> i64 {
    um.div_euclid(1000)
}

pub(crate) fn item(content: &Content, kind: u32, index: u32) -> Result<UcContentItem, u32> {
    let mut it = UcContentItem { kind, index, ..Default::default() };
    if index >= count(content, kind)? {
        return Err(UC_INVALID);
    }
    let i = index as usize;
    match kind {
        UC_CONTENT_VEHICLE => {}
        UC_CONTENT_ENVIRONMENT => {
            // 0 is the root, which binds no environment: "no frame binds it" (§7.2, review r5 finding 10).
            it.frame = content.frames().iter().find(|f| f.environment == Some(index)).map_or(0, |f| f.id);
        }
        UC_CONTENT_DESTINATION => {
            let d = &content.destinations()[i];
            it.frame = d.frame;
            it.flags = if d.on_parent_surface { UC_CONTENT_ON_PARENT_SURFACE } else { 0 };
        }
        UC_CONTENT_BODY => {
            let f = bodies(content)[i];
            let b = f.body.expect("a body frame");
            it.frame = f.id;
            it.value_mm = [floor_mm(b.terrain_radius_um), floor_mm(b.atmosphere_height_um)];
        }
        UC_CONTENT_SEAT => {
            let (vehicle, local, _) = seats(content)[i];
            it.owner = vehicle;
            it.local = local;
        }
        UC_CONTENT_FRAME => {
            let f = &content.frames()[i];
            it.frame = f.id;
            it.owner = f.parent;
            let spins = f.body.is_some_and(|b| b.period_ms != 0);
            it.flags = if spins { UC_CONTENT_SPINS } else { 0 };
            let t = f.translation();
            it.translation = t.map(UcI128::new);
            // A spinning frame's orientation at tick 0, its static one otherwise (as World::content_orientation).
            it.orientation = match f.body {
                Some(b) if b.period_ms != 0 => b.orientation(f.orientation, 0),
                _ => f.orientation,
            }
            .0;
        }
        _ => return Err(UC_INVALID),
    }
    Ok(it)
}

pub(crate) fn id(content: &Content, kind: u32, index: u32) -> Result<String, u32> {
    if index >= count(content, kind)? {
        return Err(UC_INVALID);
    }
    Ok(match kind {
        UC_CONTENT_VEHICLE => content.vehicle_id(index).unwrap_or_default().to_owned(),
        UC_CONTENT_ENVIRONMENT => content.environment_id(index).unwrap_or_default().to_owned(),
        UC_CONTENT_DESTINATION => content.destinations()[index as usize].record_guid.clone(),
        UC_CONTENT_SEAT => seats(content)[index as usize].2.to_owned(),
        UC_CONTENT_BODY => frame_path(content, bodies(content)[index as usize].id).unwrap_or_default(),
        UC_CONTENT_FRAME => {
            let f = &content.frames()[index as usize];
            // A world frame's path; an environment-only bundle's frame is its environment's.
            frame_path(content, f.id)
                .or_else(|| f.environment.and_then(|e| content.environment_id(e)).map(str::to_owned))
                .unwrap_or_default()
        }
        _ => return Err(UC_INVALID),
    })
}
