//! The sky's clock through the C ABI (`docs/07-sky-and-weather.md` §5, UC_CAP_SKY): a session's start label, and the sun,
//! the local hour, sunrise and sunset at a place without a session. The witness is one constant for Windows and Linux.
use std::{mem::MaybeUninit, ptr};
use ucsim::*;

const ONE: f64 = (1u64 << 30) as f64;
const DIAL: f64 = 86_400_000.0;

fn scaled<const N: usize>(v: [f64; N]) -> [i32; N] {
    let n = v.iter().map(|c| c * c).sum::<f64>().sqrt();
    v.map(|c| (c / n * ONE).round() as i32)
}
fn body(period_ms: i64, orientation: [i32; 4], star: [i32; 3]) -> UcSkyBody {
    UcSkyBody { period_ms, orientation, star, ..Default::default() }
}
/// The vertical at a latitude and an angle about +Z, both in degrees.
fn place(latitude: f64, angle: f64) -> [i32; 3] {
    let (b, l) = (latitude.to_radians(), angle.to_radians());
    scaled([b.cos() * l.cos(), b.cos() * l.sin(), b.sin()])
}
fn sun(b: &UcSkyBody, tick: u64) -> [i32; 3] {
    let mut out = UcSun::default();
    assert_eq!(unsafe { uc_sun(b, tick, &mut out) }, UC_OK);
    out.direction
}
fn local(b: &UcSkyBody, up: [i32; 3], tick: u64) -> UcLocalSun {
    let mut out = UcLocalSun::default();
    assert_eq!(unsafe { uc_local_sun(b, up.as_ptr(), tick, &mut out) }, UC_OK);
    out
}
fn is_up(b: &UcSkyBody, up: [i32; 3], tick: u64) -> bool {
    sun(b, tick).iter().zip(up).map(|(&s, u)| i64::from(s) * i64::from(u)).sum::<i64>() >= 0
}

/// Written as integers, so that no `libm` of the test's own system has a part in it.
fn witness_bodies() -> [UcSkyBody; 4] {
    [
        body(25_200_000, [0; 4], [1 << 30, 0, 0]),
        // 10° about X; a star of (2, 3, 6) ÷ 7.
        body(8_928_000, [93_582_766, 0, 0, 1_069_655_912], [306_783_378, 460_175_067, 920_350_135]),
        body(19_836_001, [0, 0, 1 << 29, 929_887_697], [0, -858_993_459, 644_245_094]),
        body(0, [93_582_766, 0, 0, 1_069_655_912], [0, 1 << 30, 0]),
    ]
}

#[test]
fn the_same_sun_on_both_systems() {
    let ticks = [0, 1, 378_000, 1_511_999, 98_765_432, 107_000_000_000, (1 << 53) + 1];
    let places = [[1 << 30, 0, 0], [306_783_378, 460_175_067, 920_350_135], [0, -858_993_459, -644_245_094], [0, 0, 1 << 30]];
    let mut hash = blake3::Hasher::new();
    for b in witness_bodies() {
        for t in ticks {
            for c in sun(&b, t) {
                hash.update(&c.to_le_bytes());
            }
            for up in places {
                let l = local(&b, up, t);
                for w in [l.day, l.hour_ms, l.sin_height as u32] {
                    hash.update(&w.to_le_bytes());
                }
                for w in [l.sunrise_tick, l.sunset_tick] {
                    hash.update(&w.to_le_bytes());
                }
            }
        }
    }
    assert_eq!(hash.finalize().to_hex().as_str(), "12c73f18fdaf8253f7e1948382400e6fe279d05992077193f99f67f0197984f9");
}

