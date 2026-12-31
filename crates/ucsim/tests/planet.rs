//! The planet handle through the C ABI (WP-W9 §5.2, `UC_CAP_PLANET`): the corpus body's ground through the
//! interface equals the crate's bit for bit — its tile, bound, height and orbit maps; every wrong input is an
//! answer, not a panic; the bake runs beside the caller, its status moves from maps to ready, a cancel and a close
//! during it come back, the orbit maps included; four threads ask while a fifth closes; a closed handle is refused
//! for the life of the process. The corpus body is `Planet::test_body()`'s (10 km, the embedded sample pieces),
//! opened with the corpus flag.
use std::{
    mem::MaybeUninit,
    ptr, thread,
    time::{Duration, Instant},
};
use uc_planet::paint::{Painter, rock_tint};
use uc_planet::{CORPUS_SEED, Node, Planet, PostAddr, TILE_SIDE};
use ucsim::*;

/// The threads the handle bakes with.
const THREADS: u32 = 4;
/// The star's latitude the handle paints with: over the equator.
const SUN_LAT_Q22: i32 = 0;

fn painter() -> Painter {
    Painter::new(f64::from(SUN_LAT_Q22) / (1u32 << 22) as f64)
}

/// The corpus config for these bodies (id, radius_m, sea_mm, relief_q16), and the rows it points into: keep both.
fn corpus(bodies: &[[u32; 4]]) -> (Vec<UcPlanetBody>, UcPlanetConfig) {
    let rows: Vec<UcPlanetBody> = bodies
        .iter()
        .map(|&[id, radius_m, sea_mm, relief_q16]| UcPlanetBody {
            id,
            radius_m,
            sea_mm: sea_mm as i32,
            relief_q16,
            ..Default::default()
        })
        .collect();
    let config = UcPlanetConfig {
        seed: CORPUS_SEED,
        threads: THREADS,
        corpus: 1,
        sun_lat_q22: SUN_LAT_Q22,
        bodies: rows.as_ptr(),
        body_count: rows.len() as u32,
        ..Default::default()
    };
    (rows, config)
}

fn open_corpus(bodies: &[[u32; 4]]) -> *mut UcPlanet {
    let (_rows, config) = corpus(bodies);
    let mut handle = ptr::null_mut();
    assert_eq!(unsafe { uc_planet_open(&config, &mut handle) }, UC_OK, "{config:?}");
    assert!(!handle.is_null());
    handle
}

fn status(planet: *mut UcPlanet) -> UcPlanetStatus {
    let mut out = UcPlanetStatus::default();
    assert_eq!(unsafe { uc_planet_status(planet, &mut out) }, UC_OK);
    out
}

/// Poll to ready; panics after `seconds` with the last status.
fn wait_ready(planet: *mut UcPlanet, seconds: u32) -> UcPlanetStatus {
    let until = Instant::now() + Duration::from_secs(u64::from(seconds));
    loop {
        let out = status(planet);
        if out.phase == UC_PLANET_PHASE_READY && out.result == UC_OK {
            return out;
        }
        assert!(Instant::now() < until, "bake did not finish: {out:?}");
        thread::sleep(Duration::from_millis(10));
    }
}

fn zero_post() -> UcPlanetPost {
    UcPlanetPost {
        position_mm: [0.0; 3],
        height_mm: 0,
        record: [0; 8],
        rock_tint: 0,
        reserved: [0; 7],
    }
}

fn zero_texel() -> UcPlanetTexel {
    UcPlanetTexel { record: [0; 8], normal_q15: [0; 3], height_mm: 0, rock_tint: 0, reserved: [0; 3] }
}

/// One tile into fresh buffers.
fn tile(planet: *mut UcPlanet, body: u32, face: u32, level: u32, i: u32, j: u32) -> (u32, UcPlanetTile, Vec<UcPlanetPost>) {
    let mut head = UcPlanetTile::default();
    let mut posts = vec![zero_post(); UC_PLANET_TILE_POSTS as usize];
    let code = unsafe { uc_planet_tile(planet, body, face, level, i, j, &mut head, posts.as_mut_ptr()) };
    (code, head, posts)
}

/// One orbit map, sized first.
fn map(planet: *mut UcPlanet, body: u32, face: u32, level: u32) -> (u32, Vec<UcPlanetTexel>) {
    let mut required = 0;
    let code = unsafe { uc_planet_map(planet, body, face, level, ptr::null_mut(), 0, &mut required) };
    if code != UC_TOO_SMALL {
        return (code, Vec::new());
    }
    let mut texels = vec![zero_texel(); required as usize];
    let code = unsafe { uc_planet_map(planet, body, face, level, texels.as_mut_ptr(), required, &mut required) };
    (code, texels)
}

