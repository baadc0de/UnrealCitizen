//! The planet handle (`docs/work-packages/WP-W9-planet-in-unreal.md` §5.2, `UC_CAP_PLANET`): `planet_open` validates
//! the whole config, reads the piece library and returns at once, and the bake runs on the library's own thread —
//! bodies one after another, then each body's six orbit maps. The other slots answer from any thread, without a
//! session and without a callback into the host. `ucsim.h` carries the contract: which call refuses what, the
//! buffers' layouts and units, and that a closed handle is recognised for the life of the process.
use crate::records::*;
use std::{
    collections::BTreeMap,
    panic::{AssertUnwindSafe, catch_unwind},
    ptr,
    sync::{
        Arc, Mutex, MutexGuard, PoisonError,
        atomic::{AtomicBool, AtomicU32, Ordering::SeqCst},
    },
    thread::{Builder, JoinHandle, sleep},
    time::Duration,
};
use uc_planet::paint::{PaintMap, Painter};
use uc_planet::{Body, GENERATOR_VERSION, Node, Planet, Pieces};

use crate::{CallResult, Sizes, aligned, guard, input, output, prefix, record, write, write_record};

/// A lock whose data survives a panic elsewhere: the slots hold Arcs and plain values, and a panic between two
/// writes leaves them consistent.
fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(PoisonError::into_inner)
}

/// One planet handle, opaque: the value of a `UcPlanet*` is a number the library hands out once and never again,
/// not an address. Nothing dereferences it, so a closed handle is refused, never followed.
pub struct UcPlanet;

/// The open handles of the process, by number. The lock is held only to look a number up, to put one in or to take
/// one out: never while a bake, a join, a query or a drop of the shared state runs.
struct Handles {
    last: usize,
    open: BTreeMap<usize, Arc<Shared>>,
}

static HANDLES: Mutex<Handles> = Mutex::new(Handles { last: 0, open: BTreeMap::new() });

/// Everything the calls share. Each call works on its own clone of the Arc; a close waits until its own is the last.
struct Shared {
    seed: u64,
    threads: usize,
    corpus: bool,
    bodies: Vec<Body>,
    pieces: Arc<Pieces>,
    pieces_digest: [u8; 32],
    painter: Painter,
    /// Per body, set when its maps are in (the orbit maps follow face by face).
    baked: Mutex<Vec<Option<Arc<Baked>>>>,
    phase: AtomicU32,
    /// The index of the body the bake is working on; `total` when none is.
    body: AtomicU32,
    /// Bodies finished in the current phase.
    done: AtomicU32,
    result: AtomicU32,
    cancel: AtomicBool,
    bake: Mutex<Option<JoinHandle<()>>>,
}

/// One baked body: its ground, the digest of its maps, and its six orbit maps as they go in.
struct Baked {
    planet: Arc<Planet>,
    map_digest: [u8; 32],
    /// The level the bake paints the orbit maps at: 10, or k - 6 on a smaller body (an orbit texel never finer
    /// than a leaf tile's posts; the 1,000 km body gets the 1,024² of WP-W9 §5.1).
    orbit_level: u8,
    orbit: Mutex<[Option<Arc<PaintMap>>; 6]>,
}

impl Shared {
    /// The bake thread: bodies one after another, then each body's orbit maps, then ready. A cancel is seen before
    /// each body and each face of the orbit maps, and after the last one (until pull request G makes it finer,
    /// WP-W9 §5.2); every failure lands in `result`, and the handle stays answerable. Unwinds end here: the entry
    /// points' guard is not on this thread.
    fn bake(self: &Arc<Self>) {
        if catch_unwind(AssertUnwindSafe(|| self.bake_bodies())).is_err() {
            self.stop(UC_PANIC);
        }
    }

    fn stop(&self, code: u32) {
        self.result.store(code, SeqCst);
        self.body.store(self.bodies.len() as u32, SeqCst);
    }

