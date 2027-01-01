//! The planet handle through the C ABI (WP-W9 §5.2, `UC_CAP_PLANET`): the corpus body's ground through the
//! interface equals the crate's bit for bit — its tile, bound, height and orbit maps; every wrong input is an
//! answer, not a panic; the bake runs beside the caller, its status moves from maps to ready, a cancel and a close
//! during it come back, the orbit maps included; four threads ask while a fifth closes; a closed handle is refused
//! for the life of the process. The corpus body is `Planet::test_body()`'s (10 km, the embedded sample pieces),
//! opened with the corpus flag.
use std::{
    fs,
    mem::MaybeUninit,
    path::{Path, PathBuf},
    ptr,
    sync::atomic::{AtomicUsize, Ordering},
    thread,
    time::{Duration, Instant},
};
use uc_planet::cache;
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

fn open_corpus_with_cache(
    seed: u64,
    bodies: &[[u32; 4]],
    cache_dir: Option<&Path>,
) -> *mut UcPlanet {
    let (_rows, mut config) = corpus(bodies);
    config.seed = seed;
    let path_str = cache_dir.map(|p| p.to_str().expect("utf-8 temp path").as_bytes().to_vec());
    if let Some(ref bytes) = path_str {
        config.cache = bytes.as_ptr();
        config.cache_len = bytes.len() as u32;
    }
    let mut handle = ptr::null_mut();
    assert_eq!(
        unsafe { uc_planet_open(&config, &mut handle) },
        UC_OK,
        "{config:?}"
    );
    assert!(!handle.is_null());
    handle
}

struct TempDir(PathBuf);

impl TempDir {
    fn new(tag: &str) -> Self {
        static SEQ: AtomicUsize = AtomicUsize::new(0);
        let dir = std::env::temp_dir().join(format!(
            "ucsim-planet-cache-{tag}-{}-{}",
            std::process::id(),
            SEQ.fetch_add(1, Ordering::Relaxed)
        ));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        Self(dir)
    }

    fn path(&self) -> &Path {
        &self.0
    }
}