/// Against every tick of short days: the next change of the sun's height through zero each way, the answer where there
/// is none, and the hour from the angles.
#[test]
fn hour_sunrise_and_sunset_are_those_of_the_height() {
    let turn = 3_600; // ticks of a day of one minute
    let tilted = scaled([10f64.to_radians().tan() / 2.0, 0.0, 0.0, 1.0]);
    let (mut rises, mut dark, mut bright) = (0, 0, 0);
    for b in [body(60_000, [0; 4], [1 << 30, 0, 0]), body(60_000, tilted, scaled([0.3, 0.8, -0.2])), body(60_001, tilted, scaled([-0.5, 0.1, 0.4]))] {
        for up in [place(35.0, 0.0), place(-20.0, 100.0), place(80.0, -170.0), place(-85.0, 45.0), place(0.0, 180.0)] {
            for t in [0, 1, 777, 1_800, 3_599, 123_456_789] {
                let (now, l) = (is_up(&b, up, t), local(&b, up, t));
                let after = |from: u64, state: bool| (from + 1..=from + turn + 1).find(|&x| is_up(&b, up, x) == state);
                let (rise, set) = match after(t, !now) {
                    None => (0, 0),
                    Some(first) => {
                        let back = after(first, now).unwrap();
                        if now { (back, first) } else { (first, back) }
                    }
                };
                let day = match (rise, now) {
                    (0, true) => UC_SUN_NEVER_SETS,
                    (0, false) => UC_SUN_NEVER_RISES,
                    _ => UC_SUN_RISES,
                };
                assert_eq!((l.day, l.sunrise_tick, l.sunset_tick), (day, rise, set), "{b:?} {up:?} {t}");
                assert_eq!(l.sin_height >= 0, now);
                *[&mut rises, &mut dark, &mut bright][day as usize] += 1;
                // The hour angle of the sun, noon 0, to two ticks.
                let (s, u) = (sun(&b, t).map(f64::from), up.map(f64::from));
                let angle = (u[0] * s[1] - u[1] * s[0]).atan2(u[0] * s[0] + u[1] * s[1]);
                let want = (angle / std::f64::consts::TAU + 0.5) * DIAL;
                let off = (f64::from(l.hour_ms) - want).rem_euclid(DIAL);
                assert!(off.min(DIAL - off) <= 2.0 * DIAL / turn as f64, "{b:?} {up:?} {t}: {} for {want}", l.hour_ms);
            }
        }
    }
    assert!(rises > 0 && dark > 0 && bright > 0, "{rises} {dark} {bright}");
}

#[test]
fn a_day_of_seven_hours_and_the_places_without_one() {
    let b = body(25_200_000, [0; 4], [1 << 30, 0, 0]);
    let noon = local(&b, place(35.0, 0.0), 0);
    assert_eq!((noon.day, noon.hour_ms), (UC_SUN_RISES, 43_200_000));
    assert!((f64::from(noon.sin_height) / ONE - 55f64.to_radians().sin()).abs() < 1e-8);
    // A day of 1,512,000 ticks: down a quarter of it later, up again after half of it, at 6 and 18 o'clock.
    assert!(noon.sunset_tick.abs_diff(378_000) <= 1 && noon.sunrise_tick.abs_diff(1_134_000) <= 1, "{noon:?}");
    for (tick, hour) in [(noon.sunset_tick, 64_800_000), (noon.sunrise_tick, 21_600_000)] {
        assert!(local(&b, place(35.0, 0.0), tick).hour_ms.abs_diff(hour) <= 120, "{tick}");
    }
    // 30° against the sun's way (it goes towards +Y), noon was two hours ago.
    assert!(local(&b, place(35.0, -30.0), 0).hour_ms.abs_diff(50_400_000) <= 120);

    // The poles have no hour, and a star over the northern half never sets on one and never rises on the other.
    let north = body(25_200_000, [0; 4], scaled([1.0, 0.0, 0.1]));
    for (up, day) in [([0, 0, 1 << 30], UC_SUN_NEVER_SETS), ([0, 0, -(1 << 30)], UC_SUN_NEVER_RISES)] {
        let l = local(&north, up, 5);
        assert_eq!((l.day, l.hour_ms, l.sunrise_tick, l.sunset_tick), (day, UC_NO_HOUR, 0, 0));
    }
    // Neither has a body that does not turn, whatever the side.
    let still = body(0, [0; 4], [1 << 30, 0, 0]);
    assert_eq!(local(&still, place(0.0, 10.0), 9).day, UC_SUN_NEVER_SETS);
    let night = local(&still, place(0.0, 170.0), 9);
    assert_eq!((night.day, night.hour_ms, night.sunrise_tick), (UC_SUN_NEVER_RISES, UC_NO_HOUR, 0));
}