    fn bake_bodies(self: &Arc<Self>) {
        for (index, body) in self.bodies.iter().enumerate() {
            if self.cancel.load(SeqCst) {
                self.stop(UC_PLANET_CANCELLED);
                return;
            }
            self.body.store(index as u32, SeqCst);
            let make = || {
                if self.corpus {
                    Ok(Planet::corpus_body(self.seed, *body, self.threads))
                } else {
                    Planet::new(self.seed, *body, self.pieces.clone(), self.threads)
                        .map_err(|_| UC_INVALID)
                }
            };
            let planet = match catch_unwind(AssertUnwindSafe(make)) {
                Ok(Ok(planet)) => planet,
                Ok(Err(code)) => {
                    self.stop(code);
                    return;
                }
                Err(_) => {
                    self.stop(UC_PANIC);
                    return;
                }
            };
            let planet = Arc::new(planet);
            let baked = Arc::new(Baked {
                map_digest: planet.map_digest(),
                orbit_level: 10u8.min(planet.k() - 6),
                planet,
                orbit: Mutex::new(std::array::from_fn(|_| None)),
            });
            lock(&self.baked)[index] = Some(baked);
            self.done.store(index as u32 + 1, SeqCst);
        }
        self.phase.store(UC_PLANET_PHASE_ORBIT, SeqCst);
        self.done.store(0, SeqCst);
        for index in 0..self.bodies.len() {
            self.body.store(index as u32, SeqCst);
            let baked = lock(&self.baked)[index]
                .clone()
                .expect("the maps phase baked every body");
            for face in 0..6u8 {
                if self.cancel.load(SeqCst) {
                    self.stop(UC_PLANET_CANCELLED);
                    return;
                }
                // A panic painting one face ends the bake in `result` (the handle stays answerable for the rest).
                let map = match catch_unwind(AssertUnwindSafe(|| {
                    baked.planet.map(face, baked.orbit_level, &self.painter, self.threads)
                })) {
                    Ok(Some(map)) => map,
                    Ok(None) => {
                        self.stop(UC_INVALID);
                        return;
                    }
                    Err(_) => {
                        self.stop(UC_PANIC);
                        return;
                    }
                };
                lock(&baked.orbit)[usize::from(face)] = Some(Arc::new(map));
            }
            self.done.store(index as u32 + 1, SeqCst);
        }
        // Nobody reads it after this: a cancel that comes later changes nothing.
        if self.cancel.load(SeqCst) {
            self.stop(UC_PLANET_CANCELLED);
            return;
        }
        self.phase.store(UC_PLANET_PHASE_READY, SeqCst);
        self.body.store(self.bodies.len() as u32, SeqCst);
    }

    /// A body's baked state: UC_INVALID for an index out of range, UC_NO_DATA until its maps are in.
    fn baked(&self, index: u32) -> Result<Arc<Baked>, u32> {
        if index >= self.bodies.len() as u32 {
            return Err(UC_INVALID);
        }
        lock(&self.baked)[index as usize].clone().ok_or(UC_NO_DATA)
    }

    fn status(&self) -> UcPlanetStatus {
        let mut map_digests = [[0u8; 32]; UC_PLANET_BODIES_MAX as usize];
        for (slot, digest) in lock(&self.baked).iter().zip(map_digests.iter_mut()) {
            if let Some(baked) = slot {
                *digest = baked.map_digest;
            }
        }
        UcPlanetStatus {
            phase: self.phase.load(SeqCst),
            body: self.body.load(SeqCst),
            done: self.done.load(SeqCst),
            total: self.bodies.len() as u32,
            result: self.result.load(SeqCst),
            generator_version: GENERATOR_VERSION,
            pieces_digest: self.pieces_digest,
            map_digests,
            ..Default::default()
        }
    }
}

