//! WP-F8 PR 1 (§3.4, §3.5, §10 PR 1): session admission of the `actor` and `interior` sections — the requirements, the
//! cross-section checks that `Section::validate` alone cannot make (each accepted by the codec and refused here, by
//! name), the owner kind, seats, the environment grids (lossless boxes, one conversion), the actor's slope, clearance
//! and cross-section rules, and the contact sections' extents, triangle counts and closed grids.
#[path = "support/frames.rs"]
mod frames;
use uc_pack::actor::{CROUCH, STAND};
use uc_pack::interior::{ApertureRow, Grid, GridBox, Interior, Lift, Owner, Seat, Stop, playable, role};
use uc_pack::world::{Extent as WExtent, Grid as WGrid, Provenance};
use uc_pack::{Actor, Body, Bundle, Kind, Layer, Object, Pack, Pose, PoseKind, Section, Transform};
use uc_rules::content::{Extent, environment_frames};
use uc_rules::interior::{V_SUP_UM_S, check_triangle_count, interior_grid_rule};
use uc_rules::landing::with_inert_sections;
use uc_rules::{Content, Requirements};

macro_rules! fixture {
    ($s:expr) => {
        serde_json::from_str($s).unwrap()
    };
}
fn actor() -> Actor {
    fixture!(include_str!("../../uc-pack/fixtures/actor.json"))
}
fn identity(origin: [i32; 3]) -> Transform {
    Transform { origin, axes: [[1_000_000, 0, 0], [0, 1_000_000, 0], [0, 0, 1_000_000]] }
}
fn obj(id: &str, layer: Layer, triangles: Vec<uc_pack::Triangle>, aperture: Option<u32>, open: Option<Vec<uc_pack::Triangle>>) -> Object {
    Object { id: id.into(), layer, triangles, aperture, open_triangles: open }
}
/// A box of two triangles over [lo, hi] (a flat quad on its diagonal plane: enough for an AABB).
fn quad(lo: [i32; 3], hi: [i32; 3]) -> Vec<uc_pack::Triangle> {
    vec![[lo, [hi[0], lo[1], lo[2]], hi], [lo, [lo[0], hi[1], hi[2]], hi]]
}
/// A ship with a lift: the carriage floor (object 0) and its gate leaf (object 1, aperture 0), whose open endpoint
/// swings out to x = 1,600 mm; a landing door (aperture 1, object 2) and a free door (aperture 2, object 3); a frame
/// pose and a seat pose.
fn ship_pack() -> Pack {
    let mut p: Pack = fixture!(include_str!("../../uc-pack/fixtures/vehicle.json"));
    p.objects.extend([
        obj("carriage", Layer::Deck, quad([-1_000, -1_000, -8_000], [1_000, 1_000, -8_000]), None, None),
        obj("gate", Layer::Deck, quad([1_000, -1_000, -8_000], [1_000, 1_000, -7_000]), Some(0), Some(quad([1_000, -1_000, -8_000], [1_600, -1_000, -7_000]))),
        obj("landing", Layer::Deck, quad([1_200, -1_000, -15_000], [1_200, 1_000, -14_000]), Some(1), Some(quad([1_200, -1_000, -15_000], [1_200, -900, -14_000]))),
        obj("free", Layer::Deck, quad([5_000, 0, 0], [5_000, 900, 2_000]), Some(2), Some(quad([5_000, 0, 0], [5_000, 100, 2_000]))),
    ]);
    for id in ["gate", "landing", "free"] {
        p.apertures.push(uc_pack::Aperture { id: id.into(), initial_open: Some(false), open_tag: Some("Open".into()), close_tag: Some("Close".into()) });
    }
    p.poses = vec![
        Pose { id: "ship".into(), kind: PoseKind::Frame, initial: identity([0; 3]), motion: None, dimensions_mm: None },
        Pose { id: "seat/pilot".into(), kind: PoseKind::Seat, initial: identity([2_000, 0, 500]), motion: None, dimensions_mm: None },
    ];
    p
}
fn door() -> ApertureRow {
    ApertureRow {
        role: role::DOOR,
        open_ticks: 30,
        close_ticks: 30,
        open_play_ticks: 30,
        close_play_ticks: 30,
        playable: playable::BOTH,
        initial_locked: false,
        origin_mm: [1_000, 0, -7_500],
    }
}
fn lift() -> Lift {
    Lift {
        entity: "lift".into(),
        max_speed_um_s: 3_500_000,
        easing_distance_um: 5_100_000,
        open_wait_ticks: 240,
        queue_wait_ticks: 120,
        idling_ticks: 600,
        carriage: vec![2, 3],
        carriage_lo_mm: [-1_000, -1_000, -8_000],
        carriage_hi_mm: [1_600, 1_000, -7_000],
        gates: vec![0],
        stops: vec![Stop { position_mm: [0, 0, -14_000], landing_doors: vec![1] }, Stop { position_mm: [0, 0, -8_000], landing_doors: vec![] }],
        gateways: vec![],
        rest: 1,
        sources: vec![],
    }
}
fn seat(pose: u32) -> Seat {
    Seat {
        pose,
        enter_ticks: 60,
        retract_ticks: 0,
        select_ticks: 30,
        deselect_ticks: 30,
        deploy_ticks: 90,
        exit_ticks: 45,
        exit_position_um: [2_500_000, 0, 0],
        exit_rotation: [0, 0, 0, 1 << 30],
    }
}
fn ship_interior() -> Interior {
    let mut i = Interior::inert(Owner::Vehicle, 3);
    i.apertures = vec![door(), door(), door()];
    i.grid = Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None });
    i.lifts = vec![lift()];
    i.seats = vec![seat(1)];
    reprovenance(&mut i);
    i
}
fn reprovenance(i: &mut Interior) {
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
}
fn ship_sections(id: &str, pack: Pack, interior: Option<Interior>) -> Vec<Section> {
    let mut v = vec![
        Section::new(id, Body::Vehicle(pack)),
        Section::new(id, Body::Flight(fixture!(include_str!("../../uc-pack/fixtures/flight.json")))),
        Section::new(id, Body::Quantum(fixture!(include_str!("../../uc-pack/fixtures/quantum.json")))),
    ];
    if let Some(i) = interior {
        v.push(Section::new(id, Body::Interior(i)));
    }
    v
}
fn platform() -> Pack {
    fixture!(include_str!("../../uc-pack/fixtures/platform.json"))
}
fn env_sections(id: &str, interior: Option<Interior>) -> Vec<Section> {
    let mut v = vec![Section::new(id, Body::Environment(platform()))];
    if let Some(i) = interior {
        v.push(Section::new(id, Body::Interior(i)));
    }
    v
}
fn env_interior() -> Interior {
    Interior::inert(Owner::Environment, 1)
}
/// The ship, a hangar and the Player: every section the requirements ask for.
fn good() -> Vec<Section> {
    let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
    v.extend(env_sections("hangar", Some(env_interior())));
    v.push(Section::new("Player", Body::Actor(actor())));
    v
}
fn admit(sections: Vec<Section>) -> Result<Content, String> {
    Content::new(uc_rules::landing::with_inert_landings(Bundle { sections }), [8; 32], &Requirements::rules())
}
#[track_caller]
fn refused(sections: Vec<Section>, needles: &[&str]) {
    let e = admit(sections).err().unwrap_or_else(|| panic!("admitted; expected a refusal naming {needles:?}"));
    for n in needles {
        assert!(e.contains(n), "{e}\n  (expected it to name {n:?})");
    }
}
/// `good()` with the ship's interior changed; `Section::validate` must still accept it (the change is one only the
/// bundle can see).
fn ship_changed(f: impl FnOnce(&mut Interior, &mut Pack)) -> Vec<Section> {
    let mut i = ship_interior();
    let mut p = ship_pack();
    f(&mut i, &mut p);
    reprovenance(&mut i);
    let s = Section::new("ship", Body::Interior(i.clone()));
    s.validate().expect("Section::validate alone accepts the change");
    let mut v = ship_sections("ship", p, Some(i));
    v.extend(env_sections("hangar", Some(env_interior())));
    v
}

