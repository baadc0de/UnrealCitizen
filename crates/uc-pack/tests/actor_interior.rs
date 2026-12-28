//! The `actor` (kind 7) and `interior` (kind 8) sections, schema 1 (WP-F8 §3.6, §10 PR 1): round trips, the wire
//! written field by field from the brief, the decoder's refusals, and every single-section admission bound of §3.4 at
//! its admitted value and one unit beyond, the refusal naming the field.
use uc_pack::actor::{self, Actor};
use uc_pack::interior::{
    self, ApertureRow, CallSource, DoorVerb, Gateway, Grid, GridBox, Interior, Ladder, LadderClip, LadderEnd, Lift, Link,
    Owner, Seat, Sensor, Stop, playable, role,
};
use uc_pack::{Body, Bundle, Kind};

fn actor() -> Actor {
    serde_json::from_str(include_str!("../fixtures/actor.json")).unwrap()
}
fn resealed(mut body: Vec<u8>) -> Vec<u8> {
    let checksum = blake3::hash(&body);
    body.extend(checksum.as_bytes());
    body
}
/// The single section's payload of an encoded one-section bundle, and where it starts.
fn payload(bytes: &[u8], id: &str) -> (usize, Vec<u8>) {
    let len_at = 8 + 8 + 4 + 4 + 8 + id.len();
    let len = u64::from_le_bytes(bytes[len_at..len_at + 8].try_into().unwrap()) as usize;
    (len_at + 8, bytes[len_at + 8..len_at + 8 + len].to_vec())
}
/// The first refusal message of validating `body`, or `None` when accepted.
fn refusal(body: Body) -> Option<String> {
    Bundle::single("s", body).check_sections().err().map(|e| format!("{e:#}"))
}
#[track_caller]
fn refused(body: Body, needle: &str) {
    let e = refusal(body).unwrap_or_else(|| panic!("accepted; expected a refusal naming {needle:?}"));
    assert!(e.contains(needle), "{e}\n  (expected it to name {needle:?})");
}
#[track_caller]
fn accepted(body: Body) {
    if let Some(e) = refusal(body) {
        panic!("refused: {e}");
    }
}

// ---------------------------------------------------------------------------------------------------------------
// actor
// ---------------------------------------------------------------------------------------------------------------

#[test]
fn the_actor_round_trips_with_its_kind_schema_and_summary() {
    assert_eq!((Kind::Actor.code(), Kind::Actor.schema(), Kind::Actor.schemas(), Kind::Actor.name()), (7, 1, &[1][..], "actor"));
    let bundle = Bundle::single("Player", Body::Actor(actor()));
    let bytes = bundle.encode().unwrap();
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded, bundle);
    let summary = decoded.summary().unwrap();
    assert!(summary.starts_with("section=actor schema=1 id=Player "), "{summary}");
    assert!(summary.contains("stand_r_h_hc_um=360000/150000/1100000"), "{summary}");
    // The Player's leg gaps (§3.1.2): Stand 590 mm, Crouch 350 mm.
    let a = actor();
    assert_eq!(a.stances[actor::STAND].leg_gap_um(), Some(590_000));
    assert_eq!(a.stances[actor::CROUCH].leg_gap_um(), Some(350_000));
    assert_eq!(actor::GAITS[usize::from(a.default_gait)], "RunFast");
}

/// The wire layout, written here field by field from WP-F8 §3.6's table (not from the derive): five GUIDs, each
/// stance's dimensions, the two speed rows, the two modifier rows, the scalars, the flag, the gait, then the
/// provenance strings. Distinguishable values at every position, so a swapped field fails.
#[test]
fn the_actor_wire_follows_the_brief() {
    let mut a = actor();
    for (i, s) in a.stances.iter_mut().enumerate() {
        let b = 1_000 * i as u32;
        s.size_um = [300_000 + b, 300_001 + b, 100_000 + b];
        s.height_collider_um = 1_000_000 + b;
        s.ground_contact_eps_um = 10_000 + b;
        s.ground_trace_spread_um = [200_000 + b, 200_001 + b];
        s.pivot_um = [1 + b as i32, -2 - b as i32, 3];
        s.view_offset_um = [4, 5 + b as i32, -6];
    }
    a.stances[actor::STAND_ARMED].capsule_axis_ppm = [7, 8, 9];
    a.stances[actor::SEATED].capsule_axis_ppm = [-10, 11, 12];
    a.speeds_um_s = [std::array::from_fn(|i| 100 + i as u32), std::array::from_fn(|i| 200 + i as u32)];
    a.modifiers_ppm = [[301, 302, 303, 0], [401, 402, 403, 0]];
    (a.inertia_ppm, a.inertia_accel_ppm) = (50_000_001, 50_000_002);
    (a.max_climb_angle_udeg, a.min_fall_angle_udeg, a.min_slide_angle_udeg) = (50_000_003, 50_000_004, 50_000_005);
    (a.mass_g, a.max_vel_ground_um_s, a.time_impulse_recover_us) = (110_006, 32_000_007, 1_000_008);
    a.jump_height_um = 500_009;
    a.use_jump = true;
    a.default_gait = 3;
    let mut want = Vec::new();
    let u = |w: &mut Vec<u8>, v: u32| w.extend(v.to_le_bytes());
    let i = |w: &mut Vec<u8>, v: i32| w.extend(v.to_le_bytes());
    for g in &a.stance_rows {
        want.extend(g);
    }
    for s in &a.stances {
        s.size_um.iter().for_each(|v| u(&mut want, *v));
        u(&mut want, s.height_collider_um);
        u(&mut want, s.ground_contact_eps_um);
        s.ground_trace_spread_um.iter().for_each(|v| u(&mut want, *v));
        s.capsule_axis_ppm.iter().for_each(|v| i(&mut want, *v));
        s.pivot_um.iter().for_each(|v| i(&mut want, *v));
        s.view_offset_um.iter().for_each(|v| i(&mut want, *v));
    }
    a.speeds_um_s.iter().flatten().for_each(|v| u(&mut want, *v));
    a.modifiers_ppm.iter().flatten().for_each(|v| u(&mut want, *v));
    for v in [
        a.inertia_ppm,
        a.inertia_accel_ppm,
        a.air_control_ppm,
        a.air_resistance_ppm,
        a.max_climb_angle_udeg,
        a.min_fall_angle_udeg,
        a.min_slide_angle_udeg,
        a.mass_g,
        a.max_vel_ground_um_s,
        a.time_impulse_recover_us,
        a.jump_height_um,
    ] {
        u(&mut want, v);
    }
    want.push(1);
    want.push(3);
    want.extend((a.provenance.len() as u64).to_le_bytes());
    for p in &a.provenance {
        want.extend((p.len() as u64).to_le_bytes());
        want.extend(p.as_bytes());
    }
    let bytes = Bundle::single("Player", Body::Actor(a.clone())).encode().unwrap();
    assert_eq!(payload(&bytes, "Player").1, want, "the payload is §3.6's layout");
    let (decoded, _) = Bundle::decode(&bytes).unwrap();
    assert_eq!(decoded.sections[0].body, Body::Actor(a));
}