impl Drop for TempDir {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn open_corpus(bodies: &[[u32; 4]]) -> *mut UcPlanet {
    open_corpus_with_cache(CORPUS_SEED, bodies, None)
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
    UcPlanetTexel {
        record: [0; 8],
        normal_q15: [0; 3],
        height_mm: 0,
        rock_tint: 0,
        reserved: [0; 3],
    }
}

/// One tile into fresh buffers.
fn tile(
    planet: *mut UcPlanet,
    body: u32,
    face: u32,
    level: u32,
    i: u32,
    j: u32,
) -> (u32, UcPlanetTile, Vec<UcPlanetPost>) {
    let mut head = UcPlanetTile::default();
    let mut posts = vec![zero_post(); UC_PLANET_TILE_POSTS as usize];
    let code = unsafe {
        uc_planet_tile(
            planet,
            body,
            face,
            level,
            i,
            j,
            &mut head,
            posts.as_mut_ptr(),
        )
    };
    (code, head, posts)
}

/// One orbit map, sized first.
fn map(planet: *mut UcPlanet, body: u32, face: u32, level: u32) -> (u32, Vec<UcPlanetTexel>) {
    let mut required = 0;
    let code =
        unsafe { uc_planet_map(planet, body, face, level, ptr::null_mut(), 0, &mut required) };
    if code != UC_TOO_SMALL {
        return (code, Vec::new());
    }
    let mut texels = vec![zero_texel(); required as usize];
    let code = unsafe {
        uc_planet_map(
            planet,
            body,
            face,
            level,
            texels.as_mut_ptr(),
            required,
            &mut required,
        )
    };
    (code, texels)
}

#[test]
fn the_corpus_body_through_the_abi_equals_the_crate() {
    // The negotiated table carries the bit and the slots.
    let mut storage = MaybeUninit::<UcApi>::uninit();
    assert_eq!(
        unsafe {
            uc_get_api(
                UC_ABI_VERSION,
                size_of::<UcApi>() as u32,
                storage.as_mut_ptr(),
            )
        },
        UC_OK
    );
    let api = unsafe { storage.assume_init() };
    assert_eq!(api.capabilities & UC_CAP_PLANET, 1 << 25);
    assert_eq!(api.size, 464);

    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    let out = wait_ready(planet, 60);
    assert!(out.total > 1, "status should count body steps, got {out:?}");
    assert_eq!(
        (out.done, out.phase, out.result),
        (out.total, UC_PLANET_PHASE_READY, UC_OK)
    );

    // The crate's own corpus body: the same seed, body and sample pieces.
    let ground = Planet::test_body();
    let painter = painter();

    // The body's numbers and orbit identity key (v3.1) plus v3.0 prefix compatibility.
    let mut info = UcPlanetBodyInfo::default();
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut info) }, UC_OK);
    assert_eq!(info.size, UC_PLANET_BODY_INFO_SIZE_V3_1);
    assert_eq!(info.k, u32::from(ground.k()));
    assert_eq!(info.levels, u32::from(ground.k()) - 5);
    assert_eq!(
        (info.id, info.radius_m, info.sea_mm, info.relief_q16),
        (0, 10_000, 0, 65_536)
    );
    assert_eq!(info.orbit_key, cache::orbit_key(&ground, &painter));

    // A v3.0 caller passing size 40 receives the 40-byte prefix without touching bytes beyond size.
    let mut old_info = UcPlanetBodyInfo {
        size: UC_PLANET_BODY_INFO_SIZE_V3_0,
        orbit_key: [0xA5; 32],
        ..Default::default()
    };
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut old_info) }, UC_OK);
    assert_eq!(old_info.size, UC_PLANET_BODY_INFO_SIZE_V3_0);
    assert_eq!(old_info.k, info.k);
    assert_eq!(old_info.orbit_key, [0xA5; 32]);

    // A tile: positions, heights, painted records and rock tints, bit for bit.
    let k = ground.k();
    let stride = 1 << (k - 6);
    let ice = (4..6)
        .flat_map(|face| {
            (16..48).flat_map(move |i| {
                (16..48).map(move |j| PostAddr::new(0, face, k, i * stride, j * stride))
            })
        })
        .find(|&post| ground.post(post, k).surface == uc_planet::Surface::Ice)
        .expect("an ice post on the corpus body");
    let (_, face, _, i, j) = ice.parts();
    let (level, i, j) = (k - 6, i >> 6, j >> 6);
    let (code, head, posts) = tile(planet, 0, u32::from(face), u32::from(level), i, j);
    assert_eq!(code, UC_OK);
    let mesh = ground.tile(Node::new(0, face, level, i, j)).unwrap();
    let records = ground.paint_tile(&mesh, &painter).unwrap();
    assert_eq!(posts.len(), UC_PLANET_TILE_POSTS as usize);
    assert!(
        posts
            .iter()
            .any(|post| post.reserved[0] == uc_planet::Surface::Ice as u8)
    );
    for index in 0..TILE_SIDE * TILE_SIDE {
        assert_eq!(
            posts[index].position_mm, mesh.positions_mm[index],
            "post {index}"
        );
        assert_eq!(
            posts[index].height_mm, mesh.heights_mm[index],
            "post {index}"
        );
        assert_eq!(posts[index].record, records[index].bytes(), "post {index}");
        assert_eq!(posts[index].reserved[0], mesh.surface[index].surface as u8);
        assert_eq!(
            posts[index].rock_tint,
            rock_tint(mesh.surface[index].landscape),
            "post {index}"
        );
    }
    assert_eq!(head.center_mm, mesh.center_mm);
    assert_eq!(head.axes, mesh.axes);
    assert_eq!(head.height_range_mm, mesh.height_range_mm);
    assert_eq!(head.skirt_mm, mesh.skirt_mm);
    assert_eq!(
        (head.body, head.face, head.level, head.i, head.j),
        (0, u32::from(face), u32::from(level), i, j)
    );

    // A bound.
    let mut bound = [0i32; 2];
    assert_eq!(
        unsafe { uc_planet_bound(planet, 0, 0, 7, 5, 9, bound.as_mut_ptr()) },
        UC_OK
    );
    let (lo, hi) = ground.bound(Node::new(0, 0, 7, 5, 9));
    assert_eq!(bound, [lo, hi]);

    // A height under a direction: the same bits as post at the finest detail.
    let at = PostAddr::new(0, 2, ground.k(), 12_345, 6_789);
    let mut height = 0;
    assert_eq!(
        unsafe { uc_planet_height(planet, 0, at.direction().as_ptr(), &mut height) },
        UC_OK
    );
    assert_eq!(height, ground.post(at, ground.k()).height_mm);
    assert_eq!(
        unsafe { (api.planet_render_height)(planet, 0, at.direction().as_ptr(), &mut height) },
        UC_OK
    );
    assert_eq!(height, ground.render_height_at(at.direction()));

    // The baked orbit map, and one the bake did not paint, bit for bit.
    let baked_level = 10u32.min(u32::from(ground.k()) - 6);
    for level in [baked_level, 2] {
        let (code, texels) = map(planet, 0, 1, level);
        assert_eq!(code, UC_OK, "level {level}");
        let wanted = ground
            .map(1, level as u8, &painter, THREADS as usize)
            .unwrap();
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
        assert_eq!(
            code, UC_INVALID,
            "wrong input must be UC_INVALID, not {code}"
        );
    }
    // A tile record too small for the extension rule.
    let mut small = UcPlanetTile::default();
    small.size = 128;
    assert_eq!(
        unsafe { uc_planet_tile(planet, 0, 0, 0, 0, 0, &mut small, posts.as_mut_ptr()) },
        UC_INVALID
    );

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
        assert_eq!(
            unsafe { uc_planet_open(bad, &mut handle) },
            UC_INVALID,
            "{what}"
        );
        assert!(handle.is_null(), "{what}");
    };
    // Every case's rows live in this scope, past its call.
    let none: [UcPlanetBody; 0] = [];
    let many = vec![row(0, 10_000, 0, 65_536); UC_PLANET_BODIES_MAX as usize + 1];
    let bad_record = [UcPlanetBody {
        reserved: 1,
        ..rows[0]
    }];
    let bad_id = [row(256, 10_000, 0, 65_536)];
    let duplicate = [rows[0], rows[0]];
    let small = [row(1, 999, 0, 65_536)];
    let below_production = [row(1, 99_999, 0, 65_536)];
    let above = [row(1, 1_300_001, 0, 65_536)];
    let relief = [row(1, 10_000, 0, 65_537)];
    case("record shape", &UcPlanetConfig { size: 64, ..good });
    case("record version", &UcPlanetConfig { version: 2, ..good });
    case(
        "reserved",
        &UcPlanetConfig {
            reserved: 1,
            ..good
        },
    );
    case("no bodies", &with_bodies(&none));
    case("too many bodies", &with_bodies(&many));
    case(
        "null bodies",
        &UcPlanetConfig {
            bodies: ptr::null(),
            ..good
        },
    );
    case("threads", &UcPlanetConfig { threads: 0, ..good });
    case(
        "too many threads",
        &UcPlanetConfig {
            threads: UC_PLANET_THREADS_MAX + 1,
            ..good
        },
    );
    case("corpus word", &UcPlanetConfig { corpus: 2, ..good });
    case(
        "corpus names a folder",
        &UcPlanetConfig {
            pieces: b"x".as_ptr(),
            pieces_len: 1,
            ..good
        },
    );
    case(
        "sun latitude",
        &UcPlanetConfig {
            sun_lat_q22: UC_PLANET_SUN_LAT_MAX_Q22 + 1,
            ..good
        },
    );
    case(
        "sun latitude south",
        &UcPlanetConfig {
            sun_lat_q22: -UC_PLANET_SUN_LAT_MAX_Q22 - 1,
            ..good
        },
    );
    // The bodies themselves.
    case("body reserved", &with_bodies(&bad_record));
    case("body id", &with_bodies(&bad_id));
    case("duplicate id", &with_bodies(&duplicate));
    // A radius the generator does not take: the production bound (corpus 0; the row is checked before the folder).
    case("radius below the corpus door", &with_bodies(&small));
    case(
        "radius below production",
        &UcPlanetConfig {
            corpus: 0,
            ..with_bodies(&below_production)
        },
    );
    case("radius above", &with_bodies(&above));
    case("relief", &with_bodies(&relief));
    // The pieces.
    case(
        "missing piece folder",
        &UcPlanetConfig {
            corpus: 0,
            pieces: b"Z:/no/such/folder".as_ptr(),
            pieces_len: 17,
            ..good
        },
    );
    case(
        "empty piece path",
        &UcPlanetConfig {
            corpus: 0,
            pieces_len: 0,
            ..good
        },
    );
    case(
        "cache not utf-8",
        &UcPlanetConfig {
            cache: [255u8, 0].as_ptr(),
            cache_len: 1,
            ..good
        },
    );
    case(
        "null cache with nonzero len",
        &UcPlanetConfig {
            cache: ptr::null(),
            cache_len: 4,
            ..good
        },
    );
    assert_eq!(
        unsafe { uc_planet_open(ptr::null(), &mut handle) },
        UC_INVALID
    );
    assert!(handle.is_null());
    assert_eq!(
        unsafe { uc_planet_open(&good, ptr::null_mut()) },
        UC_INVALID
    );
}