#[test]
fn the_good_bundle_is_admitted_and_its_parts_are_visible() {
    let c = admit(good()).unwrap();
    assert_eq!(c.vehicles(), 1);
    // The hangar is content frame 1, without a world: its interior has no grid, so no grid rule.
    assert_eq!(c.frames().len(), 1);
    assert_eq!(c.frames()[0].grid, None);
}

/// §3.4: a ship requires `(interior, 1)`, an environment its `(interior, 1)`; an older bundle (before PR 1) is refused.
#[test]
fn ships_and_environments_require_their_interior() {
    let mut v = ship_sections("ship", ship_pack(), None);
    v.extend(env_sections("hangar", Some(env_interior())));
    refused(v, &["ship asset ship lacks its interior section (schema 1)"]);
    let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
    v.extend(env_sections("hangar", None));
    refused(v, &["environment hangar lacks its interior section (schema 1)"]);
    // An older bundle: the toy's sections without any interior.
    let mut v = ship_sections("ship", ship_pack(), None);
    v.extend(env_sections("hangar", None));
    refused(v.clone(), &["lacks its interior section"]);
    // The fixture migration makes it admissible.
    Content::new(with_inert_sections(Bundle { sections: v }), [0; 32], &Requirements::rules()).unwrap();
}

/// §3.5 (finding r6-1): an `interior` keyed to an environment id is admitted; one keyed to nothing, and a bundle where
/// a vehicle and an environment share an id, are refused.
#[test]
fn an_interior_names_a_vehicle_or_an_environment() {
    admit(good()).unwrap();
    let mut v = good();
    v.push(Section::new("nowhere", Body::Interior(env_interior())));
    refused(v, &["interior section nowhere: no vehicle or environment section has its id"]);
    let mut v = good();
    v.push(Section::new("ship", Body::Environment(platform())));
    refused(v, &["a vehicle section and a environment section share the id ship"]);
}