/// The decoder refuses what it cannot read (§3.6): a `jumpHeight` of 0xFFFF_FFFF µm (encodable, beyond the 1,000 mm
/// bound), a flag byte of 2, a payload truncated by a byte, one with a trailing byte; and the encoder refuses the
/// first in memory.
#[test]
fn the_actor_decoder_refuses_what_it_cannot_read() {
    let good = Bundle::single("Player", Body::Actor(actor())).encode().unwrap();
    let (at, pay) = payload(&good, "Player");
    let body = &good[..good.len() - 32];
    // jumpHeight's offset: after 5 GUIDs, 5 stances of 16 words, 22 speed and modifier words and 10 scalars.
    let jump = 5 * 16 + 5 * 16 * 4 + (14 + 8) * 4 + 10 * 4;
    assert_eq!(u32::from_le_bytes(pay[jump..jump + 4].try_into().unwrap()), 500_000);
    let mut patched = body.to_vec();
    patched[at + jump..at + jump + 4].copy_from_slice(&u32::MAX.to_le_bytes());
    let e = format!("{:#}", Bundle::decode(&resealed(patched)).unwrap_err());
    assert!(e.contains("jumpHeight (µm) = 4294967295"), "{e}");
    refused(Body::Actor(Actor { jump_height_um: u32::MAX, ..actor() }), "jumpHeight");
    // The useJump flag: 2 is not a bool.
    let mut patched = body.to_vec();
    assert_eq!(patched[at + jump + 4], 1);
    patched[at + jump + 4] = 2;
    assert!(Bundle::decode(&resealed(patched)).is_err());
    // Truncated by a byte, and one byte too long, with the lengths adjusted so only the payload is wrong.
    for delta in [-1i64, 1] {
        let mut p = pay.clone();
        if delta < 0 {
            p.pop();
        } else {
            p.push(0);
        }
        let mut bytes = body[..at - 8].to_vec();
        bytes.extend((p.len() as u64).to_le_bytes());
        bytes.extend(&p);
        let e = format!("{:#}", Bundle::decode(&resealed(bytes)).unwrap_err());
        assert!(e.contains("actor section Player"), "{delta}: {e}");
    }
}

/// Every single-section bound of §3.4 on the actor at its admitted value (accepted) and one unit beyond (refused,
/// naming the field), and the fixed requirements (`airControl`, `airResistance`, `groundSlopeSpeedScale` 0, the
/// upright axis, a gait code, one provenance per field).
#[test]
fn the_actor_bounds_hold_at_their_edges() {
    let with = |f: &dyn Fn(&mut Actor)| {
        let mut a = actor();
        f(&mut a);
        Body::Actor(a)
    };
    // Radius [150, 800] mm (the Stand row; its height keeps the leg gap in range).
    for (r, ok) in [(150_000, true), (149_999, false), (800_000, true), (800_001, false), (9_999, false)] {
        let b = with(&|a| {
            a.stances[actor::STAND].size_um[0] = r;
            a.stances[actor::STAND].height_collider_um = r + 150_000 + 590_000;
        });
        if ok { accepted(b) } else { refused(b, "Stand: radius size[0]") }
    }
    for (h, ok) in [(25_000, true), (24_999, false), (300_000, true), (300_001, false)] {
        let b = with(&|a| {
            a.stances[actor::CROUCH].size_um[2] = h;
            a.stances[actor::CROUCH].height_collider_um = 370_000 + h + 350_000;
        });
        if ok { accepted(b) } else { refused(b, "Crouch: half-segment size[2]") }
    }
    // The leg gap field: [175, 1,200] mm, 174.999 mm refused by the codec (at 20°, where the slope and clearance rules,
    // also the codec's since review round 3, hold for the Player's crouched probe).
    for (g, ok) in [(175_000, true), (174_999, false), (1_200_000, true), (1_200_001, false)] {
        let b = with(&|a| {
            a.stances[actor::CROUCH].height_collider_um = 370_000 + 50_000 + g;
            a.max_climb_angle_udeg = 20_000_000;
        });
        if ok { accepted(b) } else { refused(b, "Crouch: leg gap") }
    }
    refused(with(&|a| a.stances[actor::LADDER].height_collider_um = 390_000 + 150_000), "Ladder: heightCollider");
    for (s, ok) in [(125_000, true), (124_999, false), (1_000_000, true), (1_000_001, false)] {
        let b = with(&|a| a.stances[actor::SEATED].ground_trace_spread_um[1] = s);
        if ok { accepted(b) } else { refused(b, "Seated: groundTraceSpreadSizes[1]") }
    }
    for (j, ok) in [(0, true), (1_000_000, true), (1_000_001, false)] {
        let b = with(&|a| a.jump_height_um = j);
        if ok { accepted(b) } else { refused(b, "jumpHeight") }
    }
    for (v, ok) in [(15_000_000, true), (15_000_001, false)] {
        let b = with(&|a| a.speeds_um_s[1][5] = v);
        if ok { accepted(b) } else { refused(b, "Crouch: sprintSpeed") }
    }
    for (v, ok) in [(1_000_000, true), (1_000_001, false)] {
        let b = with(&|a| a.modifiers_ppm[0][2] = v);
        if ok { accepted(b) } else { refused(b, "standing: backwardSpeedScale") }
    }
    refused(with(&|a| a.modifiers_ppm[1][3] = 1), "crouched: groundSlopeSpeedScale");
    for (v, ok) in [(25_000_000, true), (24_999_999, false), (60_000_000, true), (60_000_001, false)] {
        let b = with(&|a| a.inertia_accel_ppm = v);
        if ok { accepted(b) } else { refused(b, "inertiaAccel") }
    }
    for (v, ok) in [(20_000_000, true), (19_999_999, false), (70_000_001, false)] {
        let b = with(&|a| a.max_climb_angle_udeg = v);
        if ok { accepted(b) } else { refused(b, "maxClimbAngle") }
    }
    // 70° is within the field, where the Player's probes fail the slope rule (the codec's since review round 3).
    let e = refusal(with(&|a| a.max_climb_angle_udeg = 70_000_000)).expect("refused");
    assert!(e.contains("the slope rule") && !e.contains("maxClimbAngle (µdeg)"), "{e}");
    for (v, ok) in [(90_000_000, true), (90_000_001, false)] {
        let b = with(&|a| a.min_slide_angle_udeg = v);
        if ok { accepted(b) } else { refused(b, "minSlideAngle") }
    }
    refused(with(&|a| a.air_control_ppm = 1), "airControl");
    refused(with(&|a| a.air_resistance_ppm = 1), "airResistance");
    refused(with(&|a| a.stances[actor::CROUCH].capsule_axis_ppm = [0, 1, 999_999]), "Crouch: capsuleAxis");
    accepted(with(&|a| a.stances[actor::SEATED].capsule_axis_ppm = [0, 1, 999_999]));
    refused(with(&|a| a.default_gait = 6), "default gait 6");
    refused(with(&|a| { a.provenance.pop(); }), "provenance has 56 entries");
    refused(with(&|a| a.provenance[3] = String::new()), "provenance of stance_row.Ladder is empty");
}

