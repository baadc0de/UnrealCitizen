//! The library of terrain pieces: which squares of ground it holds, how one is cut, and how they are stored.
//!
//! # The format
//!
//! A library is a folder of six files of numbers and one of text. The numbers are little endian and follow each other
//! without a header: sheet by sheet, in a sheet row by row (`[row][column]`). With `n` sheets:
//!
//! | File | Type | Numbers | What |
//! |---|---|---|---|
//! | `sheets.i16` | `i16` | `[n][1024][1024]` | detail, 0.1 m, posts of 32 m: the ground minus the curve through the nodes |
//! | `sheets_1.i16` | `i16` | `[n][512][512]` | the same, smoothed, at every second post: 64 m |
//! | `sheets_2.i16` | `i16` | `[n][256][256]` | at every fourth: 128 m |
//! | `sheets_3.i16` | `i16` | `[n][128][128]` | at every eighth: 256 m |
//! | `nodes.i32` | `i32` | `[n][43][43]` | heights at the maps' spacing, mm: node `k` lies at post `8 + 24 k` |
//! | `landscape.u8` | `u8` | `[n]` | the sheet's [`Landscape`], 0 to 7: its place among the eight weights of a texel |
//! | `sheets.json` | text | | `digest`, 64 hexadecimal digits; for people also landscape, seed and digest of each sheet |
//!
//! **The digest** is BLAKE3 over the bytes of the six files of numbers, in the order of the table. A sheet's own digest
//! is that of a library with this sheet alone. `sheets.json` is written last: a folder without it is not finished.
//!
//! **The curve** is `curve` below, along one axis and then along the other. The two orders give different ground, and
//! a piece may be laid with a quarter turn, so the detail is taken against the middle of both. At its outer posts, 0 to
//! 31 and 993 to 1,023, the curve also needs nodes beyond the stored ones.
use std::{
    fs,
    io::ErrorKind,
    panic,
    path::Path,
    sync::atomic::{AtomicUsize, Ordering},
    thread,
};

pub use crate::erode::Landscape;
use crate::erode::{self, POSTS as GROUND};

/// Posts a side of a sheet, and how far inside the ground that it is cut from its first one lies.
const POSTS: usize = 1024;
const MARGIN: usize = (GROUND - POSTS) / 2;
/// Posts from one node to the next: a texel of the maps.
const SPACING: usize = 24;
/// Nodes a side of the ground, the first on its first post; the stored ones are the 43 from number 2 on.
const GROUND_NODES: usize = GROUND / SPACING;
const NODES: usize = 43;
const FIRST_NODE: usize = 2;

/// What a sheet is made from.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Source {
    pub landscape: Landscape,
    pub seed: u64,
}

/// The sheets of the library, in its order.
pub fn sources() -> Vec<Source> {
    [
        (Landscape::Alpine, 6),
        (Landscape::Glacial, 5),
        (Landscape::Fluvial, 5),
        (Landscape::Old, 5),
        (Landscape::Arid, 4),
        (Landscape::Canyon, 4),
        (Landscape::Volcanic, 4),
        (Landscape::Plain, 3),
    ]
    .into_iter()
    .flat_map(|(landscape, count)| (7000..7000 + count).map(move |seed| Source { landscape, seed }))
    .collect()
}

/// One piece as it is stored.
pub struct Sheet {
    pub source: Source,
    /// Heights at the maps' spacing, mm.
    nodes: Vec<i32>,
    /// 0.1 m, at posts of 32, 64, 128 and 256 m.
    detail: [Vec<i16>; 4],
}

/// Makes the sheets of `sources` on so many threads, each of which takes about 0.5 GB. The number changes no bit.
/// `done` hears of each sheet when it is made, in any order.
pub fn make(sources: &[Source], threads: usize, done: impl Fn(usize, &Sheet) + Sync) -> Vec<Sheet> {
    in_order(sources.len(), threads, |k| {
        let Source { landscape, seed } = sources[k];
        let sheet = Sheet::cut(sources[k], &erode::ground(landscape, seed));
        done(k, &sheet);
        sheet
    })
}