/// The cross-section checks (finding r12-7): each accepted by `Section::validate`, refused at admission naming the
/// section, the lift and the axis or ordinal.
#[test]
fn cross_section_checks_refuse_what_one_section_cannot_see() {
    refused(
        ship_changed(|i, _| {
            i.apertures.push(door());
            reprovenance(i)
        }),
        &["interior section ship", "4 aperture rows, but its contact section has 3 apertures"],
    );
    refused(ship_changed(|i, _| i.lifts[0].carriage = vec![2, 99]), &["interior section ship", "lift lift", "carriage object 99 is not below the object count 6"]);
    refused(ship_changed(|i, _| i.seats[0].pose = 7), &["interior section ship", "seat row names pose 7, not below the pose count 2"]);
    refused(
        ship_changed(|i, _| {
            let mut second = lift();
            second.entity = "lift-2".into();
            second.carriage = vec![2];
            second.carriage_hi_mm = [1_000, 1_000, -8_000];
            second.gates = vec![];
            second.stops.iter_mut().for_each(|s| s.landing_doors.clear());
            i.lifts.push(second);
        }),
        &["lift lift-2: carriage object 2 (carriage) is also lift lift's"],
    );
    // The stored AABB written over the rest endpoints only: the open gate protrudes beyond it on axis 0.
    refused(ship_changed(|i, _| i.lifts[0].carriage_hi_mm = [1_000, 1_000, -7_000]), &[
        "interior section ship",
        "lift lift",
        "carriage AABB on axis 0 is [-1000, 1000] mm, its objects over both endpoints span [-1000, 1600] mm",
    ]);
    // An oversized box is a writer error too.
    refused(ship_changed(|i, _| i.lifts[0].carriage_lo_mm = [-1_000, -1_001, -8_000]), &["on axis 1"]);
}