/// Validate the whole config and read the pieces before any handle exists: every wrong input is UC_INVALID here,
/// with no handle written.
fn open_shared(cfg: UcPlanetConfig) -> Result<Shared, u32> {
    if cfg.reserved != 0
        || cfg.corpus > 1
        || cfg.threads == 0
        || cfg.threads > UC_PLANET_THREADS_MAX
        || cfg.sun_lat_q22.unsigned_abs() > u32::try_from(UC_PLANET_SUN_LAT_MAX_Q22).unwrap()
    {
        return Err(UC_INVALID);
    }
    if cfg.body_count == 0 || cfg.body_count > UC_PLANET_BODIES_MAX {
        return Err(UC_INVALID);
    }
    let corpus = cfg.corpus == 1;
    // The crate's own bound (Planet::new); the corpus door lets a test body go below it.
    let radius_lo = if corpus { UC_PLANET_TEST_RADIUS_MIN_M } else { UC_PLANET_RADIUS_MIN_M };
    let rows = unsafe { input(cfg.bodies, cfg.body_count)? };
    // body_count is at least one, so the base is a real pointer; a plain array element, read whole.
    if !(rows.as_ptr() as usize).is_multiple_of(align_of::<UcPlanetBody>()) {
        return Err(UC_INVALID);
    }
    let mut bodies = Vec::with_capacity(cfg.body_count as usize);
    for spec in rows {
        let b = unsafe { ptr::read(spec) };
        if b.reserved != 0
            || b.id > 255
            || !(radius_lo..=UC_PLANET_RADIUS_MAX_M).contains(&b.radius_m)
            || b.relief_q16 > UC_PLANET_RELIEF_MAX_Q16
            || bodies.iter().any(|body: &Body| u32::from(body.id) == b.id)
        {
            return Err(UC_INVALID);
        }
        bodies.push(Body {
            id: b.id as u8,
            radius_m: b.radius_m,
            sea_mm: b.sea_mm,
            relief_q16: b.relief_q16,
        });
    }
    let pieces = if corpus {
        if !cfg.pieces.is_null() || cfg.pieces_len != 0 {
            return Err(UC_INVALID);
        }
        Arc::new(Pieces::sample())
    } else {
        let bytes = unsafe { input(cfg.pieces, cfg.pieces_len)? };
        if bytes.is_empty() {
            return Err(UC_INVALID);
        }
        let folder = std::str::from_utf8(bytes).map_err(|_| UC_INVALID)?;
        Arc::new(Pieces::open(std::path::Path::new(folder)).map_err(|_| UC_INVALID)?)
    };
    // The cache folder is pull request G's (the stored maps); it is not read until then.
    if !cfg.cache.is_null() && std::str::from_utf8(unsafe { input(cfg.cache, cfg.cache_len)? }).is_err() {
        return Err(UC_INVALID);
    }
    let painter = Painter::new(f64::from(cfg.sun_lat_q22) / (1u32 << 22) as f64);
    Ok(Shared {
        seed: cfg.seed,
        threads: cfg.threads as usize,
        corpus,
        bodies,
        pieces_digest: pieces.digest(),
        pieces,
        painter,
        baked: Mutex::new((0..cfg.body_count).map(|_| None).collect()),
        phase: AtomicU32::new(UC_PLANET_PHASE_MAPS),
        body: AtomicU32::new(0),
        done: AtomicU32::new(0),
        result: AtomicU32::new(UC_OK),
        cancel: AtomicBool::new(false),
        bake: Mutex::new(None),
    })
}

/// Every slot that takes a handle, but `planet_close`: the call works on its own clone of what the number names,
/// with the table's lock let go. A number that names nothing (closed, null) is UC_INVALID.
fn planet_call(handle: *mut UcPlanet, call: impl FnOnce(&Shared) -> CallResult) -> u32 {
    guard(|| {
        let shared = lock(&HANDLES).open.get(&handle.addr()).cloned().ok_or(UC_INVALID)?;
        call(&shared)
    })
}

/// UC_CAP_PLANET: open a handle that bakes the named bodies on its own threads and answers queries from any
/// thread. Validates the whole config, reads the piece library (a missing or wrong one is UC_INVALID) and returns
/// at once; the bake's progress is in `planet_status`. The handle is a number that no other open of this process
/// gets, before or after. On failure the handle is null, except on UC_BAD_FP_MODE, which writes nothing.
///
/// # Safety
/// `config` must point to an aligned, initialized record readable for the call. `out` must point to separate,
/// exclusively writable handle storage.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_open(config: *const UcPlanetConfig, out: *mut *mut UcPlanet) -> u32 {
    guard(|| unsafe {
        write(out, ptr::null_mut())?;
        let shared = Arc::new(open_shared(record(config)?)?);
        let bake = Builder::new()
            .name("ucsim-planet".into())
            .spawn({
                let shared = shared.clone();
                move || shared.bake()
            })
            .map_err(|_| UC_INVALID)?;
        *lock(&shared.bake) = Some(bake);
        let number = {
            let mut handles = lock(&HANDLES);
            handles.last += 1;
            let number = handles.last;
            handles.open.insert(number, shared);
            number
        };
        write(out, ptr::without_provenance_mut(number))
    })
}

/// UC_CAP_PLANET: the bake's progress (`UcPlanetStatus`). Polled from any thread; no callback ever runs from the
/// library.
///
/// # Safety
/// `planet` is any value (ucsim.h); `out` is aligned storage for one `UcPlanetStatus` whose size is set.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_status(planet: *mut UcPlanet, out: *mut UcPlanetStatus) -> u32 {
    planet_call(planet, |shared| unsafe { write_record(out, shared.status()) })
}

/// UC_CAP_PLANET: stop the bake after the body, or the face of the orbit maps, that it is working on (until pull
/// request G makes that finer); what is already baked stays answerable. `planet_status` then reports
/// `UC_PLANET_CANCELLED`, always when a body or a face was left out. A no-op once everything is baked.
///
/// # Safety
/// `planet` is any value (ucsim.h).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_cancel(planet: *mut UcPlanet) -> u32 {
    planet_call(planet, |shared| {
        shared.cancel.store(true, SeqCst);
        Ok(())
    })
}

