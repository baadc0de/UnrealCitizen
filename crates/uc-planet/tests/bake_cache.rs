//! Bake progress, cooperative cancellation, and on-disk map + orbit-map caching (`WP-W9` PR G).
use std::{
    fs,
    path::{Path, PathBuf},
    sync::{
        Arc, Mutex,
        atomic::{AtomicBool, AtomicU32, AtomicUsize, Ordering},
    },
};

use uc_planet::{
    BakeError, BakeProgress, Body, CORPUS_SEED, Node, Pieces, Planet, Progress,
    cache::{self, CacheRefusal, HEADER_SIZE},
    paint::{PaintMap, Painter, map_steps},
};

const SMALL_BODY: Body = Body {
    id: 0,
    radius_m: 10_000,
    sea_mm: 0,
    relief_q16: 65_536,
};

struct TempDir(PathBuf);

impl TempDir {
    fn new(tag: &str) -> Self {
        static SEQ: AtomicUsize = AtomicUsize::new(0);
        let dir = std::env::temp_dir().join(format!(
            "uc-planet-cache-{tag}-{}-{}",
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

struct RecordingProgress {
    done: AtomicU32,
    steps: AtomicUsize,
    history: Mutex<Vec<u32>>,
    cancel_at_step: Option<usize>,
    cancelled: AtomicBool,
}

impl RecordingProgress {
    fn new(cancel_at_step: Option<usize>) -> Self {
        Self {
            done: AtomicU32::new(0),
            steps: AtomicUsize::new(0),
            history: Mutex::new(Vec::new()),
            cancel_at_step,
            cancelled: AtomicBool::new(false),
        }
    }

    fn done(&self) -> u32 {
        self.done.load(Ordering::SeqCst)
    }

    fn steps(&self) -> usize {
        self.steps.load(Ordering::SeqCst)
    }
}

impl Progress for RecordingProgress {
    fn step(&self, weight: u32) -> bool {
        let step_num = self.steps.fetch_add(1, Ordering::SeqCst) + 1;
        let done = self.done.fetch_add(weight, Ordering::SeqCst) + weight;
        self.history.lock().unwrap().push(done);
        if self.cancel_at_step.is_some_and(|limit| step_num >= limit) {
            self.cancelled.store(true, Ordering::SeqCst);
            return false;
        }
        true
    }

    fn cancelled(&self) -> bool {
        self.cancelled.load(Ordering::SeqCst)
    }
}

#[test]
fn progress_rises_to_whole_and_maps_match_unobserved_bake() {
    let baseline = Planet::test_body();
    let total = Planet::bake_steps(SMALL_BODY.radius_m);
    assert!(total > 1);

    let observer = RecordingProgress::new(None);
    let observed =
        Planet::corpus_body_with_progress(CORPUS_SEED, SMALL_BODY, 4, &observer).unwrap();

    assert_eq!(observer.done(), total);
    let history = observer.history.lock().unwrap();
    assert!(!history.is_empty());
    assert!(history.windows(2).all(|w| w[0] < w[1]));
    assert_eq!(*history.last().unwrap(), total);

    assert_eq!(observed.map_digest(), baseline.map_digest());
    assert_eq!(observed.probe_hash(), baseline.probe_hash());

    // Orbit map progress rises step by step and produces identical texels.
    let painter = Painter::new(0.18);
    let level = 4;
    let map_obs = RecordingProgress::new(None);
    let painted = observed
        .map_with_progress(1, level, &painter, 4, &map_obs)
        .unwrap();
    assert_eq!(map_obs.done(), map_steps(level));
    assert_eq!(map_obs.steps(), map_steps(level) as usize);
    let plain = baseline.map(1, level, &painter, 1).unwrap();
    assert_eq!(painted.texels, plain.texels);
}

#[test]
fn cancelled_bake_returns_within_one_step() {
    // Count the exact steps executed: no clock.
    let full = RecordingProgress::new(None);
    let _ = Planet::corpus_body_with_progress(CORPUS_SEED, SMALL_BODY, 4, &full).unwrap();
    let total_calls = full.steps();
    assert!(total_calls > 20, "expected many steps, got {total_calls}");

    // Cancel at step 1 (causes_of), mid-erosion, and inside the final piece-matching stage.
    for target in [1, total_calls / 2, total_calls - 3] {
        let obs = RecordingProgress::new(Some(target));
        let result = Planet::corpus_body_with_progress(CORPUS_SEED, SMALL_BODY, 4, &obs);
        assert!(matches!(result, Err(BakeError::Cancelled)), "target {target}");
        assert_eq!(
            obs.steps(),
            target,
            "bake ran past cancellation step {target}"
        );
        assert!(obs.done() < Planet::bake_steps(SMALL_BODY.radius_m));
    }

    // Pre-cancelled observer runs zero steps.
    let pre = BakeProgress::new(Planet::bake_steps(SMALL_BODY.radius_m));
    pre.cancel();
    assert!(matches!(
        Planet::corpus_body_with_progress(CORPUS_SEED, SMALL_BODY, 4, &pre),
        Err(BakeError::Cancelled)
    ));
    assert_eq!(pre.done(), 0);

    // Orbit map cancel returns within one slice step.
    let planet = Planet::test_body();
    let painter = Painter::new(0.0);
    let map_obs = RecordingProgress::new(Some(3));
    let result = planet.map_with_progress(0, 6, &painter, 4, &map_obs);
    assert!(matches!(result, Err(BakeError::Cancelled)));
    assert_eq!(map_obs.steps(), 3);
}

#[test]
fn cache_round_trip_matches_baked_body_and_orbit_maps() {
    let dir = TempDir::new("roundtrip");
    let painter = Painter::new(0.18);
    let orbit_level = 4;
    let pieces = Arc::new(Pieces::sample());

    let planet = Planet::corpus_body(CORPUS_SEED, SMALL_BODY, 4);
    let orbit: [PaintMap; 6] =
        std::array::from_fn(|f| planet.map(f as u8, orbit_level, &painter, 4).unwrap());
    let refs: [&PaintMap; 6] = std::array::from_fn(|f| &orbit[f]);

    let progress = BakeProgress::new(0);
    cache::save(dir.path(), &planet, &refs, orbit_level, &painter, &progress).unwrap();

    // No temp files remain after atomic rename.
    let entries: Vec<_> = fs::read_dir(dir.path())
        .unwrap()
        .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
        .collect();
    assert_eq!(entries, vec!["body-00.ucpmap"]);

    let size = fs::metadata(cache::file_path(dir.path(), SMALL_BODY.id))
        .unwrap()
        .len();
    assert_eq!(
        Some(size),
        cache::expected_file_size(planet.k(), orbit_level)
    );

    let (loaded, loaded_orbit) = cache::load(
        dir.path(),
        CORPUS_SEED,
        SMALL_BODY,
        pieces,
        orbit_level,
        &painter,
        4,
        &progress,
    )
    .unwrap();

    assert_eq!(loaded.map_digest(), planet.map_digest());
    assert_eq!(loaded.land_map_digest(), planet.land_map_digest());
    assert_eq!(loaded.probe_hash(), planet.probe_hash());
    for face in 0..6 {
        assert_eq!(loaded_orbit[face].side, orbit[face].side);
        assert_eq!(loaded_orbit[face].texels, orbit[face].texels);
    }
    let node = Node::new(0, 2, 4, 5, 3);
    let a = planet.tile(node).unwrap();
    let b = loaded.tile(node).unwrap();
    assert_eq!(a.heights_mm, b.heights_mm);
    assert_eq!(a.positions_mm, b.positions_mm);
    assert_eq!(a.surface, b.surface);
    assert_eq!(a.skirt_mm, b.skirt_mm);
    assert_eq!(planet.bound(node), loaded.bound(node));
}

#[test]
fn damaged_short_foreign_or_mismatched_cache_files_are_refused() {
    let dir = TempDir::new("refusals");
    let painter = Painter::new(0.18);
    let orbit_level = 3;
    let pieces = Arc::new(Pieces::sample());
    let progress = BakeProgress::new(0);

    let planet = Planet::corpus_body(CORPUS_SEED, SMALL_BODY, 4);
    let orbit: [PaintMap; 6] =
        std::array::from_fn(|f| planet.map(f as u8, orbit_level, &painter, 4).unwrap());
    let refs: [&PaintMap; 6] = std::array::from_fn(|f| &orbit[f]);
    let path = cache::file_path(dir.path(), SMALL_BODY.id);

    // Missing file.
    assert!(matches!(
        cache::load(
            dir.path(),
            CORPUS_SEED,
            SMALL_BODY,
            pieces.clone(),
            orbit_level,
            &painter,
            2,
            &progress,
        ),
        Err(CacheRefusal::Missing)
    ));

    cache::save(dir.path(), &planet, &refs, orbit_level, &painter, &progress).unwrap();
    let good = fs::read(&path).unwrap();

    let load_with = |seed, body, level, p: &Painter| {
        cache::load(
            dir.path(),
            seed,
            body,
            pieces.clone(),
            level,
            p,
            2,
            &progress,
        )
    };

    // Another seed.
    assert!(matches!(
        load_with(CORPUS_SEED ^ 1, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::KeyMismatch(_))
    ));
    // Another sea level / relief / orbit level / sun latitude.
    assert!(matches!(
        load_with(
            CORPUS_SEED,
            Body {
                sea_mm: 5_000,
                ..SMALL_BODY
            },
            orbit_level,
            &painter
        ),
        Err(CacheRefusal::KeyMismatch(_))
    ));
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level + 1, &painter),
        Err(CacheRefusal::KeyMismatch(_))
    ));
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &Painter::new(0.42)),
        Err(CacheRefusal::KeyMismatch(_))
    ));

    // Flipped byte in the payload (Texel.h and final orbit rock_tint) -> checksum mismatch.
    for pos in [HEADER_SIZE, good.len() - 1] {
        let mut flipped = good.clone();
        flipped[pos] ^= 0x80;
        fs::write(&path, &flipped).unwrap();
        match load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter) {
            Err(CacheRefusal::Corrupt(msg)) => assert!(msg.contains("checksum"), "{pos}: {msg}"),
            Err(other) => panic!("expected checksum refusal at {pos}, got {other:?}"),
            Ok(_) => panic!("expected checksum refusal at {pos}, got Ok"),
        }
    }

    // Flipped byte in the stored checksum -> checksum mismatch.
    let mut bad_sum = good.clone();
    bad_sum[HEADER_SIZE - 1] ^= 1;
    fs::write(&path, &bad_sum).unwrap();
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::Corrupt(_))
    ));

    // Cut file (both shorter than header and cut mid-payload).
    fs::write(&path, &good[..32]).unwrap();
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::Short(_))
    ));
    fs::write(&path, &good[..good.len() - 17]).unwrap();
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::Short(_))
    ));

    // Trailing bytes.
    let mut extra = good.clone();
    extra.push(0);
    fs::write(&path, &extra).unwrap();
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::Corrupt(_))
    ));

    // Foreign file.
    fs::write(&path, b"not a planet cache at all, just plain text repeated to exceed 160 bytes................................................................................................................................................").unwrap();
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::Foreign(_))
    ));

    // Older format version, older generator version, older paint version.
    for offset in [8usize, 12, 16] {
        let mut older = good.clone();
        older[offset..offset + 4].copy_from_slice(&0u32.to_le_bytes());
        fs::write(&path, &older).unwrap();
        assert!(
            matches!(
                load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
                Err(CacheRefusal::Version(_))
            ),
            "offset {offset}"
        );
    }

    // Bogus huge length in header -> rejected before allocating.
    let mut huge = good.clone();
    huge[96..104].copy_from_slice(&u64::MAX.to_le_bytes());
    fs::write(&path, &huge).unwrap();
    assert!(matches!(
        load_with(CORPUS_SEED, SMALL_BODY, orbit_level, &painter),
        Err(CacheRefusal::Corrupt(_))
    ));
}