#[test]
fn status_moves_from_maps_to_ready_while_tiles_wait() {
    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    // The bake is running on its own thread: the body's queries answer UC_NO_DATA, never a panic.
    let mut info = UcPlanetBodyInfo::default();
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut info) }, UC_NO_DATA);
    assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_NO_DATA);
    let mut phases: Vec<u32> = Vec::new();
    let mut prev_done = 0u32;
    let until = Instant::now() + Duration::from_secs(60);
    let out = loop {
        let out = status(planet);
        assert!(
            out.done >= prev_done && out.done <= out.total,
            "non-monotonic progress: prev={prev_done} out={out:?}"
        );
        prev_done = out.done;
        if phases.last() != Some(&out.phase) {
            phases.push(out.phase);
        }
        if out.phase == UC_PLANET_PHASE_READY {
            break out;
        }
        assert!(Instant::now() < until, "phases {phases:?}");
        thread::sleep(Duration::from_millis(2));
    };
    assert_eq!(out.result, UC_OK);
    assert!(out.total > 1, "total steps {out:?}");
    assert_eq!(out.done, out.total);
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
    // Cancel inside a single body while its ground maps are baking.
    let until = Instant::now() + Duration::from_secs(60);
    loop {
        assert!(
            Instant::now() < until,
            "never caught a cancel inside body 0's maps"
        );
        let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
        let mut info = UcPlanetBodyInfo::default();
        assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
        // A second cancel is a no-op.
        assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
        let mut out = status(planet);
        while out.phase != UC_PLANET_PHASE_READY && out.result == UC_OK {
            assert!(Instant::now() < until, "cancel did not take: {out:?}");
            thread::yield_now();
            out = status(planet);
        }
        let body_rc = unsafe { uc_planet_body(planet, 0, &mut info) };
        assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
        if out.result == UC_PLANET_CANCELLED
            && out.phase == UC_PLANET_PHASE_MAPS
            && body_rc == UC_NO_DATA
        {
            assert!(out.done < out.total);
            break;
        }
    }

    // Four corpus bodies: wait until body 0 is baked (no clock), then cancel inside a later body.
    let bodies: Vec<[u32; 4]> = (0..4u32).map(|id| [id, 10_000, 0, 65_536]).collect();
    let planet = open_corpus(&bodies);
    let until = Instant::now() + Duration::from_secs(60);
    let mut info = UcPlanetBodyInfo::default();
    while unsafe { uc_planet_body(planet, 0, &mut info) } != UC_OK {
        assert!(
            Instant::now() < until,
            "body 0 never finished: {:?}",
            status(planet)
        );
        thread::yield_now();
    }
    assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
    let out = loop {
        let out = status(planet);
        if out.result == UC_PLANET_CANCELLED {
            break out;
        }
        assert!(Instant::now() < until, "cancel did not take: {out:?}");
        thread::sleep(Duration::from_millis(5));
    };
    assert_ne!(
        out.phase, UC_PLANET_PHASE_READY,
        "a cancelled bake is not ready"
    );
    assert!(out.done < out.total);
    // What was baked stays answerable; the bodies the cancel overtook never are.
    assert_eq!(unsafe { uc_planet_body(planet, 0, &mut info) }, UC_OK);
    assert_eq!(unsafe { uc_planet_body(planet, 3, &mut info) }, UC_NO_DATA);
    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);

    // A close during a bake cancels inside the body, joins, and comes back.
    let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
    let start = Instant::now();
    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
    assert!(
        start.elapsed() < Duration::from_secs(60),
        "the close waited {start:?}"
    );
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
        assert!(
            code == UC_OK || code == UC_INVALID,
            "a racing tile answered {code}"
        );
    }
    assert_eq!(*results.last().unwrap(), UC_OK, "the one close");
}