/// UC_CAP_PLANET: close the handle: cancel the bake, join it (until pull request G that may wait for the body being
/// baked), wait for the calls in flight, free the planet. Every call with this handle that comes
/// after the close has begun, a second close included, is UC_INVALID, from any thread, for the life of the process.
///
/// # Safety
/// `planet` is any value (ucsim.h).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_close(planet: *mut UcPlanet) -> u32 {
    guard(|| {
        let shared = lock(&HANDLES).open.remove(&planet.addr()).ok_or(UC_INVALID)?;
        shared.cancel.store(true, SeqCst);
        let bake = lock(&shared.bake).take();
        if let Some(bake) = bake {
            let _ = bake.join();
        }
        // The number is out of the table, so nobody takes a new clone: the count only falls, and at one the calls
        // in flight have left. They may still paint a whole map: sleep, not spin.
        while Arc::strong_count(&shared) > 1 {
            sleep(Duration::from_millis(1));
        }
        Ok(())
    })
}

/// UC_CAP_PLANET: one baked body (`UcPlanetBodyInfo`): its lattice level k, the tile levels it serves and its
/// config row. UC_INVALID for an index out of range; UC_NO_DATA until the body's maps are in.
///
/// # Safety
/// `planet` is any value (ucsim.h); `out` is aligned storage for one `UcPlanetBodyInfo` whose size is set.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_body(
    planet: *mut UcPlanet,
    body: u32,
    out: *mut UcPlanetBodyInfo,
) -> u32 {
    planet_call(planet, |shared| unsafe {
        let baked = shared.baked(body)?;
        let spec = shared.bodies[body as usize];
        let k = u32::from(baked.planet.k());
        write_record(
            out,
            UcPlanetBodyInfo {
                id: u32::from(spec.id),
                k,
                // The tile levels: 0 to k - 6 inclusive.
                levels: k - 5,
                radius_m: spec.radius_m,
                sea_mm: spec.sea_mm,
                relief_q16: spec.relief_q16,
                ..Default::default()
            },
        )
    })
}

/// UC_CAP_PLANET: one tile of WP-W9 §5.1 into the caller's buffers: the `UcPlanetTile` record and
/// `UC_PLANET_TILE_POSTS` `UcPlanetPost`, row-major, border corners zero. Any thread, as soon as the body's maps
/// are in. The node's shape is validated first (UC_INVALID for a body index out of range, a face, a level above
/// k - 6, or an index off the grid), then the body's readiness (UC_NO_DATA), and the bits are the crate's own tile
/// and paint rule, bit for bit.
///
/// # Safety
/// `planet` is any value (ucsim.h). `tile` is aligned storage for one `UcPlanetTile` whose size is set; `posts`
/// is aligned storage for `UC_PLANET_TILE_POSTS` posts. Both are exclusively writable for this call alone.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_tile(
    planet: *mut UcPlanet,
    body: u32,
    face: u32,
    level: u32,
    i: u32,
    j: u32,
    tile: *mut UcPlanetTile,
    posts: *mut UcPlanetPost,
) -> u32 {
    planet_call(planet, |shared| unsafe {
        aligned(tile)?;
        prefix(UcPlanetTile::SIZES, tile.cast::<u32>().read()).ok_or(UC_INVALID)?;
        aligned(posts)?;
        if body >= shared.bodies.len() as u32 || face >= 6 || level > 23 || i >= 1 << level || j >= 1 << level {
            return Err(UC_INVALID);
        }
        let baked = shared.baked(body)?;
        let k = u32::from(baked.planet.k());
        if level > k - 6 {
            return Err(UC_INVALID);
        }
        let spec = shared.bodies[body as usize];
        let node = Node::new(spec.id, face as u8, level as u8, i, j);
        let Some(mesh) = baked.planet.tile(node) else {
            return Err(UC_INVALID);
        };
        let Some(records) = baked.planet.paint_tile(&mesh, &shared.painter) else {
            return Err(UC_INVALID);
        };
        write_record(
            tile,
            UcPlanetTile {
                body,
                face,
                level,
                i,
                j,
                center_mm: mesh.center_mm,
                axes: mesh.axes,
                height_range_mm: mesh.height_range_mm,
                skirt_mm: mesh.skirt_mm,
                ..Default::default()
            },
        )?;
        let out = std::slice::from_raw_parts_mut(posts, UC_PLANET_TILE_POSTS as usize);
        for (index, post) in out.iter_mut().enumerate() {
            *post = UcPlanetPost {
                position_mm: mesh.positions_mm[index],
                height_mm: mesh.heights_mm[index],
                record: records[index].bytes(),
                rock_tint: uc_planet::paint::rock_tint(mesh.surface[index].landscape),
                reserved: [0; 7],
            };
        }
        Ok(())
    })
}