#[test]
fn cancelled_save_leaves_no_half_file_and_smallest_body_steps_match() {
    // Smallest test body (k = 12, levels = 0): exact step accounting holds there too.
    let tiny = Body {
        id: 1,
        radius_m: 1_000,
        sea_mm: 0,
        relief_q16: 65_536,
    };
    let obs = RecordingProgress::new(None);
    let planet = Planet::corpus_body_with_progress(CORPUS_SEED, tiny, 2, &obs).unwrap();
    assert_eq!(planet.k(), 12);
    assert_eq!(obs.done(), Planet::bake_steps(tiny.radius_m));

    // A cancelled save leaves neither a final file nor a leftover .tmp file.
    let dir = TempDir::new("cancelled-save");
    let painter = Painter::new(0.0);
    let orbit: [PaintMap; 6] = std::array::from_fn(|f| planet.map(f as u8, 2, &painter, 2).unwrap());
    let refs: [&PaintMap; 6] = std::array::from_fn(|f| &orbit[f]);
    let cancelled = BakeProgress::new(0);
    cancelled.cancel();
    assert!(matches!(
        cache::save(dir.path(), &planet, &refs, 2, &painter, &cancelled),
        Err(CacheRefusal::Cancelled)
    ));
    assert_eq!(fs::read_dir(dir.path()).unwrap().count(), 0);

    // Expected 1,000 km body cache size (k = 21, orbit level 10): 160 + 239,739,366 + 119,537,664.
    assert_eq!(cache::expected_file_size(21, 10), Some(359_277_190));
}