/// Carried doors (finding r22-5): a door whose object is a carriage object must be one of that lift's gates.
#[test]
fn a_door_carried_by_a_carriage_is_one_of_its_gates() {
    refused(
        ship_changed(|i, _| {
            i.lifts[0].carriage = vec![2, 3, 5];
            i.lifts[0].carriage_lo_mm = [-1_000, -1_000, -8_000];
            i.lifts[0].carriage_hi_mm = [5_000, 1_000, 2_000];
        }),
        &["lift lift: door aperture 2 (free) rides its carriage (object free) but is not one of its gates"],
    );
}

/// The owner kind (finding r13-8): a door origin at 300,000 mm is legal in an environment's interior and refused in a
/// vehicle's; a declared owner that differs from the section its id names is refused both ways; an environment's
/// interior carrying a lift, a sensor, a ladder or a seat is refused.
#[test]
fn the_owner_kind_is_the_resolved_sections() {
    let mut e = env_interior();
    e.apertures[0] = ApertureRow { origin_mm: [300_000, 0, 0], ..door() };
    let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
    v.extend(env_sections("hangar", Some(e)));
    admit(v).unwrap();
    refused(
        {
            let mut v = ship_sections("ship", ship_pack(), Some({
                let mut i = ship_interior();
                i.apertures[2].origin_mm = [300_000, 0, 0];
                i
            }));
            v.extend(env_sections("hangar", Some(env_interior())));
            v
        },
        &["interior section ship", "aperture 2: door origin", "±262144 mm"],
    );
    // Declared vehicle, resolves to an environment.
    let mut declared = Interior::inert(Owner::Vehicle, 1);
    reprovenance(&mut declared);
    let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
    v.extend(env_sections("hangar", Some(declared)));
    refused(v, &["interior section hangar: declares a vehicle owner, but its id names a environment section"]);
    // Declared environment, resolves to a vehicle.
    let mut v = ship_sections("ship", ship_pack(), Some(Interior::inert(Owner::Environment, 3)));
    v.extend(env_sections("hangar", Some(env_interior())));
    refused(v, &["interior section ship: declares a environment owner, but its id names a vehicle section"]);
    // An environment interior with a seat (vehicle-only): the codec's rule, enforced at admission too.
    let mut e = env_interior();
    e.seats = vec![seat(0)];
    reprovenance(&mut e);
    let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
    v.extend(env_sections("hangar", Some(e)));
    refused(v, &["1 seats; they are vehicle-only"]);
}

#[test]
fn the_vehicle_extent_bounds_a_seat_exit() {
    // A long ground exit still resolves to its exact endpoint inside the vehicle's coordinate domain.
    let extent = (uc_pack::interior::bounds::VEHICLE_EXTENT_MM * 1_000) as i32;
    admit(ship_changed(|i, _| i.seats[0].exit_position_um = [8_500_000, -7_000_000, -4_000_000])).unwrap();
    admit(ship_changed(|i, _| i.seats[0].exit_position_um = [extent, 0, -extent])).unwrap();
    let mut interior = ship_interior();
    interior.seats[0].exit_position_um = [extent + 1, 0, 0];
    refused(ship_sections("ship", ship_pack(), Some(interior)), &["seat (pose 1): exit end", "beyond the section extent"]);
}

/// Seat rows and poses must resolve uniquely.
#[test]
fn seat_rows_and_seat_poses_correspond_one_to_one() {
    refused(ship_changed(|i, _| i.seats[0].pose = 0), &["seat row names pose 0 (ship), a Frame pose, not a Seat"]);
    refused(ship_changed(|i, _| i.seats.push(seat(1))), &["two seat rows name the Seat pose 1 (seat/pilot)"]);
    refused(ship_changed(|i, _| i.seats.clear()), &["the Seat pose 1 (seat/pilot) has no seat row"]);
    refused(
        ship_changed(|i, p| {
            p.poses.push(Pose { id: "seat/pilot".into(), kind: PoseKind::Seat, initial: identity([0; 3]), motion: None, dimensions_mm: None });
            i.seats.push(seat(2));
        }),
        &["two Seat poses share the id seat/pilot"],
    );
    // A non-canonical exit rotation: refused by the codec since review round 3 (Astra finding 11), so by admission too.
    let mut i = ship_interior();
    i.seats[0].exit_rotation = [0, 0, 0, -(1 << 30)];
    reprovenance(&mut i);
    let e = format!("{:#}", Section::new("ship", Body::Interior(i.clone())).validate().unwrap_err());
    assert!(e.contains("exit rotation") && e.contains("not a canonical quaternion"), "{e}");
    let mut v = ship_sections("ship", ship_pack(), Some(i));
    v.extend(env_sections("hangar", Some(env_interior())));
    refused(v, &["exit rotation", "not a canonical quaternion"]);
}