#[test]
fn a_closed_handle_is_refused_for_the_life_of_the_process() {
    let refused = |planet| {
        assert_eq!(
            unsafe { uc_planet_status(planet, &mut UcPlanetStatus::default()) },
            UC_INVALID
        );
        assert_eq!(
            unsafe { uc_planet_body(planet, 0, &mut UcPlanetBodyInfo::default()) },
            UC_INVALID
        );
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
            assert!(
                Instant::now() < until,
                "no cancel came between the faces {seen} and {missing}"
            );
            let planet = open_corpus(&[[0, 10_000, 0, 65_536]]);
            while !is_in(planet, seen) {
                assert!(
                    Instant::now() < until,
                    "face {seen} never came: {:?}",
                    status(planet)
                );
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
                assert_eq!(
                    (out.phase, out.result),
                    (UC_PLANET_PHASE_ORBIT, UC_PLANET_CANCELLED)
                );
                // Before face 4 was in, face 5 had not begun: it is left out. The body's own maps stay.
                assert!(
                    missing == 5 || !is_in(planet, 5),
                    "the bake went on after the cancel"
                );
                assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_OK);
            }
            assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
            if hit {
                break;
            }
        }
    }
}

#[test]
fn second_open_with_same_cache_folder_loads_without_baking() {
    let dir = TempDir::new("reload");
    let bodies = [[0, 10_000, 0, 65_536]];
    let baked_level = 8u32;

    let first = open_corpus_with_cache(CORPUS_SEED, &bodies, Some(dir.path()));
    let s1 = wait_ready(first, 60);
    assert_eq!(planet_cache_report(first), Some((1, 0, Vec::new())));
    let (rc1, head1, posts1) = tile(first, 0, 2, 4, 3, 2);
    assert_eq!(rc1, UC_OK);
    let mut bound1 = [0i32; 2];
    assert_eq!(
        unsafe { uc_planet_bound(first, 0, 0, 6, 3, 4, bound1.as_mut_ptr()) },
        UC_OK
    );
    let maps1: Vec<_> = (0..6u32).map(|f| map(first, 0, f, baked_level)).collect();
    assert!(maps1.iter().all(|(rc, _)| *rc == UC_OK));
    assert_eq!(unsafe { uc_planet_close(first) }, UC_OK);

    // Second open with the same folder loads from disk and never bakes (verified by count, no clock).
    let second = open_corpus_with_cache(CORPUS_SEED, &bodies, Some(dir.path()));
    let s2 = wait_ready(second, 60);
    assert_eq!(planet_cache_report(second), Some((0, 1, Vec::new())));
    assert_eq!(s2.done, s2.total);
    assert_eq!(s2.map_digests[0], s1.map_digests[0]);
    assert_eq!(s2.pieces_digest, s1.pieces_digest);

    let (rc2, head2, posts2) = tile(second, 0, 2, 4, 3, 2);
    assert_eq!(rc2, UC_OK);
    assert_eq!(head2, head1);
    assert_eq!(posts2, posts1);
    let mut bound2 = [0i32; 2];
    assert_eq!(
        unsafe { uc_planet_bound(second, 0, 0, 6, 3, 4, bound2.as_mut_ptr()) },
        UC_OK
    );
    assert_eq!(bound2, bound1);
    for f in 0..6u32 {
        let (rc, texels) = map(second, 0, f, baked_level);
        assert_eq!(rc, UC_OK);
        assert_eq!(texels, maps1[f as usize].1, "orbit face {f}");
    }
    assert_eq!(unsafe { uc_planet_close(second) }, UC_OK);
}