/// UC_CAP_PLANET: the least and greatest height over a node at any level up to k, two i32 in millimetres above the
/// reference sphere. The node's shape first (UC_INVALID), then the body's readiness (UC_NO_DATA), then the level.
///
/// # Safety
/// `planet` is any value (ucsim.h); `out` is aligned, writable storage for two i32.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_bound(
    planet: *mut UcPlanet,
    body: u32,
    face: u32,
    level: u32,
    i: u32,
    j: u32,
    out: *mut i32,
) -> u32 {
    planet_call(planet, |shared| unsafe {
        aligned(out)?;
        if body >= shared.bodies.len() as u32 || face >= 6 || level > 23 || i >= 1 << level || j >= 1 << level {
            return Err(UC_INVALID);
        }
        let baked = shared.baked(body)?;
        let spec = shared.bodies[body as usize];
        if level > u32::from(baked.planet.k()) {
            return Err(UC_INVALID);
        }
        let (lo, hi) = baked.planet.bound(Node::new(spec.id, face as u8, level as u8, i, j));
        out.write(lo);
        out.add(1).write(hi);
        Ok(())
    })
}

/// UC_CAP_PLANET: the ground's height in millimetres above the reference sphere under a direction in the body
/// frame, at the body's finest detail — the camera's floor and the 1 cm gate. `direction` is a unit vector,
/// binary64, its squared length within 2e-6 of 1. UC_INVALID for a bad index or vector; UC_NO_DATA until the body's
/// maps are in.
///
/// # Safety
/// `planet` is any value (ucsim.h); `direction` is aligned and readable for three f64; `out` is aligned,
/// writable storage for one i32.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_height(
    planet: *mut UcPlanet,
    body: u32,
    direction: *const f64,
    out: *mut i32,
) -> u32 {
    planet_call(planet, |shared| unsafe {
        aligned(out)?;
        aligned(direction.cast_mut())?;
        let d = direction.cast::<[f64; 3]>().read();
        let len2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if body >= shared.bodies.len() as u32 || (len2 - 1.0).abs() > 2.0e-6 {
            return Err(UC_INVALID);
        }
        let baked = shared.baked(body)?;
        write(out, baked.planet.height_at(d))
    })
}

/// UC_CAP_PLANET: one orbit map of a face and level (`UcPlanetTexel`, row-major). The bake paints every face at its
/// own level (10, or k - 6 on a small body) and this serves that map, face by face as it goes in; another level up
/// to `UC_PLANET_MAP_LEVEL_MAX` is computed on the calling thread and not stored. `*required` is the texel count;
/// UC_TOO_SMALL (writing only it) when capacity is below it; a sizing call passes `texels` null and capacity 0.
/// Nothing is written on a wrong body, face or level.
///
/// # Safety
/// `planet` is any value (ucsim.h). `required` is aligned, writable storage for one u32; for nonzero
/// `capacity`, `texels` is aligned, exclusively writable storage for that many texels.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn uc_planet_map(
    planet: *mut UcPlanet,
    body: u32,
    face: u32,
    level: u32,
    texels: *mut UcPlanetTexel,
    capacity: u32,
    required: *mut u32,
) -> u32 {
    planet_call(planet, |shared| unsafe {
        output(texels, capacity)?;
        aligned(required)?;
        if body >= shared.bodies.len() as u32 || face >= 6 || level > UC_PLANET_MAP_LEVEL_MAX {
            return Err(UC_INVALID);
        }
        let baked = shared.baked(body)?;
        let count = 1u32 << (2 * level);
        required.write(count);
        if capacity < count {
            return Err(UC_TOO_SMALL);
        }
        let map = if u32::from(baked.orbit_level) == level {
            // The baked level: served as painted; a face not yet in is UC_NO_DATA.
            lock(&baked.orbit)[face as usize].clone().ok_or(UC_NO_DATA)?
        } else {
            Arc::new(
                baked
                    .planet
                    .map(face as u8, level as u8, &shared.painter, shared.threads)
                    .ok_or(UC_INVALID)?,
            )
        };
        let out = std::slice::from_raw_parts_mut(texels, count as usize);
        for (texel, source) in out.iter_mut().zip(map.texels.iter()) {
            *texel = UcPlanetTexel {
                record: source.record.bytes(),
                normal_q15: source.normal_q15,
                height_mm: source.height_mm,
                rock_tint: source.rock_tint,
                reserved: [0; 3],
            };
        }
        Ok(())
    })
}