/// §3.4 (finding r3-3): without a world, `environment_frames` gives an environment's content frame the `GridRule` of
/// its `interior` grid; with a world, a frame that binds the environment keeps the world's grid and an `interior` grid
/// that differs refuses the bundle.
#[test]
fn environment_grids_come_from_the_interior_or_equal_the_worlds() {
    let grid = Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None };
    let mut e = env_interior();
    e.grid = Some(grid);
    reprovenance(&mut e);
    let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
    v.extend(env_sections("hangar", Some(e.clone())));
    let bundle = Bundle { sections: v.clone() };
    let frames = environment_frames(&bundle);
    assert_eq!(frames[0].grid, Some(interior_grid_rule(&grid)));
    assert_eq!(frames[0].grid.unwrap().extent, Extent::WholeFrame);
    let c = admit(v.clone()).unwrap();
    assert_eq!(c.frames()[0].grid.unwrap().gravity_um_s2, [0, 0, -9_810_000]);
    // With a world binding the hangar: equal grids admitted, a differing one refused.
    let world = |g: Option<WGrid>| {
        let mut s = frames::world(&[frames::F { parent: None, translation_um: [0; 3], environment: Some("hangar") }]);
        let Body::World(w) = &mut s.body else { unreachable!() };
        w.frames[0].grid = g;
        s
    };
    let wgrid = |gravity: [i64; 3], extent: WExtent| WGrid {
        id: "grid".into(),
        gravity_um_s2: gravity,
        inherit_gravity: false,
        extent,
        extent_provenance: Provenance::Sourced,
        note: 0,
    };
    let mut with_world = v.clone();
    with_world.push(world(Some(wgrid([0, 0, -9_810_000], WExtent::WholeFrame))));
    admit(with_world).unwrap();
    let mut differs = v.clone();
    differs.push(world(Some(wgrid([0, 0, -9_810_001], WExtent::WholeFrame))));
    refused(differs, &["environment hangar: its interior grid differs from world frame"]);
    let mut none = v;
    none.push(world(None));
    refused(none, &["its interior grid differs"]);
}