#[test]
fn the_corpus_body_through_the_abi_equals_the_crate() {
    // The negotiated table carries the bit and the slots.
    let mut storage = MaybeUninit::<UcApi>::uninit();
    assert_eq!(unsafe { uc_get_api(UC_ABI_VERSION, size_of::<UcApi>() as u32, storage.as_mut_ptr()) }, UC_OK);
    let api = unsafe { storage.assume_init() };
    assert_eq!(api.capabilities & UC_CAP_PLANET, 1 << 25);
    assert_eq!(api.size, 456);

    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    let out = wait_ready(planet, 60);
    assert_eq!((out.total, out.done, out.phase, out.result), (1, 1, UC_PLANET_PHASE_READY, UC_OK));

    // The crate's own corpus body: the same seed, body and sample pieces.
    let ground = Planet::test_body();
    let painter = painter();

    // The body's numbers.
    let mut info = UcPlanetBodyInfo::default();
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut info) }, UC_OK);
    assert_eq!(info.k, u32::from(ground.k()));
    assert_eq!(info.levels, u32::from(ground.k()) - 5);
    assert_eq!((info.id, info.radius_m, info.sea_mm, info.relief_q16), (0, 10_000, 0, 65_536));

    // A tile: positions, heights, painted records and rock tints, bit for bit.
    let (code, head, posts) = tile(planet, 0, 1, 4, 3, 2);
    assert_eq!(code, UC_OK);
    let mesh = ground.tile(Node::new(0, 1, 4, 3, 2)).unwrap();
    let records = ground.paint_tile(&mesh, &painter).unwrap();
    assert_eq!(posts.len(), UC_PLANET_TILE_POSTS as usize);
    for index in 0..TILE_SIDE * TILE_SIDE {
        assert_eq!(posts[index].position_mm, mesh.positions_mm[index], "post {index}");
        assert_eq!(posts[index].height_mm, mesh.heights_mm[index], "post {index}");
        assert_eq!(posts[index].record, records[index].bytes(), "post {index}");
        assert_eq!(posts[index].rock_tint, rock_tint(mesh.surface[index].landscape), "post {index}");
    }
    assert_eq!(head.center_mm, mesh.center_mm);
    assert_eq!(head.axes, mesh.axes);
    assert_eq!(head.height_range_mm, mesh.height_range_mm);
    assert_eq!(head.skirt_mm, mesh.skirt_mm);
    assert_eq!((head.body, head.face, head.level, head.i, head.j), (0, 1, 4, 3, 2));

    // A bound.
    let mut bound = [0i32; 2];
    assert_eq!(unsafe { uc_planet_bound(planet, 0, 0, 7, 5, 9, bound.as_mut_ptr()) }, UC_OK);
    let (lo, hi) = ground.bound(Node::new(0, 0, 7, 5, 9));
    assert_eq!(bound, [lo, hi]);

    // A height under a direction: the same bits as post at the finest detail.
    let at = PostAddr::new(0, 2, ground.k(), 12_345, 6_789);
    let mut height = 0;
    assert_eq!(unsafe { uc_planet_height(planet, 0, at.direction().as_ptr(), &mut height) }, UC_OK);
    assert_eq!(height, ground.post(at, ground.k()).height_mm);

    // The baked orbit map, and one the bake did not paint, bit for bit.
    let baked_level = 10u32.min(u32::from(ground.k()) - 6);
    for level in [baked_level, 2] {
        let (code, texels) = map(planet, 0, 1, level);
        assert_eq!(code, UC_OK, "level {level}");
        let wanted = ground.map(1, level as u8, &painter, THREADS as usize).unwrap();
        assert_eq!(texels.len(), wanted.texels.len());
        for (a, b) in texels.iter().zip(wanted.texels.iter()) {
            assert_eq!(a.record, b.record.bytes(), "level {level}");
            assert_eq!(a.normal_q15, b.normal_q15, "level {level}");
            assert_eq!(a.height_mm, b.height_mm, "level {level}");
            assert_eq!(a.rock_tint, b.rock_tint, "level {level}");
        }
    }

    // The digests.
    let out = status(planet);
    assert_eq!(out.pieces_digest, uc_planet::Pieces::sample().digest());
    assert_eq!(out.map_digests[0], ground.map_digest());
    assert_eq!(out.generator_version, uc_planet::GENERATOR_VERSION);

    // ---- Wrong input is an answer, not a panic ----
    let mut posts = vec![zero_post(); UC_PLANET_TILE_POSTS as usize];
    let mut head = UcPlanetTile::default();
    let mut bound = [0i32; 2];
    let mut height = 0;
    let mut required = 0;
    let mut info = UcPlanetBodyInfo::default();
    let mut out_status = UcPlanetStatus::default();
    let unit = [1.0f64, 0.0, 0.0];
    for code in [
        // a body out of range
        unsafe { uc_planet_body(planet, 1, &mut info) },
        unsafe { uc_planet_tile(planet, 1, 0, 0, 0, 0, &mut head, posts.as_mut_ptr()) },
        unsafe { uc_planet_bound(planet, 1, 0, 0, 0, 0, bound.as_mut_ptr()) },
        unsafe { uc_planet_height(planet, 1, unit.as_ptr(), &mut height) },
        unsafe { uc_planet_map(planet, 1, 0, 2, ptr::null_mut(), 0, &mut required) },
        // a face
        unsafe { uc_planet_tile(planet, 0, 6, 0, 0, 0, &mut head, posts.as_mut_ptr()) },
        // a level: above k - 6 for a tile, above k for a bound, above the map's 11
        unsafe { uc_planet_tile(planet, 0, 0, 9, 0, 0, &mut head, posts.as_mut_ptr()) },
        unsafe { uc_planet_bound(planet, 0, 0, 15, 0, 0, bound.as_mut_ptr()) },
        unsafe { uc_planet_map(planet, 0, 0, 12, ptr::null_mut(), 0, &mut required) },
        // a node off the grid
        unsafe { uc_planet_tile(planet, 0, 0, 3, 8, 0, &mut head, posts.as_mut_ptr()) },
        unsafe { uc_planet_bound(planet, 0, 0, 3, 0, 8, bound.as_mut_ptr()) },
        // null pointers
        unsafe { uc_planet_status(planet, ptr::null_mut()) },
        unsafe { uc_planet_tile(planet, 0, 0, 0, 0, 0, ptr::null_mut(), posts.as_mut_ptr()) },
        unsafe { uc_planet_tile(planet, 0, 0, 0, 0, 0, &mut head, ptr::null_mut()) },
        unsafe { uc_planet_height(planet, 0, ptr::null(), &mut height) },
        unsafe { uc_planet_map(planet, 0, 0, 2, ptr::null_mut(), 0, ptr::null_mut()) },
        // a direction that is not a unit vector
        unsafe { uc_planet_height(planet, 0, [2.0, 0.0, 0.0].as_ptr(), &mut height) },
        // a null handle
        unsafe { uc_planet_status(ptr::null_mut(), &mut out_status) },
        unsafe { uc_planet_body(ptr::null_mut(), 0, &mut info) },
        unsafe { uc_planet_cancel(ptr::null_mut()) },
        unsafe { uc_planet_close(ptr::null_mut()) },
    ] {
        assert_eq!(code, UC_INVALID, "wrong input must be UC_INVALID, not {code}");
    }
    // A tile record too small for the extension rule.
    let mut small = UcPlanetTile::default();
    small.size = 128;
    assert_eq!(unsafe { uc_planet_tile(planet, 0, 0, 0, 0, 0, &mut small, posts.as_mut_ptr()) }, UC_INVALID);

    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
}