// ---------------------------------------------------------------------------------------------------------------
// interior
// ---------------------------------------------------------------------------------------------------------------

const GATE: u32 = 0;
const LANDING_0: u32 = 1;
const LANDING_2: u32 = 2;
const GATEWAY: u32 = 3;
const FREE_A: u32 = 4;
const FREE_B: u32 = 5;
const GEAR: u32 = 6;
const OTHER: u32 = 7;
const SENSED: u32 = 8;

fn door(open: u32, close: u32, origin: [i32; 3]) -> ApertureRow {
    ApertureRow {
        role: role::DOOR,
        open_ticks: open,
        close_ticks: close,
        open_play_ticks: open + 1,
        close_play_ticks: close,
        playable: playable::BOTH,
        initial_locked: false,
        origin_mm: origin,
    }
}
fn clip(k: i32) -> LadderClip {
    LadderClip { displacement_um: [k, -k, 2 * k], rotation: [0, 0, 0, 1 << 30], duration_ticks: 30 + k as u32 }
}
fn end(k: u32) -> LadderEnd {
    LadderEnd {
        radius_walking_um: 500_000 + k,
        radius_running_um: 700_000 + k,
        radius_offset_um: 100_000 + k,
        approach_angle_udeg: 45_000_000 + k,
        facing_angle_udeg: k,
        remount_delay_ticks: 30 + k,
    }
}
/// A ladder with distinct flags and 2.5 rungs of animation travel (§3.6's fixture).
fn ladder() -> Ladder {
    let mut clips: [LadderClip; 9] = std::array::from_fn(|i| clip(i as i32 + 1));
    clips[1].displacement_um = [0, 0, -2_000_000];
    Ladder {
        entity: "ladder-1".into(),
        origin_mm: [100, -200, 300],
        rotation: [0, 0, 0, 1 << 30],
        height_um: 7_250_000,
        auto_mountable: true,
        bottom: end(1),
        top: end(2),
        player_horizontal_offset_um: 400_000,
        mount_climb_from_bottom_um: 500_000,
        stop_climb_from_bottom_um: 300_000,
        stop_climb_from_top_back_um: 1_000_000,
        stop_climb_from_top_left_um: 1_100_000,
        stop_climb_from_top_right_um: 1_200_000,
        exit_back: false,
        exit_left: true,
        exit_right: false,
        speed_up: 2_000_000,
        speed_down: 2_500_000,
        sprint_up_scale: 1_500_000,
        sprint_down_scale: 1_250_000,
        acceleration: 8_000_000,
        inertia_decay_rate: 9_000_000,
        ignore_static_collisions: true,
        travel_ppm: 2_500_000,
        climb_rise_um: 1_000_000,
        clips,
    }
}
/// A vehicle interior with every part: a three-stop lift (gate, two landing doors, a gateway, two call sources), a
/// sensor, two links between free doors, a ladder and a seat.
fn rich() -> Interior {
    let mut apertures = vec![door(30, 30, [0, 0, -7_000]); 9];
    apertures[FREE_A as usize] = door(45, 40, [1_000, 2_000, 0]);
    apertures[GEAR as usize] = ApertureRow::fixed(role::GEAR);
    apertures[OTHER as usize] = ApertureRow::fixed(role::OTHER);
    let mut i = Interior {
        owner: Owner::Vehicle.code(),
        grid: Some(Grid { gravity_um_s2: [0, 0, -9_810_000], inherit: false, extent: None }),
        apertures,
        lifts: vec![Lift {
            entity: "lift-1".into(),
            max_speed_um_s: 3_500_000,
            easing_distance_um: 5_100_000,
            open_wait_ticks: 240,
            queue_wait_ticks: 120,
            idling_ticks: 600,
            carriage: vec![0, 1],
            carriage_lo_mm: [-1_000, -1_000, -8_000],
            carriage_hi_mm: [1_000, 1_000, -7_000],
            gates: vec![GATE],
            stops: vec![
                Stop { position_mm: [0, 0, -14_650], landing_doors: vec![LANDING_0] },
                Stop { position_mm: [0, 0, -7_875], landing_doors: vec![] },
                Stop { position_mm: [0, 0, -500], landing_doors: vec![LANDING_2] },
            ],
            gateways: vec![Gateway { aperture: GATEWAY, arrived: 0b110 }],
            rest: 1,
            sources: vec![
                CallSource { entity: "button".into(), interaction: "Call".into(), stop: 0, verbs: vec![DoorVerb { aperture: GATEWAY, verb: 1 }] },
                CallSource { entity: "panel".into(), interaction: "Exit Ship".into(), stop: 0, verbs: vec![DoorVerb { aperture: GATEWAY, verb: 1 }] },
            ],
        }],
        sensors: vec![Sensor { lo_mm: [-500, -500, -500], hi_mm: [500, 500, 500], apertures: vec![SENSED], exit_delay_ticks: 30 }],
        links: vec![
            Link { source: FREE_A, on: 1, target: FREE_B, verb: 1 },
            Link { source: FREE_A, on: 2, target: FREE_B, verb: 2 },
        ],
        ladders: vec![ladder()],
        seats: vec![Seat {
            pose: 0,
            enter_ticks: 60,
            retract_ticks: 0,
            select_ticks: 30,
            deselect_ticks: 30,
            deploy_ticks: 90,
            exit_ticks: 45,
            exit_position_um: [1_234_567, -2_345_678, 345_678],
            exit_rotation: [0, 0, 0, 1 << 30],
        }],
        provenance: vec![],
    };
    reprovenance(&mut i);
    i
}
fn reprovenance(i: &mut Interior) {
    i.provenance = i.provenance_rows().into_iter().map(|r| format!("test:{r}")).collect();
}
fn with(f: impl FnOnce(&mut Interior)) -> Body {
    let mut i = rich();
    f(&mut i);
    reprovenance(&mut i);
    Body::Interior(i)
}
fn environment(f: impl FnOnce(&mut Interior)) -> Body {
    let mut i = Interior::inert(Owner::Environment, 2);
    f(&mut i);
    reprovenance(&mut i);
    Body::Interior(i)
}

#[test]
fn the_interior_round_trips_with_its_kind_schema_and_summary() {
    assert_eq!(
        (Kind::Interior.code(), Kind::Interior.schema(), Kind::Interior.schemas(), Kind::Interior.name()),
        (8, 1, &[1][..], "interior")
    );
    for i in [rich(), Interior::inert(Owner::Environment, 3), Interior::inert(Owner::Vehicle, 0)] {
        let bundle = Bundle::single("ship", Body::Interior(i));
        let (decoded, _) = Bundle::decode(&bundle.encode().unwrap()).unwrap();
        assert_eq!(decoded, bundle);
    }
    let summary = Bundle::single("ship", Body::Interior(rich())).summary().unwrap();
    assert!(summary.contains("owner=vehicle grid=true apertures=9 doors/gear/other=7/1/1 lifts=1 sensors=1 links=2 ladders=1 seats=1"), "{summary}");
    // The fixture migration's interior: every aperture a door with zero ticks, no playable end, empty lists.
    let inert = Interior::inert(Owner::Vehicle, 2);
    assert!(inert.apertures.iter().all(|a| *a == ApertureRow::fixed(role::DOOR)));
    assert!(inert.grid.is_none() && inert.lifts.is_empty() && inert.seats.is_empty());
}