/// Lossless grid boxes (finding r10-5): an odd-millimetre width and a sub-millimetre boundary, written into a world
/// section and the `interior` section from one extraction: admitted, the worldless and world-bound sessions' rules
/// identical and classifying the same points (each boundary and one s-unit beyond, per axis); a micrometre's change in
/// either section refuses the bundle.
#[test]
fn grid_boxes_are_lossless_and_converted_once() {
    for (min_um, max_um) in [([0i64; 3], [1_001_000i64; 3]), ([250, 250, 250], [3_000_750, 3_000_750, 3_000_750])] {
        let extent = Some(GridBox { min_um, max_um });
        let grid = Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent };
        let mut e = env_interior();
        e.grid = Some(grid);
        reprovenance(&mut e);
        let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
        v.extend(env_sections("hangar", Some(e.clone())));
        let worldless = admit(v.clone()).unwrap();
        let wg = WGrid {
            id: "grid".into(),
            gravity_um_s2: [0, 0, -9_810_000],
            inherit_gravity: false,
            extent: WExtent::Box { min_um, max_um },
            extent_provenance: Provenance::Sourced,
            note: 0,
        };
        let world = |g: WGrid| {
            let mut s = frames::world(&[frames::F { parent: None, translation_um: [0; 3], environment: Some("hangar") }]);
            let Body::World(w) = &mut s.body else { unreachable!() };
            w.frames[0].grid = Some(g);
            s
        };
        let mut bound = v.clone();
        bound.push(world(wg.clone()));
        let bound = admit(bound).unwrap();
        let (a, b) = (worldless.frames()[0].grid.unwrap(), bound.frames()[0].grid.unwrap());
        assert_eq!(a, b, "one conversion");
        let Extent::Box(lo, hi) = a.extent else { panic!("a box") };
        let inside = |p: [i128; 3]| (0..3).all(|k| lo[k] <= p[k] && p[k] <= hi[k]);
        for k in 0..3 {
            let mut p = lo;
            assert!(inside(p));
            p[k] -= 1;
            assert!(!inside(p), "one s-unit below the minimum on axis {k}");
            let mut q = hi;
            assert!(inside(q));
            q[k] += 1;
            assert!(!inside(q), "one s-unit beyond the maximum on axis {k}");
        }
        // Each changed by one micrometre in either section: refused.
        let mut changed = wg.clone();
        changed.extent = WExtent::Box { min_um, max_um: [max_um[0] + 1, max_um[1], max_um[2]] };
        let mut b1 = v.clone();
        b1.push(world(changed));
        refused(b1, &["its interior grid differs"]);
        let mut e2 = e.clone();
        e2.grid = Some(Grid { extent: Some(GridBox { min_um: [min_um[0] - 1, min_um[1], min_um[2]], max_um }), ..grid });
        let mut b2 = ship_sections("ship", ship_pack(), Some(ship_interior()));
        b2.extend(env_sections("hangar", Some(e2)));
        b2.push(world(wg));
        refused(b2, &["its interior grid differs"]);
    }
}

/// The largest value in [lo, hi] that passes, for a predicate true at lo and monotone (true, then false).
fn largest(mut lo: u32, mut hi: u32, ok: impl Fn(u32) -> bool) -> u32 {
    assert!(ok(lo));
    if ok(hi) {
        return hi;
    }
    while hi - lo > 1 {
        let mid = lo + (hi - lo) / 2;
        if ok(mid) { lo = mid } else { hi = mid }
    }
    lo
}

/// The actor's slope rule at its edge (the steepest admitted `maxClimbAngle` and one µdeg steeper), the stance
/// clearance rule likewise, and review r10's actor (r 800 mm, g 400 mm, 60°), refused naming the stance.
#[test]
fn the_slope_and_clearance_rules_hold_at_their_edges() {
    let with = |f: &dyn Fn(&mut Actor)| {
        let mut a = actor();
        f(&mut a);
        let mut v = good();
        v.retain(|s| s.body.kind() != Kind::Actor);
        v.push(Section::new("Player", Body::Actor(a)));
        v
    };
    // The Player passes both rules at 50°.
    admit(good()).unwrap();
    // The slope rule binds a stance with a wide probe and a short leg gap: Crouch at spread 1,000 mm, g 350 mm.
    let slope = |a: &mut Actor| a.stances[CROUCH].ground_trace_spread_um = [1_000_000, 1_000_000];
    let edge = largest(20_000_000, 70_000_000, |t| {
        admit(with(&|a| {
            slope(a);
            a.max_climb_angle_udeg = t;
        }))
        .is_ok()
    });
    // r_g sin θ tan θ ≤ g/2 with r_g 500 mm, g 350 mm: θ ≈ 32.6°.
    assert!((32_000_000..33_000_000).contains(&edge), "{edge}");
    refused(
        with(&|a| {
            slope(a);
            a.max_climb_angle_udeg = edge + 1;
        }),
        &["actor section Player: Crouch: the slope rule"],
    );
    // The stance clearance rule binds a wide capsule on a short leg: Stand at r 800 mm, g 400 mm (review r10).
    let wide = |a: &mut Actor| {
        a.stances[STAND].size_um[0] = 800_000;
        a.stances[STAND].height_collider_um = 800_000 + 150_000 + 400_000;
        a.stances[STAND].ground_trace_spread_um = [125_000, 125_000];
        a.stances[CROUCH].ground_trace_spread_um = [125_000, 125_000];
    };
    refused(
        with(&|a| {
            wide(a);
            a.max_climb_angle_udeg = 60_000_000;
        }),
        &["Stand: the stance clearance rule"],
    );
    // (g + r) cos θ ≥ r + 2 mm: cos θ ≥ 802 / 1,200, θ ≤ 48.06°.
    let edge = largest(40_000_000, 50_000_000, |t| {
        admit(with(&|a| {
            wide(a);
            a.max_climb_angle_udeg = t;
        }))
        .is_ok()
    });
    let exact = (802.0f64 / 1200.0).acos().to_degrees() * 1e6;
    assert!((f64::from(edge) - exact).abs() < 2.0, "{edge} vs {exact}");
    refused(
        with(&|a| {
            wide(a);
            a.max_climb_angle_udeg = edge + 1;
        }),
        &["Stand: the stance clearance rule"],
    );
}