#[test]
fn a_wrong_config_is_refused_without_a_handle() {
    let (rows, good) = corpus(&[[0, 10_000, 0, 65_536]]);
    let with_bodies = |rows: &[UcPlanetBody]| UcPlanetConfig {
        bodies: rows.as_ptr(),
        body_count: rows.len() as u32,
        ..good
    };
    let row = |id, radius_m, sea_mm, relief_q16| UcPlanetBody {
        id,
        radius_m,
        sea_mm,
        relief_q16,
        reserved: 0,
    };
    let mut handle = ptr::null_mut();
    let mut case = |what: &str, bad: &UcPlanetConfig| {
        assert_eq!(unsafe { uc_planet_open(bad, &mut handle) }, UC_INVALID, "{what}");
        assert!(handle.is_null(), "{what}");
    };
    // Every case's rows live in this scope, past its call.
    let none: [UcPlanetBody; 0] = [];
    let many = vec![row(0, 10_000, 0, 65_536); UC_PLANET_BODIES_MAX as usize + 1];
    let bad_record = [UcPlanetBody { reserved: 1, ..rows[0] }];
    let bad_id = [row(256, 10_000, 0, 65_536)];
    let duplicate = [rows[0], rows[0]];
    let small = [row(1, 999, 0, 65_536)];
    let below_production = [row(1, 99_999, 0, 65_536)];
    let above = [row(1, 1_300_001, 0, 65_536)];
    let relief = [row(1, 10_000, 0, 65_537)];
    case("record shape", &UcPlanetConfig { size: 64, ..good });
    case("record version", &UcPlanetConfig { version: 2, ..good });
    case("reserved", &UcPlanetConfig { reserved: 1, ..good });
    case("no bodies", &with_bodies(&none));
    case("too many bodies", &with_bodies(&many));
    case("null bodies", &UcPlanetConfig { bodies: ptr::null(), ..good });
    case("threads", &UcPlanetConfig { threads: 0, ..good });
    case("too many threads", &UcPlanetConfig { threads: UC_PLANET_THREADS_MAX + 1, ..good });
    case("corpus word", &UcPlanetConfig { corpus: 2, ..good });
    case("corpus names a folder", &UcPlanetConfig {
        pieces: b"x".as_ptr(),
        pieces_len: 1,
        ..good
    });
    case("sun latitude", &UcPlanetConfig { sun_lat_q22: UC_PLANET_SUN_LAT_MAX_Q22 + 1, ..good });
    case("sun latitude south", &UcPlanetConfig { sun_lat_q22: -UC_PLANET_SUN_LAT_MAX_Q22 - 1, ..good });
    // The bodies themselves.
    case("body reserved", &with_bodies(&bad_record));
    case("body id", &with_bodies(&bad_id));
    case("duplicate id", &with_bodies(&duplicate));
    // A radius the generator does not take: the production bound (corpus 0; the row is checked before the folder).
    case("radius below the corpus door", &with_bodies(&small));
    case("radius below production", &UcPlanetConfig { corpus: 0, ..with_bodies(&below_production) });
    case("radius above", &with_bodies(&above));
    case("relief", &with_bodies(&relief));
    // The pieces.
    case("missing piece folder", &UcPlanetConfig {
        corpus: 0,
        pieces: b"Z:/no/such/folder".as_ptr(),
        pieces_len: 17,
        ..good
    });
    case("empty piece path", &UcPlanetConfig { corpus: 0, pieces_len: 0, ..good });
    case("cache not utf-8", &UcPlanetConfig {
        cache: [255u8, 0].as_ptr(),
        cache_len: 1,
        ..good
    });
    assert_eq!(unsafe { uc_planet_open(ptr::null(), &mut handle) }, UC_INVALID);
    assert!(handle.is_null());
    assert_eq!(unsafe { uc_planet_open(&good, ptr::null_mut()) }, UC_INVALID);
}