#[test]
fn broken_bodies_and_places_are_refused() {
    let good = body(25_200_000, [0; 4], [1 << 30, 0, 0]);
    let mut out = UcSun::default();
    for bad in [
        UcSkyBody { period_ms: -1, ..good },
        UcSkyBody { period_ms: 999, ..good },
        UcSkyBody { period_ms: (1 << 53) + 1, ..good },
        UcSkyBody { star: [0; 3], ..good },
        UcSkyBody { star: [1 << 29, 0, 0], ..good },
        UcSkyBody { reserved: 1, ..good },
        UcSkyBody { version: 2, ..good },
        UcSkyBody { size: 40, ..good },
    ] {
        assert_eq!(unsafe { uc_sun(&bad, 0, &mut out) }, UC_INVALID, "{bad:?}");
    }
    assert_eq!(unsafe { uc_sun(ptr::null(), 0, &mut out) }, UC_INVALID);
    let mut out = UcLocalSun::default();
    assert_eq!(unsafe { uc_local_sun(&good, [1, 0, 0].as_ptr(), 0, &mut out) }, UC_INVALID);
    assert_eq!(unsafe { uc_local_sun(&good, ptr::null(), 0, &mut out) }, UC_INVALID);
    assert_eq!(unsafe { uc_local_sun(&good, place(1.0, 1.0).as_ptr(), u64::MAX, &mut out) }, UC_INVALID);
    sun(&good, u64::MAX); // the direction has no end
}

// ---- The start label ----

fn create_at(config: &UcConfig, strict: u32, start: u64) -> Result<*mut UcSession, u32> {
    let mut s = ptr::null_mut();
    match unsafe { uc_create_at(config, ptr::null(), 0, strict, start, &mut s) } {
        UC_OK => Ok(s),
        code => Err(code),
    }
}
fn checkpoint(s: *mut UcSession) -> Vec<u8> {
    let mut len = 0;
    assert_eq!(unsafe { uc_checkpoint(s, ptr::null_mut(), 0, &mut len) }, UC_TOO_SMALL);
    let mut bytes = vec![0; len as usize];
    assert_eq!(unsafe { uc_checkpoint(s, bytes.as_mut_ptr(), len, &mut len) }, UC_OK);
    bytes
}
fn tick(s: *mut UcSession) -> u64 {
    let mut status = UcStatus::default();
    assert_eq!(unsafe { uc_status(s, &mut status) }, UC_OK);
    status.tick
}
fn orientation(s: *mut UcSession, frame: u32) -> [i32; 4] {
    let mut frames = [UcFrame::default(); 16];
    let mut b = UcBuffers::empty();
    (b.frames, b.frame_capacity) = (frames.as_mut_ptr(), 16);
    let mut h = UcPublication::default();
    assert_eq!(unsafe { uc_read(s, &UcCursor::default(), &b, &mut h) }, UC_OK);
    assert_eq!(h.tick, tick(s));
    frames.iter().find(|f| f.frame == frame).unwrap().orientation
}