/// `work(0)`, `work(1)` .. in this order, each done by the next free thread.
fn in_order<T: Send>(count: usize, threads: usize, work: impl Fn(usize) -> T + Sync) -> Vec<T> {
    let next = AtomicUsize::new(0);
    let worker = || {
        let mut done = Vec::new();
        loop {
            let k = next.fetch_add(1, Ordering::Relaxed);
            if k >= count {
                return done;
            }
            done.push((k, work(k)));
        }
    };
    let mut all = thread::scope(|scope| {
        let workers: Vec<_> = (0..threads.max(1)).map(|_| scope.spawn(worker)).collect();
        let join = |worker: thread::ScopedJoinHandle<'_, Vec<(usize, T)>>| {
            worker.join().unwrap_or_else(|e| panic::resume_unwind(e))
        };
        workers.into_iter().flat_map(join).collect::<Vec<_>>()
    });
    all.sort_by_key(|(k, _)| *k);
    all.into_iter().map(|(_, value)| value).collect()
}

/// Writes a library into a folder, which is made when it is absent.
pub fn write(folder: &Path, sheets: &[Sheet]) -> Result<(), String> {
    fs::create_dir_all(folder).map_err(|e| format!("{}: {e}", folder.display()))?;
    let write = |name: &str, bytes: &[u8]| {
        let path = folder.join(name);
        fs::write(&path, bytes).map_err(|e| format!("{}: {e}", path.display()))
    };
    // An older library's text would call the new files finished before they are.
    let finished = folder.join("sheets.json");
    match fs::remove_file(&finished) {
        Err(e) if e.kind() != ErrorKind::NotFound => {
            return Err(format!("{}: {e}", finished.display()));
        }
        _ => {}
    }
    for (name, bytes) in files(sheets) {
        write(name, &bytes)?;
    }
    let lines: Vec<String> = sheets
        .iter()
        .map(|sheet| {
            let Source { landscape, seed } = sheet.source;
            let (name, digest) = (landscape.name(), sheet.digest());
            format!(r#"  {{"landscape": "{name}", "seed": {seed}, "digest": "{digest}"}}"#)
        })
        .collect();
    let (digest, lines) = (digest(sheets), lines.join(",\n"));
    let text = format!("{{\n \"digest\": \"{digest}\",\n \"sheets\": [\n{lines}\n ]\n}}\n");
    write("sheets.json.new", text.as_bytes())?;
    fs::rename(folder.join("sheets.json.new"), &finished)
        .map_err(|e| format!("{}: {e}", finished.display()))
}

pub fn digest(sheets: &[Sheet]) -> blake3::Hash {
    let mut hasher = blake3::Hasher::new();
    for (_, bytes) in files(sheets) {
        hasher.update(&bytes);
    }
    hasher.finalize()
}

/// The files of numbers, in the order of the digest.
fn files(sheets: &[Sheet]) -> [(&'static str, Vec<u8>); 6] {
    let detail = |m: usize| {
        let posts = sheets.iter().flat_map(|sheet| &sheet.detail[m]);
        posts.flat_map(|v| v.to_le_bytes()).collect()
    };
    let kinds = sheets.iter().map(|sheet| sheet.source.landscape as u8);
    let nodes = sheets.iter().flat_map(|sheet| &sheet.nodes);
    [
        ("sheets.i16", detail(0)),
        ("sheets_1.i16", detail(1)),
        ("sheets_2.i16", detail(2)),
        ("sheets_3.i16", detail(3)),
        ("nodes.i32", nodes.flat_map(|v| v.to_le_bytes()).collect()),
        ("landscape.u8", kinds.collect()),
    ]
}

impl Sheet {
    pub fn digest(&self) -> blake3::Hash {
        digest(std::slice::from_ref(self))
    }

    /// `ground`: `GROUND` x `GROUND` heights in m, posts of 32 m.
    fn cut(source: Source, ground: &[f64]) -> Self {
        let nodes: Vec<i64> = means(&means(ground, GROUND), GROUND)
            .into_iter()
            .map(|m| libm::rint(m * 1000.0) as i64)
            .collect();
        let curve = middle_curve(&nodes, GROUND_NODES, MARGIN as i64);
        let mut detail = Vec::with_capacity(POSTS * POSTS);
        for (k, curve) in curve.into_iter().enumerate() {
            let (x, y) = (k % POSTS, k / POSTS);
            let ground = ground[(MARGIN + y) * GROUND + MARGIN + x];
            let tenths = libm::rint((ground - curve) * 10.0);
            assert!(
                libm::fabs(tenths) <= f64::from(i16::MAX),
                "detail over 3 km"
            );
            detail.push(tenths as i16);
        }
        let nodes = (FIRST_NODE..FIRST_NODE + NODES)
            .flat_map(|y| &nodes[y * GROUND_NODES + FIRST_NODE..][..NODES])
            .map(|&mm| mm as i32)
            .collect();
        Self {
            source,
            nodes,
            detail: coarser(detail),
        }
    }
}

/// For each row of posts the means of the 25 around each node, the two outermost counted half; beyond the edge its
/// last post counts again. Rows become columns, so that twice this is the mean over a square, the right way round.
fn means(posts: &[f64], a_row: usize) -> Vec<f64> {
    let reach = SPACING as i64 / 2;
    let mean = |row: &[f64], node: usize| {
        let at = |d: i64| row[((node * SPACING) as i64 + d).clamp(0, a_row as i64 - 1) as usize];
        let inner: f64 = (1 - reach..reach).map(at).sum();
        (inner + 0.5 * (at(-reach) + at(reach))) / SPACING as f64
    };
    (0..a_row / SPACING)
        .flat_map(|node| posts.chunks(a_row).map(move |row| mean(row, node)))
        .collect()
}

/// The middle of the two curves through a square of nodes (mm), in m at the posts of a sheet, whose first one lies
/// `first` posts after the first node.
fn middle_curve(nodes: &[i64], a_side: usize, first: i64) -> Vec<f64> {
    let turned: Vec<i64> = (0..a_side * a_side)
        .map(|k| nodes[k % a_side * a_side + k / a_side])
        .collect();
    let [x_then_y, y_then_x] = [nodes, &turned].map(|nodes| {
        let once = curves(nodes, a_side, first);
        curves(&once, a_side, first)
    });
    (0..POSTS * POSTS)
        .map(|k| (x_then_y[k] + y_then_x[k % POSTS * POSTS + k / POSTS]) as f64 / 2000.0)
        .collect()
}

/// The curve through each row of nodes at the posts of a sheet. Rows become columns.
fn curves(nodes: &[i64], a_row: usize, first: i64) -> Vec<i64> {
    let spacing = SPACING as i64;
    (0..POSTS as i64)
        .flat_map(|post| {
            let from_node = first + post;
            let node = from_node.div_euclid(spacing);
            let t = (from_node.rem_euclid(spacing) * 65_536 + spacing / 2) / spacing;
            nodes.chunks(a_row).map(move |row| {
                let at = |b: i64| row[(node + b).clamp(0, a_row as i64 - 1) as usize];
                curve([at(-1), at(0), at(1), at(2)], t)
            })
        })
        .collect()
}

/// Between the second and the third of four heights, `t` / 65,536 of the way. It never leaves the range of these two:
/// it is flat at a node that lies higher or lower than both beside it, and at others at most three times as steep as
/// the lesser step. Part of the format: the sheets are cut against this curve, whatever curve the maps are read with.
fn curve(h: [i64; 4], t: i64) -> i64 {
    let fall = |a: i64, b: i64| {
        if a.signum() * b.signum() <= 0 {
            return 0;
        }
        a.signum() * ((a + b).abs() / 2).min(3 * a.abs().min(b.abs()))
    };
    let step = h[2] - h[1];
    let (from, to) = (fall(h[1] - h[0], step), fall(step, h[3] - h[2]));
    let (a, b) = (3 * step - 2 * from - to, from + to - 2 * step);
    h[1] + ((((((((b * t) >> 16) + a) * t) >> 16) + from) * t) >> 16)
}

/// The detail and its three coarser copies. Each is made from the one before at every second post, by the weights 1 2 1
/// along both axes, from whole sums that are rounded for the file alone.
fn coarser(detail: Vec<i16>) -> [Vec<i16>; 4] {
    let mut sums: Vec<i64> = detail.iter().map(|&v| i64::from(v)).collect();
    let copies = [1, 2, 3].map(|m| {
        let (side, half) = (POSTS >> (m - 1), POSTS >> m);
        let around = |k: usize| [(2 * k).saturating_sub(1), 2 * k, 2 * k, 2 * k + 1];
        sums = (0..half * half)
            .map(|k| {
                let rows = around(k / half).into_iter();
                rows.flat_map(|y| around(k % half).map(|x| sums[y * side + x]))
                    .sum()
            })
            .collect();
        let weights = f64::from(1 << (4 * m));
        sums.iter()
            .map(|&sum| libm::rint(sum as f64 / weights) as i16)
            .collect()
    });
    let [first, second, third] = copies;
    [detail, first, second, third]
}

#[cfg(test)]
mod tests {
    use super::*;

    const SOURCE: Source = Source {
        landscape: Landscape::Old,
        seed: 1,
    };

    /// Hills of three widths, by one sum and one product a post.
    fn hills() -> Vec<f64> {
        let hill = |k: usize, width: usize| {
            let t = (k % width) as f64 / width as f64;
            4.0 * t * (1.0 - t)
        };
        (0..GROUND * GROUND)
            .map(|k| (k % GROUND, k / GROUND))
            .map(|(x, y)| 900.0 * hill(x, 310) * hill(y, 270) + 40.0 * hill(x + 2 * y, 37))
            .collect()
    }

    #[test]
    fn nodes_curve_and_detail_give_the_ground_back() {
        let ground = hills();
        let sheet = Sheet::cut(SOURCE, &ground);
        let nodes: Vec<i64> = sheet.nodes.iter().map(|&mm| i64::from(mm)).collect();
        let curve = middle_curve(&nodes, NODES, -8);
        for y in 32..=992 {
            for x in 32..=992 {
                let k = y * POSTS + x;
                let height = curve[k] + f64::from(sheet.detail[0][k]) / 10.0;
                let error = height - ground[(MARGIN + y) * GROUND + MARGIN + x];
                // Half of the detail's unit; the last digits of the sum come on top.
                assert!(libm::fabs(error) < 0.050_001, "{x} {y}: {error} m");
            }
        }
        assert_eq!(sheet.digest().to_hex()[..16], *"264ced1faae14d30");
    }

    #[test]
    fn two_threads_make_the_sheets_of_one() {
        let sources = sources();
        let make = |threads| {
            in_order(4, threads, |k| {
                let Source { landscape, seed } = sources[7 * k];
                erode::square(landscape, seed, 6)
            })
        };
        assert!(make(1) == make(2));
    }

    #[test]
    fn a_folder_states_the_digest_of_its_files() {
        let folder = std::env::temp_dir().join(format!("uc-planet-cut-{}", std::process::id()));
        let sheet = Sheet::cut(SOURCE, &vec![0.0; GROUND * GROUND]);
        write(&folder, &[sheet]).unwrap();
        let read = |name: &str| fs::read(folder.join(name)).unwrap();
        let mut hasher = blake3::Hasher::new();
        for (name, bytes) in [
            ("sheets.i16", 2 * 1024 * 1024),
            ("sheets_1.i16", 2 * 512 * 512),
            ("sheets_2.i16", 2 * 256 * 256),
            ("sheets_3.i16", 2 * 128 * 128),
            ("nodes.i32", 4 * 43 * 43),
            ("landscape.u8", 1),
        ] {
            assert_eq!(read(name).len(), bytes, "{name}");
            hasher.update(&read(name));
        }
        let text = String::from_utf8(read("sheets.json")).unwrap();
        fs::remove_dir_all(&folder).unwrap();
        let stated = format!("{{\n \"digest\": \"{}\",", hasher.finalize());
        assert!(text.starts_with(&stated), "{text}");
    }

    #[test]
    fn a_run_that_stops_half_way_leaves_no_finished_folder() {
        let folder = std::env::temp_dir().join(format!("uc-planet-half-{}", std::process::id()));
        let sheet = [Sheet::cut(SOURCE, &vec![0.0; GROUND * GROUND])];
        write(&folder, &sheet).unwrap();
        // The third file cannot be written: a folder has its name.
        fs::remove_file(folder.join("sheets_2.i16")).unwrap();
        fs::create_dir(folder.join("sheets_2.i16")).unwrap();
        let stopped = write(&folder, &sheet);
        let finished = folder.join("sheets.json").exists();
        fs::remove_dir_all(&folder).unwrap();
        assert!(stopped.is_err() && !finished);
    }
}