/// The ladder's wire (§3.6, its row written field by field from the brief): an interior with only a ladder, whose
/// `autoMountable`, three exit flags and `userIgnoreStaticCollisions` alternate and whose `animationTravelDistance` is
/// 2.5 rungs (2,500,000 ppm).
#[test]
fn the_ladder_wire_follows_the_brief() {
    let l = ladder();
    assert_eq!(l.travel_ppm, 2_500_000);
    let mut i = Interior::inert(Owner::Vehicle, 0);
    i.ladders = vec![l.clone()];
    reprovenance(&mut i);
    let mut want = Vec::new();
    let u = |w: &mut Vec<u8>, v: u32| w.extend(v.to_le_bytes());
    let s = |w: &mut Vec<u8>, v: i32| w.extend(v.to_le_bytes());
    let n = |w: &mut Vec<u8>, v: usize| w.extend((v as u64).to_le_bytes());
    want.push(1); // owner: vehicle
    want.push(0); // no grid
    for _ in 0..3 {
        n(&mut want, 0); // apertures, lifts, sensors
    }
    n(&mut want, 0); // links
    n(&mut want, 1); // ladders
    n(&mut want, l.entity.len());
    want.extend(l.entity.as_bytes());
    l.origin_mm.iter().for_each(|v| s(&mut want, *v));
    l.rotation.iter().for_each(|v| s(&mut want, *v));
    u(&mut want, l.height_um);
    want.push(1); // autoMountable
    for e in [&l.bottom, &l.top] {
        for v in [e.radius_walking_um, e.radius_running_um, e.radius_offset_um, e.approach_angle_udeg, e.facing_angle_udeg, e.remount_delay_ticks] {
            u(&mut want, v);
        }
    }
    for v in [
        l.player_horizontal_offset_um,
        l.mount_climb_from_bottom_um,
        l.stop_climb_from_bottom_um,
        l.stop_climb_from_top_back_um,
        l.stop_climb_from_top_left_um,
        l.stop_climb_from_top_right_um,
    ] {
        u(&mut want, v);
    }
    want.extend([0, 1, 0]); // back, left, right
    for v in [l.speed_up, l.speed_down, l.sprint_up_scale, l.sprint_down_scale, l.acceleration, l.inertia_decay_rate] {
        u(&mut want, v);
    }
    want.push(1); // userIgnoreStaticCollisions
    u(&mut want, 2_500_000);
    u(&mut want, l.climb_rise_um);
    for c in &l.clips {
        c.displacement_um.iter().for_each(|v| s(&mut want, *v));
        c.rotation.iter().for_each(|v| s(&mut want, *v));
        u(&mut want, c.duration_ticks);
    }
    n(&mut want, 0); // seats
    n(&mut want, i.provenance.len());
    for p in &i.provenance {
        n(&mut want, p.len());
        want.extend(p.as_bytes());
    }
    let bytes = Bundle::single("ship", Body::Interior(i.clone())).encode().unwrap();
    assert_eq!(payload(&bytes, "ship").1, want, "the payload is §3.6's layout");
    // A flag byte of 2 refused; the payload truncated by a byte refused.
    let (at, pay) = payload(&bytes, "ship");
    let body = &bytes[..bytes.len() - 32];
    let flag = 1 + 1 + 5 * 8 + 8 + l.entity.len() + 7 * 4 + 4;
    assert_eq!(pay[flag], 1);
    let mut patched = body.to_vec();
    patched[at + flag] = 2;
    assert!(Bundle::decode(&resealed(patched)).is_err());
    let mut p = pay.clone();
    p.pop();
    let mut cut = body[..at - 8].to_vec();
    cut.extend((p.len() as u64).to_le_bytes());
    cut.extend(&p);
    let e = format!("{:#}", Bundle::decode(&resealed(cut)).unwrap_err());
    assert!(e.contains("interior section ship"), "{e}");
}