#[test]
fn status_moves_from_maps_to_ready_while_tiles_wait() {
    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    // The bake is running on its own thread: the body's queries answer UC_NO_DATA, never a panic.
    let mut info = UcPlanetBodyInfo::default();
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut info) }, UC_NO_DATA);
    assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_NO_DATA);
    let mut phases: Vec<u32> = Vec::new();
    let until = Instant::now() + Duration::from_secs(60);
    let out = loop {
        let out = status(planet);
        if phases.last() != Some(&out.phase) {
            phases.push(out.phase);
        }
        if out.phase == UC_PLANET_PHASE_READY {
            break out;
        }
        assert!(Instant::now() < until, "phases {phases:?}");
        thread::sleep(Duration::from_millis(5));
    };
    assert_eq!(out.result, UC_OK);
    assert_eq!(out.total, 1);
    assert!(
        phases.starts_with(&[UC_PLANET_PHASE_MAPS, UC_PLANET_PHASE_ORBIT])
            && phases.ends_with(&[UC_PLANET_PHASE_READY]),
        "phases {phases:?}"
    );
    // ...and the tile answers now.
    assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_OK);
    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
}

#[test]
fn a_cancel_and_a_close_during_a_bake_come_back() {
    // Four corpus bodies: a cancel takes effect between two of them (until pull request G).
    let bodies: Vec<[u32; 4]> = (0..4u32).map(|id| [id, 10_000, 0, 65_536]).collect();
    let planet = open_corpus(&bodies);
    thread::sleep(Duration::from_millis(50));
    assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
    // A second cancel is a no-op.
    assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
    let until = Instant::now() + Duration::from_secs(60);
    let out = loop {
        let out = status(planet);
        if out.result == UC_PLANET_CANCELLED {
            break out;
        }
        assert!(Instant::now() < until, "cancel did not take: {out:?}");
        thread::sleep(Duration::from_millis(10));
    };
    assert_ne!(out.phase, UC_PLANET_PHASE_READY, "a cancelled bake is not ready");
    // What was baked stays answerable; the bodies the cancel overtook never are.
    let mut info = UcPlanetBodyInfo::default();
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut info) }, UC_OK);
    assert_eq!(unsafe { uc_planet_body(planet, 3, &mut info) }, UC_NO_DATA);
    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);

    // A close during a bake cancels, waits for the body being baked, and comes back.
    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    let start = Instant::now();
    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
    assert!(start.elapsed() < Duration::from_secs(60), "the close waited {start:?}");
}