/// The leg-gap ranges (finding r19-7): a 175 mm leg gap is a legal field (the codec accepts it), but in an admissible
/// bundle the cross-section rule refuses 333,333 µm (named) and accepts 333,334 µm.
#[test]
fn the_cross_section_rule_sets_the_leg_gap_floor() {
    let with_gap = |g: u32| {
        let mut a = actor();
        a.stances[CROUCH].height_collider_um = 370_000 + 50_000 + g;
        a.stances[CROUCH].ground_trace_spread_um = [125_000, 125_000];
        let mut v = good();
        v.retain(|s| s.body.kind() != Kind::Actor);
        v.push(Section::new("Player", Body::Actor(a)));
        v
    };
    assert_eq!(2 * V_SUP_UM_S, 20_000_000);
    // The Player's crouched capsule on a 175 mm leg gap fails the stance clearance rule, which the codec checks since
    // review round 3 (Astra finding 11), and so does the bundle.
    let e = Section::new("p", Body::Actor({
        let mut a = actor();
        a.stances[CROUCH].height_collider_um = 370_000 + 50_000 + 175_000;
        a.stances[CROUCH].ground_trace_spread_um = [125_000, 125_000];
        a
    }))
    .validate()
    .unwrap_err();
    assert!(format!("{e:#}").contains("Crouch: the stance clearance rule"), "{e:#}");
    refused(with_gap(175_000), &["actor section Player: Crouch"]);
    refused(with_gap(333_333), &["Crouch: its leg gap 333333 µm is not above twice V_sup ÷ 60", "the cross-section rule"]);
    admit(with_gap(333_334)).unwrap();
}