/// The other rows' wire, field by field: the grid (a box), an aperture row, a lift, a sensor, a link and a seat.
#[test]
fn the_interior_rows_wire_follows_the_brief() {
    let mut i = Interior::inert(Owner::Environment, 1);
    i.grid = Some(Grid {
        gravity_um_s2: [1, -2, -9_810_000],
        inherit: true,
        extent: Some(GridBox { min_um: [250, -3, 4], max_um: [3_000_750, 5, 6] }),
    });
    i.apertures[0] = ApertureRow {
        role: role::DOOR,
        open_ticks: 7,
        close_ticks: 8,
        open_play_ticks: 9,
        close_play_ticks: 10,
        playable: playable::OPEN,
        initial_locked: true,
        origin_mm: [11, -12, 13],
    };
    reprovenance(&mut i);
    let mut want = vec![2u8, 1];
    for v in [1i64, -2, -9_810_000] {
        want.extend(v.to_le_bytes());
    }
    want.push(1); // inherit
    want.push(1); // extent: a box
    for v in [250i64, -3, 4, 3_000_750, 5, 6] {
        want.extend(v.to_le_bytes());
    }
    want.extend(1u64.to_le_bytes());
    want.push(1);
    for v in [7u32, 8, 9, 10] {
        want.extend(v.to_le_bytes());
    }
    want.extend([1, 1]); // playable, initial_locked
    for v in [11i32, -12, 13] {
        want.extend(v.to_le_bytes());
    }
    for _ in 0..5 {
        want.extend(0u64.to_le_bytes()); // lifts, sensors, links, ladders, seats
    }
    want.extend((i.provenance.len() as u64).to_le_bytes());
    for p in &i.provenance {
        want.extend((p.len() as u64).to_le_bytes());
        want.extend(p.as_bytes());
    }
    let bytes = Bundle::single("env", Body::Interior(i)).encode().unwrap();
    assert_eq!(payload(&bytes, "env").1, want);

    // A vehicle's lift, sensor, link and seat rows.
    let r = rich();
    let lift = &r.lifts[0];
    let mut w = Vec::new();
    let n = |w: &mut Vec<u8>, v: usize| w.extend((v as u64).to_le_bytes());
    let text = |w: &mut Vec<u8>, s: &str| {
        w.extend((s.len() as u64).to_le_bytes());
        w.extend(s.as_bytes());
    };
    text(&mut w, &lift.entity);
    for v in [lift.max_speed_um_s, lift.easing_distance_um, lift.open_wait_ticks, lift.queue_wait_ticks, lift.idling_ticks] {
        w.extend(v.to_le_bytes());
    }
    n(&mut w, 2);
    w.extend(0u32.to_le_bytes());
    w.extend(1u32.to_le_bytes());
    lift.carriage_lo_mm.iter().chain(&lift.carriage_hi_mm).for_each(|v| w.extend(v.to_le_bytes()));
    n(&mut w, 1);
    w.extend(GATE.to_le_bytes());
    n(&mut w, 3);
    for s in &lift.stops {
        s.position_mm.iter().for_each(|v| w.extend(v.to_le_bytes()));
        n(&mut w, s.landing_doors.len());
        s.landing_doors.iter().for_each(|v| w.extend(v.to_le_bytes()));
    }
    n(&mut w, 1);
    w.extend(GATEWAY.to_le_bytes());
    w.push(0b110);
    w.extend(1u32.to_le_bytes());
    n(&mut w, 2);
    for s in &lift.sources {
        text(&mut w, &s.entity);
        text(&mut w, &s.interaction);
        w.extend(s.stop.to_le_bytes());
        n(&mut w, 1);
        w.extend(GATEWAY.to_le_bytes());
        w.push(1);
    }
    let encoded = uc_pack_options_serialize(lift);
    assert_eq!(encoded, w, "the lift row");
    let s = &r.sensors[0];
    let mut w = Vec::new();
    s.lo_mm.iter().chain(&s.hi_mm).for_each(|v| w.extend(v.to_le_bytes()));
    n(&mut w, 1);
    w.extend(SENSED.to_le_bytes());
    w.extend(30u32.to_le_bytes());
    assert_eq!(uc_pack_options_serialize(s), w, "the sensor row");
    let l = &r.links[1];
    let mut w = FREE_A.to_le_bytes().to_vec();
    w.push(2);
    w.extend(FREE_B.to_le_bytes());
    w.push(2);
    assert_eq!(uc_pack_options_serialize(l), w, "the link row");
    let seat = &r.seats[0];
    let mut w = Vec::new();
    for v in [seat.pose, seat.enter_ticks, seat.retract_ticks, seat.select_ticks, seat.deselect_ticks, seat.deploy_ticks, seat.exit_ticks] {
        w.extend(v.to_le_bytes());
    }
    seat.exit_position_um.iter().chain(&seat.exit_rotation).for_each(|v| w.extend(v.to_le_bytes()));
    assert_eq!(uc_pack_options_serialize(seat), w, "the seat row");
    // And the rows sit in the whole payload in that order.
    let bytes = Bundle::single("ship", Body::Interior(r.clone())).encode().unwrap();
    let (_, pay) = payload(&bytes, "ship");
    let lift_bytes = uc_pack_options_serialize(lift);
    assert!(pay.windows(lift_bytes.len()).any(|x| x == lift_bytes.as_slice()));
}
/// pack v2's bincode options, as the codec uses them (fixint, little-endian).
fn uc_pack_options_serialize<T: serde::Serialize>(v: &T) -> Vec<u8> {
    use bincode::Options;
    bincode::DefaultOptions::new().with_fixint_encoding().with_little_endian().serialize(v).unwrap()
}

#[test]
fn the_interior_decoder_refuses_tags_it_cannot_read() {
    // A grid extent tag of 2 (a sphere has no wire form for an interior), and an owner of 3.
    let mut i = Interior::inert(Owner::Environment, 0);
    i.grid = Some(Grid { gravity_um_s2: [0, 0, -1], inherit: false, extent: None });
    reprovenance(&mut i);
    let bytes = Bundle::single("env", Body::Interior(i)).encode().unwrap();
    let (at, pay) = payload(&bytes, "env");
    let tag = 1 + 1 + 24 + 1;
    assert_eq!(pay[tag], 0);
    let mut patched = bytes[..bytes.len() - 32].to_vec();
    patched[at + tag] = 2;
    assert!(Bundle::decode(&resealed(patched)).is_err(), "extent tag 2");
    let mut patched = bytes[..bytes.len() - 32].to_vec();
    patched[at] = 3;
    let e = format!("{:#}", Bundle::decode(&resealed(patched)).unwrap_err());
    assert!(e.contains("owner 3"), "{e}");
}

#[test]
fn the_rich_interior_and_its_edges_are_accepted() {
    accepted(Body::Interior(rich()));
    // A vehicle point at ±2¹⁸ mm, an environment point at ±2²⁵ mm.
    let v = 1 << 18;
    accepted(with(|i| i.apertures[FREE_A as usize].origin_mm = [v, -v, 0]));
    accepted(with(|i| { i.sensors[0].lo_mm = [-v, -500, -500]; i.sensors[0].hi_mm = [-v + 1_000, 500, 500] }));
    accepted(with(|i| { i.sensors[0].hi_mm = [500, 500, v]; i.sensors[0].lo_mm = [-500, -500, v - 1_000] }));
    accepted(with(|i| i.ladders[0].origin_mm = [0, 0, v]));
    accepted(with(|i| i.seats[0].exit_position_um = [v * 1_000, 0, 0]));
    accepted(with(|i| i.lifts[0].stops[0].position_mm = [0, 0, -14_650]));
    let e = 1 << 25;
    accepted(environment(|i| i.apertures[0].origin_mm = [e, 0, -e]));
    accepted(environment(|i| {
        i.grid = Some(Grid { gravity_um_s2: [0, 0, -(1 << 30)], inherit: false, extent: Some(GridBox { min_um: [-(e as i64) * 1_000; 3], max_um: [(e as i64) * 1_000; 3] }) })
    }));
}

/// An `interior` position — a sensor corner, a stop, a door origin, a ladder origin or a seat exit end — one
/// millimetre beyond its section's extent (findings r7-13, r9-13), and a door origin at 300,000 mm (legal in an
/// environment, refused in a vehicle; finding r13-8).
#[test]
fn positions_beyond_the_section_extent_are_refused() {
    let v = (1 << 18) + 1;
    refused(with(|i| i.apertures[FREE_A as usize].origin_mm = [0, -v, 0]), "aperture 4: door origin");
    refused(with(|i| { i.sensors[0].lo_mm = [-v, -500, -500]; i.sensors[0].hi_mm = [-v + 1_000, 500, 500] }), "sensor 0: lo corner");
    refused(with(|i| i.lifts[0].stops[2].position_mm = [0, 0, v]), "lift lift-1: stop 2");
    refused(with(|i| i.ladders[0].origin_mm = [v, 0, 0]), "ladder ladder-1: origin");
    refused(with(|i| i.seats[0].exit_position_um = [0, 0, (1 << 18) * 1_000 + 1]), "exit end");
    refused(with(|i| i.lifts[0].carriage_hi_mm = [v, 1_000, -7_000]), "carriage AABB hi");
    let e = (1 << 25) + 1;
    refused(environment(|i| i.apertures[1].origin_mm = [0, 0, e]), "aperture 1: door origin");
    refused(
        environment(|i| i.grid = Some(Grid { gravity_um_s2: [0; 3], inherit: false, extent: Some(GridBox { min_um: [0; 3], max_um: [0, 0, e as i64 * 1_000] }) })),
        "grid box bound",
    );
    accepted(environment(|i| i.apertures[0].origin_mm = [300_000, 0, 0]));
    refused(with(|i| i.apertures[FREE_A as usize].origin_mm = [300_000, 0, 0]), "door origin");
}