#[test]
fn four_threads_ask_while_a_fifth_closes() {
    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    wait_ready(planet, 60);
    // Each thread asks one finest tile; the close waits for the calls in flight. A raw pointer is not Send: it
    // crosses as an address and becomes a pointer again on the far side.
    let results: Vec<u32> = thread::scope(|scope| {
        let asks: Vec<_> = (0..4u32)
            .map(|t| {
                let address = planet as usize;
                scope.spawn(move || tile(address as *mut UcPlanet, 0, t, 8, 1, 2).0)
            })
            .collect();
        thread::sleep(Duration::from_millis(10));
        let closed = unsafe { uc_planet_close(planet) };
        let mut all: Vec<u32> = asks.into_iter().map(|a| a.join().unwrap()).collect();
        all.push(closed);
        all
    });
    for &code in &results {
        assert!(code == UC_OK || code == UC_INVALID, "a racing tile answered {code}");
    }
    assert_eq!(*results.last().unwrap(), UC_OK, "the one close");
}

#[test]
fn a_closed_handle_is_refused_for_the_life_of_the_process() {
    let refused = |planet| {
        assert_eq!(unsafe { uc_planet_status(planet, &mut UcPlanetStatus::default()) }, UC_INVALID);
        assert_eq!(unsafe { uc_planet_body(planet, 0, &mut UcPlanetBodyInfo::default()) }, UC_INVALID);
        assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_INVALID);
        assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_INVALID);
        assert_eq!(unsafe { uc_planet_close(planet) }, UC_INVALID);
    };
    let first = open_corpus(&[[0, 10_000, 0, 65_536]]);
    // Two closes at once: one of them has it, whichever comes first.
    let mut closes = thread::scope(|scope| {
        let address = first as usize;
        [(); 2]
            .map(|()| scope.spawn(move || unsafe { uc_planet_close(address as *mut UcPlanet) }))
            .map(|close| close.join().unwrap())
    });
    closes.sort();
    assert_eq!(closes, [UC_OK, UC_INVALID]);
    refused(first);
    // A later open gives another handle, and does not bring the old one back.
    let second = open_corpus(&[[0, 10_000, 0, 65_536]]);
    assert_ne!(first, second);
    refused(first);
    assert_eq!(status(second).result, UC_OK);
    assert_eq!(unsafe { uc_planet_close(second) }, UC_OK);
}

#[test]
fn a_cancel_during_the_last_bodys_orbit_maps_is_answered() {
    // Whether a face is in tells where the bake is, without a clock: a cancel that comes back after face `seen` is in
    // and before face `missing` is was given while the bake worked between the two. One that came too late (the
    // machine is busy) is tried again with a new handle.
    let level = 8; // what the bake paints on the corpus body: k - 6
    let is_in = |planet, face| map(planet, 0, face, level).0 == UC_OK;
    for (seen, missing) in [(0, 4), (4, 5)] {
        let until = Instant::now() + Duration::from_secs(60);
        loop {
            assert!(Instant::now() < until, "no cancel came between the faces {seen} and {missing}");
            let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
            while !is_in(planet, seen) {
                assert!(Instant::now() < until, "face {seen} never came: {:?}", status(planet));
                thread::yield_now();
            }
            assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
            let hit = !is_in(planet, missing);
            let mut out = status(planet);
            while out.phase != UC_PLANET_PHASE_READY && out.result == UC_OK {
                assert!(Instant::now() < until, "the bake did not end: {out:?}");
                thread::yield_now();
                out = status(planet);
            }
            if hit {
                assert_eq!((out.phase, out.result), (UC_PLANET_PHASE_ORBIT, UC_PLANET_CANCELLED));
                // Before face 4 was in, face 5 had not begun: it is left out. The body's own maps stay.
                assert!(missing == 5 || !is_in(planet, 5), "the bake went on after the cancel");
                assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_OK);
            }
            assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
            if hit {
                break;
            }
        }
    }
}