#[test]
fn damaged_cut_seed_and_version_cache_files_are_refused_and_rebuilt() {
    let dir = TempDir::new("rebuild");
    // Smallest test body (1 km, k = 12) so six bake/reload cycles finish well under a second.
    let bodies = [[0, 1_000, 0, 65_536]];
    let file = cache::file_path(dir.path(), 0);

    // Initial cold bake writes the cache file.
    let init = open_corpus_with_cache(CORPUS_SEED, &bodies, Some(dir.path()));
    let init_status = wait_ready(init, 60);
    assert_eq!(planet_cache_report(init), Some((1, 0, Vec::new())));
    assert_eq!(unsafe { uc_planet_close(init) }, UC_OK);
    let good = fs::read(&file).unwrap();

    let expect_rebuilt = |seed: u64, what: &str, needle: &str| {
        let handle = open_corpus_with_cache(seed, &bodies, Some(dir.path()));
        let st = wait_ready(handle, 60);
        let (baked, loaded, refusals) = planet_cache_report(handle).unwrap();
        assert_eq!((baked, loaded), (1, 0), "{what}: expected rebuild");
        assert_eq!(
            refusals.len(),
            1,
            "{what}: expected one refusal reason, got {refusals:?}"
        );
        assert!(
            refusals[0].to_ascii_lowercase().contains(needle),
            "{what}: reason {:?} did not mention {needle:?}",
            refusals[0]
        );
        assert_eq!(unsafe { uc_planet_close(handle) }, UC_OK);
        // The repaired file loads cleanly on the immediately following open.
        let again = open_corpus_with_cache(seed, &bodies, Some(dir.path()));
        let st2 = wait_ready(again, 60);
        assert_eq!(
            planet_cache_report(again),
            Some((0, 1, Vec::new())),
            "{what}: reload after rebuild"
        );
        assert_eq!(st2.map_digests[0], st.map_digests[0]);
        assert_eq!(unsafe { uc_planet_close(again) }, UC_OK);
        st
    };

    // 1. Flipped byte in payload (Texel.h: any i32 is syntactically valid, so only the checksum catches it).
    let mut flipped = good.clone();
    flipped[cache::HEADER_SIZE] ^= 0x55;
    fs::write(&file, &flipped).unwrap();
    let st = expect_rebuilt(CORPUS_SEED, "flipped byte", "checksum");
    assert_eq!(st.map_digests[0], init_status.map_digests[0]);

    // 1b. Flipped byte in the last orbit texel (rock_tint: also caught only by checksum).
    let mut flipped_end = good.clone();
    *flipped_end.last_mut().unwrap() ^= 0x01;
    fs::write(&file, &flipped_end).unwrap();
    let st = expect_rebuilt(CORPUS_SEED, "flipped tail byte", "checksum");
    assert_eq!(st.map_digests[0], init_status.map_digests[0]);

    // 2. Cut file.
    fs::write(&file, &good[..good.len() / 3]).unwrap();
    let st = expect_rebuilt(CORPUS_SEED, "cut file", "truncated");
    assert_eq!(st.map_digests[0], init_status.map_digests[0]);

    // 3. Another version (generator version patched to 0).
    let mut old_ver = good.clone();
    old_ver[12..16].copy_from_slice(&0u32.to_le_bytes());
    fs::write(&file, &old_ver).unwrap();
    let st = expect_rebuilt(CORPUS_SEED, "older generator version", "version");
    assert_eq!(st.map_digests[0], init_status.map_digests[0]);

    // 4. Another seed -> refused, rebuilt with the new seed's ground, then loaded on next open.
    let other_seed = CORPUS_SEED ^ 0x1020_3040;
    let other_st = expect_rebuilt(other_seed, "another seed", "seed");
    assert_ne!(other_st.map_digests[0], init_status.map_digests[0]);
}