#[test]
fn lift_bounds_hold_at_their_edges() {
    // EasingDistance 0: refused by name before any division; the least value the acceleration bound admits for the
    // lift's MaxSpeed (⌈v² ÷ 10⁷⌉ µm) accepted and one less refused.
    refused(with(|i| i.lifts[0].easing_distance_um = 0), "EasingDistance is 0");
    let least = (3_500_000u64 * 3_500_000).div_ceil(10_000_000) as u32;
    assert_eq!(least, 1_225_000);
    accepted(with(|i| i.lifts[0].easing_distance_um = least));
    refused(with(|i| i.lifts[0].easing_distance_um = least - 1), "lift lift-1: acceleration");
    // The other end: a ≥ 0.1 m/s², E ≤ v² ÷ (2 · 10⁵).
    let most = (3_500_000u64 * 3_500_000 / 200_000) as u32;
    accepted(with(|i| i.lifts[0].easing_distance_um = most));
    refused(with(|i| i.lifts[0].easing_distance_um = most + 1), "acceleration");
    for (v, ok) in [(500_000, true), (499_999, false), (10_000_000, true), (10_000_001, false)] {
        let b = with(|i| {
            i.lifts[0].max_speed_um_s = v;
            i.lifts[0].easing_distance_um = ((u64::from(v) * u64::from(v)).div_ceil(1_000_000)) as u32;
        });
        if ok { accepted(b) } else { refused(b, "MaxSpeed") }
    }
    accepted(with(|i| i.lifts[0].open_wait_ticks = 720));
    accepted(with(|i| i.lifts[0].open_wait_ticks = 7_200));
    refused(with(|i| i.lifts[0].open_wait_ticks = 7_201), "OpenWaitTime");
    for (w, ok) in [(600, true), (601, false)] {
        let b = with(|i| i.lifts[0].queue_wait_ticks = w);
        if ok { accepted(b) } else { refused(b, "QueueWaitTime") }
    }
    accepted(with(|i| i.lifts[0].idling_ticks = 36_000));
    refused(with(|i| i.lifts[0].idling_ticks = 36_001), "IdlingPeriod");
    refused(with(|i| i.lifts[0].stops.truncate(1)), "1 stops");
    refused(
        with(|i| {
            let last = i.lifts[0].stops[2].clone();
            i.lifts[0].stops.extend(std::iter::repeat_n(last, 6));
        }),
        "9 stops",
    );
    refused(with(|i| i.lifts[0].stops[1].position_mm = [1, 0, -7_875]), "2 pack axes");
    refused(with(|i| i.lifts[0].stops[1].position_mm = [0, 0, -100]), "not strictly monotone");
    accepted(with(|i| i.lifts[0].stops[2].position_mm = [0, 0, 64_000 - 14_650]));
    refused(with(|i| i.lifts[0].stops[2].position_mm = [0, 0, 64_001 - 14_650]), "longest leg 64001 mm");
    refused(with(|i| i.lifts[0].rest = 3), "rest stop 3");
    refused(with(|i| i.lifts[0].gateways[0].arrived = 0b1000), "beyond its 3 stops");
}

/// An aperture in two roles of one lift — gate and gateway, gate and landing door, landing door and gateway — named
/// by lift, stop and aperture (finding r7-12); one bound to two lifts; a gear or other aperture bound to a lift or a
/// sensor; a lift-bound door or a sensor-bound door without both playable bits (finding r34-k4).
#[test]
fn lift_and_sensor_bindings_are_checked() {
    refused(with(|i| i.lifts[0].gateways[0].aperture = GATE), "lift lift-1: aperture 0 is both a gate and a gateway");
    refused(with(|i| i.lifts[0].stops[0].landing_doors.push(GATE)), "lift lift-1: aperture 0 is both a gate and a landing door of stop 0");
    refused(
        with(|i| i.lifts[0].gateways[0].aperture = LANDING_2),
        "lift lift-1: aperture 2 is both a landing door of stop 2 and a gateway",
    );
    refused(
        with(|i| {
            let mut second = i.lifts[0].clone();
            second.entity = "lift-2".into();
            second.gates = vec![FREE_A];
            second.stops.iter_mut().for_each(|s| s.landing_doors.clear());
            second.gateways = vec![Gateway { aperture: GATEWAY, arrived: 0 }];
            second.sources.clear();
            i.lifts.push(second);
        }),
        "aperture 3 is bound to two lifts, lift-1 and lift-2",
    );
    refused(with(|i| i.lifts[0].gates = vec![GEAR]), "aperture 6 (a gate) has role 2");
    refused(with(|i| i.lifts[0].gates = vec![OTHER]), "aperture 7 (a gate) has role 3");
    refused(with(|i| i.sensors[0].apertures = vec![GEAR]), "sensor 0: aperture 6 has role 2");
    refused(with(|i| i.apertures[GATE as usize].playable = playable::OPEN), "door 0 (a gate) lacks a playable close end");
    refused(with(|i| i.apertures[SENSED as usize].playable = playable::CLOSE), "sensor 0: door 8 lacks a playable end");
    refused(with(|i| i.sensors[0].apertures = vec![9]), "aperture 9 is not below the aperture count 9");
    // A sensor bound to a lift-bound aperture is carried (the rules ignore it).
    accepted(with(|i| i.sensors[0].apertures.push(GATE)));
}

/// Call sources (finding r35-a6): two interactions of one entity requesting one stop with their own verbs are two
/// sources, ordered by interaction; a pair out of order or repeated is refused; a verb on a non-gateway refused.
#[test]
fn call_sources_are_ordered_by_entity_then_interaction() {
    let two = |i: &mut Interior| {
        i.lifts[0].sources = vec![
            CallSource { entity: "panel".into(), interaction: "Call".into(), stop: 2, verbs: vec![DoorVerb { aperture: GATEWAY, verb: 2 }] },
            CallSource { entity: "panel".into(), interaction: "Exit Ship".into(), stop: 2, verbs: vec![DoorVerb { aperture: GATEWAY, verb: 1 }] },
        ]
    };
    accepted(with(two));
    refused(with(|i| { two(i); i.lifts[0].sources.swap(0, 1) }), "are not strictly ordered by entity, then interaction");
    refused(with(|i| { two(i); i.lifts[0].sources[1].interaction = "Call".into() }), "are not strictly ordered");
    refused(with(|i| i.lifts[0].sources[0].verbs[0].aperture = FREE_A), "not one of the lift's gateways");
    refused(with(|i| i.lifts[0].sources[0].verbs[0].verb = 4), "verb 4");
    refused(with(|i| i.lifts[0].sources[0].stop = 3), "stop 3 is not below its 3 stops");
    refused(with(|i| i.lifts[0].sources[0].verbs = vec![DoorVerb { aperture: GATEWAY, verb: 1 }; 9]), "9 door verbs exceed 8");
    refused(
        with(|i| {
            i.lifts[0].sources = (0..65)
                .map(|k| CallSource { entity: format!("e{k:03}"), interaction: "x".into(), stop: 0, verbs: vec![] })
                .collect()
        }),
        "65 call sources exceed 64",
    );
}