/// §3.4's extents and triangle counts: a vehicle point at ±2¹⁸ mm accepted and at 2¹⁸ + 1 refused, an environment point
/// at ±2²⁵ mm accepted and 2²⁵ + 1 refused; the counts at 2²⁰ (a real vehicle pack) and 2²⁴ and one more; an open grid
/// object refused naming the section, the object and an edge.
#[test]
fn contact_extents_counts_and_closed_grids() {
    let edge = 1 << 18;
    let far = |p: [i32; 3]| {
        let mut pack = ship_pack();
        pack.objects.push(obj("far", Layer::Deck, vec![[[0; 3], [1, 0, 0], p]], None, None));
        let mut v = ship_sections("ship", pack, Some(ship_interior()));
        v.extend(env_sections("hangar", Some(env_interior())));
        v
    };
    admit(far([edge, -edge, edge])).unwrap();
    refused(far([0, 0, -(edge + 1)]), &["vehicle section ship: object far has a point [0, 0, -262145] mm beyond the section extent ±262144 mm"]);
    let e = 1 << 25;
    let env_far = |p: [i32; 3]| {
        let mut pack = platform();
        pack.objects.push(obj("far", Layer::Deck, vec![[[0; 3], [1, 0, 0], p]], None, None));
        let mut v = ship_sections("ship", ship_pack(), Some(ship_interior()));
        v.push(Section::new("hangar", Body::Environment(pack)));
        v.push(Section::new("hangar", Body::Interior(env_interior())));
        v
    };
    admit(env_far([e, 0, -e])).unwrap();
    refused(env_far([e + 1, 0, 0]), &["environment section hangar: object far has a point", "±33554432 mm"]);
    // The counts. The vehicle budget also holds full interiors with animated collision.
    assert!(check_triangle_count(Owner::Vehicle, 1 << 20).is_ok());
    assert!(check_triangle_count(Owner::Vehicle, (1 << 20) + 1).unwrap_err().contains("1048577 contact triangles exceed the vehicle bound 1048576"));
    assert!(check_triangle_count(Owner::Environment, 1 << 24).is_ok());
    assert!(check_triangle_count(Owner::Environment, (1 << 24) + 1).is_err());
    // A real pack at the vehicle bound (both endpoints counted), and one triangle more.
    let count = |n: usize| {
        let mut pack = ship_pack();
        let have: usize = pack.objects.iter().map(|o| o.triangles.len() + o.open_triangles.as_ref().map_or(0, Vec::len)).sum();
        pack.objects.push(obj("bulk", Layer::Deck, vec![[[0; 3], [1, 0, 0], [0, 1, 0]]; n - have], None, None));
        let mut v = ship_sections("ship", pack, Some(ship_interior()));
        v.extend(env_sections("hangar", Some(env_interior())));
        v
    };
    admit(count(1 << 20)).unwrap();
    refused(count((1 << 20) + 1), &["vehicle section ship: 1048577 contact triangles exceed the vehicle bound 1048576"]);
    // A vehicle grid object with one face missing is not closed (§5.2, finding r27-7).
    let mut open = ship_pack();
    open.objects[1].triangles.pop();
    let mut v = ship_sections("ship", open, Some(ship_interior()));
    v.extend(env_sections("hangar", Some(env_interior())));
    refused(v, &["vehicle section ship: grid object cabin is not closed: its edge"]);
}

/// The lift's step is subsumed by `V_sup` (MaxSpeed ≤ 10 m/s = V_sup; the implementation note in WP-F8's design
/// review): with the Player, every admitted lift passes, the fastest included.
#[test]
fn every_admitted_lift_passes_the_cross_section_rule_when_v_sup_does() {
    let v = ship_changed(|i, _| {
        i.lifts[0].max_speed_um_s = 10_000_000;
        i.lifts[0].easing_distance_um = 10_000_000;
    });
    let mut v = v;
    v.push(Section::new("Player", Body::Actor(actor())));
    admit(v).unwrap();
}

/// Review round 3 (Astra), finding 10: §5.2's closure is on the integer mesh after dropping degenerate triangles, the
/// ones membership ignores. A closed box grid with an extra collinear triangle on three distinct vertices is closed,
/// through merge and admission; with a face missing it is still open.
#[test]
fn a_degenerate_triangle_does_not_open_a_closed_grid() {
    let with_extra = |missing_face: bool| {
        let mut pack = ship_pack();
        let cabin = pack.objects.iter_mut().find(|o| o.layer == Layer::Grid).expect("a grid object");
        if missing_face {
            cabin.triangles.pop();
        }
        let a = cabin.triangles[0][0];
        cabin.triangles.push([a, [a[0] + 1, a[1], a[2]], [a[0] + 2, a[1], a[2]]]);
        let mut v = ship_sections("ship", pack, Some(ship_interior()));
        v.extend(env_sections("hangar", Some(env_interior())));
        v.push(Section::new("Player", Body::Actor(actor())));
        v
    };
    let merged = Bundle::merge(with_extra(false).into_iter().map(|s| Bundle { sections: vec![s] })).unwrap();
    admit(merged.sections).unwrap();
    refused(with_extra(true), &["grid object cabin is not closed"]);
}