#[test]
fn orbit_key_identifies_body_and_paint_inputs() {
    let planet = Planet::test_body();
    let painter = Painter::new(0.18);
    let base = cache::orbit_key(&planet, &painter);
    let hex = cache::orbit_key_hex(&planet, &painter);
    assert_eq!(hex.len(), 64);
    assert!(hex.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f')));

    // Re-baking the exact same body gives the exact same digest.
    let same = Planet::corpus_body(CORPUS_SEED, SMALL_BODY, 2);
    assert_eq!(cache::orbit_key(&same, &Painter::new(0.18)), base);

    // Every body, paint, library, version or palette input moves the key.
    let other_seed = Planet::corpus_body(CORPUS_SEED ^ 1, SMALL_BODY, 2);
    assert_ne!(cache::orbit_key(&other_seed, &painter), base);

    let other_radius = Planet::corpus_body(
        CORPUS_SEED,
        Body {
            radius_m: SMALL_BODY.radius_m + 1_000,
            ..SMALL_BODY
        },
        2,
    );
    assert_ne!(cache::orbit_key(&other_radius, &painter), base);
    assert_ne!(cache::orbit_key(&planet, &Painter::new(0.0)), base);

    // Q22-quantized star latitude (ucsim C ABI) matches the raw f64 latitude used by ground_maps.
    let q22_painter = Painter::new(f64::from(754_975) / f64::from(1u32 << 22));
    assert_eq!(cache::orbit_key(&planet, &q22_painter), base);

    let pieces = Pieces::sample().digest();
    let pal = uc_planet::paint::palette_digest();
    let sun = 754_975i32;
    let direct = cache::orbit_key_for(
        uc_planet::GENERATOR_VERSION,
        uc_planet::paint::PAINT_VERSION,
        CORPUS_SEED,
        SMALL_BODY,
        sun,
        pieces,
        pal,
    );
    assert_eq!(direct, base);

    // Different generator version, paint version, body id, sea level, relief, pieces digest, or palette digest.
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION + 1,
            uc_planet::paint::PAINT_VERSION,
            CORPUS_SEED,
            SMALL_BODY,
            sun,
            pieces,
            pal
        ),
        base
    );
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION,
            uc_planet::paint::PAINT_VERSION + 1,
            CORPUS_SEED,
            SMALL_BODY,
            sun,
            pieces,
            pal
        ),
        base
    );
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION,
            uc_planet::paint::PAINT_VERSION,
            CORPUS_SEED,
            Body { id: 1, ..SMALL_BODY },
            sun,
            pieces,
            pal
        ),
        base
    );
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION,
            uc_planet::paint::PAINT_VERSION,
            CORPUS_SEED,
            Body { sea_mm: 1_000, ..SMALL_BODY },
            sun,
            pieces,
            pal
        ),
        base
    );
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION,
            uc_planet::paint::PAINT_VERSION,
            CORPUS_SEED,
            Body { relief_q16: 32_768, ..SMALL_BODY },
            sun,
            pieces,
            pal
        ),
        base
    );
    let mut other_pieces = pieces;
    other_pieces[0] ^= 1;
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION,
            uc_planet::paint::PAINT_VERSION,
            CORPUS_SEED,
            SMALL_BODY,
            sun,
            other_pieces,
            pal
        ),
        base
    );
    let mut other_pal = pal;
    other_pal[0] ^= 1;
    assert_ne!(
        cache::orbit_key_for(
            uc_planet::GENERATOR_VERSION,
            uc_planet::paint::PAINT_VERSION,
            CORPUS_SEED,
            SMALL_BODY,
            sun,
            pieces,
            other_pal
        ),
        base
    );
}