#[test]
fn sensor_bounds_hold_at_their_edges() {
    for (w, ok) in [(100, true), (99, false), (48_000, true), (48_001, false)] {
        let b = with(|i| i.sensors[0].hi_mm = [-500 + w, 500, 500]);
        if ok { accepted(b) } else { refused(b, "sensor 0: half extent") }
    }
    for (d, ok) in [(120, true), (121, false)] {
        let b = with(|i| i.sensors[0].exit_delay_ticks = d);
        if ok { accepted(b) } else { refused(b, "exit delay") }
    }
    refused(with(|i| i.sensors[0].apertures.clear()), "binds no aperture");
    refused(with(|i| i.sensors = vec![i.sensors[0].clone(); 257]), "257 sensors exceed 256");
}

/// Door clip ticks and playback ticks (finding r35-a8): at most 7,200 each (implementation note i8: the C2's rear ramp plays 1,000), playback at least its completion tick.
#[test]
fn door_ticks_are_bounded() {
    accepted(with(|i| i.apertures[FREE_A as usize] = ApertureRow { open_ticks: 60, open_play_ticks: 7_200, ..i.apertures[FREE_A as usize] }));
    refused(with(|i| i.apertures[FREE_A as usize].open_play_ticks = 7_201), "aperture 4: open_play_ticks = 7201 exceeds 7200");
    refused(with(|i| i.apertures[FREE_A as usize].close_play_ticks = 39), "close_play_ticks 39 is below its completion tick 40");
    refused(with(|i| i.apertures[FREE_A as usize].close_ticks = 7_201), "close_ticks = 7201");
    refused(with(|i| i.apertures[FREE_A as usize].playable = 4), "playable 0x04");
    refused(with(|i| i.apertures[GEAR as usize].open_ticks = 1), "a gear aperture carries door fields");
    refused(with(|i| i.apertures[OTHER as usize].origin_mm = [1, 0, 0]), "an other aperture carries door fields");
    refused(with(|i| i.apertures[0].role = 4), "role 4");
    refused(with(|i| i.apertures = vec![ApertureRow::fixed(role::OTHER); 1_025]), "1025 apertures exceed 1024");
}

/// Door links (findings r33-5, r35-a9), the single-section half: ordinals at the aperture count, a target whose role
/// is gear or other, a target that is a lift's gate, landing door or gateway, a source bound to a sensor, a cycle of
/// two, a chain of 9 (8 accepted), a link in an environment's interior, `on` and `verb` out of range.
#[test]
fn door_links_are_checked() {
    refused(with(|i| i.links[0].target = 9), "aperture 9 is not below the aperture count 9");
    refused(with(|i| i.links[1].source = 9), "aperture 9 is not below");
    refused(with(|i| i.links[1].target = GEAR), "its target 6 has role 2");
    refused(with(|i| i.links[1].target = OTHER), "its target 7 has role 3");
    for bound in [GATE, LANDING_0, GATEWAY] {
        refused(with(|i| i.links[1].target = bound), &format!("its target {bound} is bound to lift lift-1"));
    }
    refused(with(|i| i.links = vec![Link { source: SENSED, on: 1, target: FREE_B, verb: 1 }]), "its source 8 is bound to a sensor");
    refused(with(|i| i.links.push(Link { source: FREE_B, on: 1, target: FREE_A, verb: 3 })), "cycle");
    refused(with(|i| i.links[0].on = 3), "on 3");
    refused(with(|i| i.links[0].verb = 0), "verb 0");
    // A chain: apertures 9.. are free doors; 8 links accepted, 9 refused.
    let chain = |links: u32| {
        with(move |i| {
            i.apertures.extend(std::iter::repeat_n(door(10, 10, [0; 3]), links as usize + 1));
            i.links = (0..links).map(|k| Link { source: 9 + k, on: 1, target: 10 + k, verb: 1 }).collect();
        })
    };
    accepted(chain(8));
    refused(chain(9), "form a chain of 9 links; at most 8 are followed");
    refused(environment(|i| i.links = vec![Link { source: 0, on: 1, target: 1, verb: 1 }]), "1 door links; they are vehicle-only");
}

/// An environment's interior carries no lift, sensor, ladder or seat (finding r13-8), and its grid is a whole frame or
/// a box with `min ≤ max`; a vehicle's grid is the whole frame; grid gravity ≤ 2³⁰ µm/s².
#[test]
fn vehicle_only_parts_and_grids() {
    let r = rich();
    refused(environment(|i| i.lifts = r.lifts.clone()), "1 lifts; they are vehicle-only");
    refused(environment(|i| i.sensors = r.sensors.clone()), "1 sensors");
    refused(environment(|i| i.ladders = r.ladders.clone()), "1 ladders");
    refused(environment(|i| i.seats = r.seats.clone()), "1 seats");
    refused(
        with(|i| i.grid = Some(Grid { gravity_um_s2: [0; 3], inherit: false, extent: Some(GridBox { min_um: [0; 3], max_um: [1; 3] }) })),
        "a vehicle grid is the whole frame",
    );
    refused(
        environment(|i| i.grid = Some(Grid { gravity_um_s2: [0; 3], inherit: false, extent: Some(GridBox { min_um: [0, 2, 0], max_um: [1; 3] }) })),
        "grid box min 2 > max 1",
    );
    refused(with(|i| i.grid.as_mut().unwrap().gravity_um_s2[1] = (1 << 30) + 1), "exceeds 2³⁰");
    accepted(with(|i| i.grid.as_mut().unwrap().gravity_um_s2[1] = -(1 << 30)));
    refused(with(|i| i.owner = 0), "owner 0");
}