#[test]
fn empty_cache_writes_nothing() {
    let dir = TempDir::new("empty");
    let (_rows, mut cfg_empty_ptr) = corpus(&[[0, 1_000, 0, 65_536]]);
    // Non-null pointer with zero length must also count as empty.
    let path_bytes = dir.path().to_str().unwrap().as_bytes();
    cfg_empty_ptr.cache = path_bytes.as_ptr();
    cfg_empty_ptr.cache_len = 0;

    let mut handle = ptr::null_mut();
    assert_eq!(
        unsafe { uc_planet_open(&cfg_empty_ptr, &mut handle) },
        UC_OK
    );
    wait_ready(handle, 60);
    assert_eq!(planet_cache_report(handle), Some((1, 0, Vec::new())));
    assert_eq!(unsafe { uc_planet_close(handle) }, UC_OK);
    assert_eq!(fs::read_dir(dir.path()).unwrap().count(), 0);
}

#[test]
fn cancel_between_last_face_and_save_end_still_ends_ready() {
    let dir = TempDir::new("cancel-save");
    let hold = planet_hold_save(dir.path());
    let planet = open_corpus_with_cache(CORPUS_SEED, &[[0, 1_000, 0, 65_536]], Some(dir.path()));

    // Wait without sleeping until face 5 is published and the bake thread is paused inside cache::save.
    hold.wait();
    assert_eq!(
        map(planet, 0, 5, 6).0,
        UC_OK,
        "last orbit face should already be published"
    );
    let mid = status(planet);
    assert_eq!(
        (mid.phase, mid.done, mid.result),
        (UC_PLANET_PHASE_ORBIT, mid.total, UC_OK)
    );

    // Cancel during the save, then release the save step.
    assert_eq!(unsafe { uc_planet_cancel(planet) }, UC_OK);
    drop(hold);

    let until = Instant::now() + Duration::from_secs(60);
    let out = loop {
        let out = status(planet);
        if out.phase == UC_PLANET_PHASE_READY || out.result != UC_OK {
            break out;
        }
        assert!(Instant::now() < until, "bake did not settle: {out:?}");
        thread::yield_now();
    };
    assert_eq!(
        (out.phase, out.result, out.done),
        (UC_PLANET_PHASE_READY, UC_OK, out.total),
        "cancel after the last face must still end ready: {out:?}"
    );
    // Tiles and orbit maps stay answerable, and the abandoned save left no partial or temp file.
    assert_eq!(tile(planet, 0, 0, 0, 0, 0).0, UC_OK);
    assert_eq!(map(planet, 0, 5, 6).0, UC_OK);
    assert_eq!(fs::read_dir(dir.path()).unwrap().count(), 0);
    assert_eq!(unsafe { uc_planet_close(planet) }, UC_OK);
}