#[test]
fn a_session_starts_at_its_label_and_a_restored_one_at_its_tick() {
    const LABEL: u64 = 107_000_000_000;
    let mut storage = MaybeUninit::<UcApi>::uninit();
    assert_eq!(unsafe { uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, storage.as_mut_ptr()) }, UC_OK);
    assert_eq!(unsafe { storage.assume_init() }.capabilities & UC_CAP_SKY, 1 << 24);

    let config = UcConfig { pack_digest: toy::world_digest(), ..UcConfig::toy() };
    let content = toy::world_content();
    let frame = content.spinning().next().unwrap();
    let period_ms = frame.body.unwrap().period_ms;
    let star = scaled([0.36, 0.48, 0.8]);
    let sky = body(period_ms, frame.orientation.0, star);
    let s = create_at(&config, 0, LABEL).unwrap();
    for t in LABEL..LABEL + 3 {
        assert_eq!(tick(s), t);
        // The body stands where that tick has it, and the sun follows from the orientation the session publishes.
        let q = orientation(s, frame.id);
        assert_eq!(q, frame.orientation.compose(uc_rules::environment::spin(period_ms, t)).0);
        assert_eq!(sun(&sky, t).map(i128::from), uc_rules::flight::Quat(q).matrix().rotate_t(star.map(i128::from)));
        assert_eq!(unsafe { uc_step(s, 1) }, UC_OK);
    }

    // Label 0 is what a session without one was, bit for bit.
    let (mut plain, zero) = (ptr::null_mut(), create_at(&config, 0, 0).unwrap());
    assert_eq!(unsafe { uc_create(&config, &mut plain) }, UC_OK);
    for _ in 0..3 {
        assert_eq!(checkpoint(plain), checkpoint(zero));
        assert_eq!(unsafe { (uc_step(plain, 1), uc_step(zero, 1)) }, (UC_OK, UC_OK));
    }

    // Restored into sessions of other labels, it goes on at its own tick.
    let saved = checkpoint(s);
    for other in [zero, create_at(&config, 0, 5 * LABEL).unwrap()] {
        assert_eq!(unsafe { uc_restore(other, saved.as_ptr(), saved.len() as u32) }, UC_OK);
        assert_eq!(tick(other), LABEL + 3);
        assert_eq!(unsafe { uc_step(other, 2) }, UC_OK);
        assert_eq!(tick(other), LABEL + 5);
        assert_eq!(unsafe { uc_destroy(other) }, UC_OK);
    }
    assert_eq!(unsafe { uc_step(s, 2) }, UC_OK);
    for session in [s, plain] {
        assert_eq!(unsafe { uc_destroy(session) }, UC_OK);
    }

    assert_eq!(create_at(&config, 0, u64::MAX), Err(UC_INVALID), "no tick after it");
    assert_eq!(create_at(&config, 2, 0), Err(UC_INVALID));
    assert_eq!(create_at(&config, 1, 0), Err(UC_INVALID), "strict needs a pack, live, a registrar and an actor");
}

/// The registrar's clock is the process's: a session that starts at a late label must not carry its leases there.
#[test]
fn a_label_does_not_move_the_registrar() {
    let mut token = 0;
    let seat = UcSeatSpec { seat: 17, ship: 4, pilot: 1, ..Default::default() };
    assert_eq!(unsafe { uc_registrar_create(1, &seat, 1, &mut token) }, UC_OK);
    let config = UcConfig { registrar: token, actor: 1, ..UcConfig::toy() };
    let s = create_at(&config, 0, 107_000_000_000).unwrap();
    assert_eq!(unsafe { uc_step(s, 5) }, UC_OK);
    let mut view = UcGrantView::default();
    assert_eq!(unsafe { uc_grant_read(s, UC_SEAT, 17, 1, 0, &mut view) }, UC_OK);
    assert_eq!(view.tick, 5);
    assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
    assert_eq!(uc_registrar_destroy(token), UC_OK);
}

/// A live session's timeline starts at the first tick after its label.
#[test]
fn a_live_session_schedules_from_its_label() {
    let config = UcConfig { mode: UC_LIVE, ..UcConfig::toy() };
    let s = create_at(&config, 0, 1_000_000).unwrap();
    let mut at = UcSchedule::default();
    while unsafe { uc_schedule(s, &mut at) } == UC_BUSY {}
    assert!(at.origin_tick > 1_000_000 && at.next_tick >= at.origin_tick, "{at:?}");
    assert_eq!(at.next_deadline_ns, at.origin_ns + (at.next_tick - at.origin_tick) * at.interval_ns);
    assert_eq!(unsafe { uc_destroy(s) }, UC_OK);
}