/// Ladder bounds (Part B reads them; PR 1 extracts and admits them): the empty climb interval, illegal mount heights,
/// `animationTravelDistance` 0, a played clip of zero ticks, the speeds, rates, scales, reaches and delays.
#[test]
fn ladder_bounds_hold_at_their_edges() {
    let l = |f: fn(&mut Ladder)| with(move |i| f(&mut i.ladders[0]));
    accepted(l(|_| {}));
    // Climb interval [stopBottom, height − max(stopTop over the allowed exits)] = [300, 7,250 − 1,100] mm.
    refused(l(|x| x.stop_climb_from_bottom_um = 6_150_000), "an empty climb interval");
    accepted(l(|x| x.stop_climb_from_bottom_um = 499_999));
    // The left exit is the only one allowed: a larger back or right stop does not narrow it.
    accepted(l(|x| x.stop_climb_from_top_right_um = 7_000_000));
    refused(l(|x| x.stop_climb_from_top_left_um = 7_000_000), "an empty climb interval");
    refused(l(|x| x.mount_climb_from_bottom_um = 299_999), "mountClimbDistanceFromBottom 299999");
    // A top mount can finish above a top dismount threshold, within the physical ladder.
    accepted(l(|x| x.clips[1].displacement_um[2] = -1_099_999));
    accepted(l(|x| x.clips[1].displacement_um[2] = 0));
    refused(l(|x| x.clips[1].displacement_um[2] = 1), "the top mount lands");
    accepted(l(|x| {
        x.height_um = 5_000_000;
        x.clips[1].displacement_um[2] = -5_000_000;
    }));
    refused(l(|x| {
        x.height_um = 4_999_999;
        x.clips[1].displacement_um[2] = -5_000_000;
    }), "the top mount lands");
    refused(l(|x| x.travel_ppm = 0), "animationTravelDistance");
    for (t, ok) in [(100_000, true), (99_999, false), (100_000_000, true), (100_000_001, false)] {
        let b = with(move |i| {
            i.ladders[0].travel_ppm = t;
            i.ladders[0].climb_rise_um = 100_000;
        });
        if ok { accepted(b) } else { refused(b, "animationTravelDistance") }
    }
    refused(l(|x| x.climb_rise_um = 99_999), "climb loop rise");
    // ρ ≤ 2 m per rung: 2.5 rungs → at most 5 m of rise.
    accepted(l(|x| { x.climb_rise_um = 5_000_000; x.speed_up = 1_000_000; x.speed_down = 1_000_000; }));
    refused(l(|x| { x.climb_rise_um = 5_000_001; x.speed_up = 1_000_000; x.speed_down = 1_000_000; }), "exceeds 2 m per rung");
    refused(l(|x| x.speed_up = 0), "movementSpeedUpwards");
    refused(l(|x| x.acceleration = 100_000_001), "movementAcceleration");
    refused(l(|x| x.sprint_down_scale = 2_000_001), "movementSprintDownSpeedScale");
    // The climb target: 2.5 rungs per metre of rise … speed_up 20 rungs/s × 1.5 × 0.4 m/rung = 12 m/s, refused.
    refused(l(|x| x.speed_up = 20_000_000), "fastest climb up exceeds 10 m/s");
    refused(l(|x| x.clips[4].duration_ticks = 0), "dismount_back_right duration");
    refused(l(|x| x.clips[8].duration_ticks = 65_537), "dismount_right_right duration");
    refused(l(|x| x.clips[2].displacement_um[0] = -5_000_001), "dismount_bottom's displacement");
    refused(l(|x| x.top.radius_offset_um = 5_000_001), "top radiusOffset");
    refused(l(|x| x.bottom.remount_delay_ticks = 601), "bottom remountDelay");
    refused(l(|x| x.height_um = 20_000_001), "height");
}

#[test]
fn seat_bounds_hold_at_their_edges() {
    refused(with(|i| i.seats[0].enter_ticks = 0), "enter_ticks = 0");
    accepted(with(|i| i.seats[0].exit_ticks = 65_536));
    refused(with(|i| i.seats[0].exit_ticks = 65_537), "exit_ticks");
    accepted(with(|i| i.seats[0].deploy_ticks = 7_200));
    refused(with(|i| i.seats[0].retract_ticks = 7_201), "retract_ticks");
}

#[test]
fn the_provenance_follows_the_rows() {
    let i = rich();
    assert_eq!(i.provenance.len(), 1 + 9 + 1 + 1 + 2 + 1 + 1);
    let mut short = i.clone();
    short.provenance.pop();
    refused(Body::Interior(short), "provenance has 15 entries, expected one per row (16)");
    let _ = interior::bounds::LINKS;
}

// ---------------------------------------------------------------------------------------------------------------
// Review round 3 (Astra), finding 11: rules whose operands are all in one section are the section validators'
// ---------------------------------------------------------------------------------------------------------------

/// The first offset of `needle` in `hay`.
fn find(hay: &[u8], needle: &[u8]) -> usize {
    hay.windows(needle.len()).position(|w| w == needle).expect("present")
}

#[test]
fn the_actors_slope_and_clearance_rules_are_the_codecs() {
    // Review r10's actor: Stand at r 800 mm, g 400 mm; at 60° the stance clearance rule fails, at 40° it holds.
    let wide = |angle: u32| {
        let mut a = actor();
        a.stances[actor::STAND].size_um[0] = 800_000;
        a.stances[actor::STAND].height_collider_um = 800_000 + 150_000 + 400_000;
        a.stances[actor::STAND].ground_trace_spread_um = [125_000, 125_000];
        a.stances[actor::CROUCH].ground_trace_spread_um = [125_000, 125_000];
        a.max_climb_angle_udeg = angle;
        a
    };
    accepted(Body::Actor(wide(40_000_000)));
    refused(Body::Actor(wide(60_000_000)), "Stand: the stance clearance rule");
    assert!(Bundle::single("Player", Body::Actor(wide(60_000_000))).encode().is_err());
    // Hand-encoded: the 40° encoding with its angle word patched to 60°, resealed, is refused by the decoder.
    let good = Bundle::single("Player", Body::Actor(wide(40_000_000))).encode().unwrap();
    let (at, pay) = payload(&good, "Player");
    let k = find(&pay, &40_000_000u32.to_le_bytes());
    let mut patched = good[..good.len() - 32].to_vec();
    patched[at + k..at + k + 4].copy_from_slice(&60_000_000u32.to_le_bytes());
    let e = format!("{:#}", Bundle::decode(&resealed(patched)).unwrap_err());
    assert!(e.contains("Stand: the stance clearance rule"), "{e}");
    // The slope rule likewise: Crouch at spread 1,000 mm, g 350 mm, refused at 40°.
    let mut a = actor();
    a.stances[actor::CROUCH].ground_trace_spread_um = [1_000_000, 1_000_000];
    a.max_climb_angle_udeg = 40_000_000;
    refused(Body::Actor(a), "Crouch: the slope rule");
}

#[test]
fn stored_rotations_are_canonical_in_the_codec() {
    // A seat's exit rotation with a negative w (the same rotation, not the canonical sign), and a ladder's.
    refused(with(|i| i.seats[0].exit_rotation = [0, 0, 0, -(1 << 30)]), "exit rotation");
    refused(with(|i| i.ladders[0].rotation = [0, 0, 0, -(1 << 30)]), "rotation");
    refused(with(|i| i.seats[0].exit_rotation = [0, 0, 0, 1 << 29]), "exit rotation");
    // Hand-encoded: the canonical seat rotation patched to the negated one, resealed, is refused by the decoder.
    let good = Bundle::single("ship", with(|_| ())).encode().unwrap();
    let (at, pay) = payload(&good, "ship");
    let mut row = Vec::new();
    for c in [0i32, 0, 0, 1 << 30] {
        row.extend(c.to_le_bytes());
    }
    let k = pay.windows(row.len()).rposition(|w| w == row.as_slice()).expect("the seat's exit rotation");
    let mut patched = good[..good.len() - 32].to_vec();
    patched[at + k + 12..at + k + 16].copy_from_slice(&(-(1i32 << 30)).to_le_bytes());
    let e = format!("{:#}", Bundle::decode(&resealed(patched)).unwrap_err());
    assert!(e.contains("rotation"), "{e}");
}
