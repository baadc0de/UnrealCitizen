//! The weather of a body to look at: a node, the storms, one storm's passport, a picture and a film of the whole body.
use std::{
    env,
    error::Error,
    f64::consts::{FRAC_PI_4, PI, TAU},
    fs,
    io::{BufWriter, Write},
    path::Path,
    process::{Command, Stdio},
    thread,
    time::Instant,
};

use uc_planet::{
    PostAddr,
    sky::{
        Body, Fall, KEYFRAME_TICKS, Node, Sky, Storm, StormId, StormKind,
        v1::{Climate, Weather},
    },
};

#[path = "sky/orbit.rs"]
mod orbit;
use orbit::Orbit;

const USAGE: &str = "usage: sky node <face> <i> <j> | storms | storm <id> | belts | cost | picture <png> | film <mp4>
  | orbit <png> | orbit <mp4> (from near the body, under a low sun; --hours 7)
  --seed 1 --radius 1000 (km) --rate 1 (storms) --keyframe 0 --level 0 (film and picture: 1) --threads 8
  film, belts: --hours 21 (three days of the body); belts: --step 60 (keyframes)";
/// Hours of the body's day, for the clock in the corner.
const DAY_H: f64 = 7.0;
const BT709: &str = "scale=out_color_matrix=bt709:out_range=tv,\
                     setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709";
const WIDTH: usize = 1920;
const HEIGHT: usize = 1080;
type Vec3 = [f64; 3];
type Result<T> = std::result::Result<T, Box<dyn Error>>;

struct Args {
    words: Vec<String>,
    options: Vec<(String, String)>,
}

impl Args {
    fn read() -> Result<Self> {
        let (mut words, mut options) = (vec![], vec![]);
        let mut args = env::args().skip(1);
        while let Some(arg) = args.next() {
            match arg.strip_prefix("--") {
                Some(name) => options.push((name.to_string(), args.next().ok_or(USAGE)?)),
                None => words.push(arg),
            }
        }
        Ok(Self { words, options })
    }

    fn option<T: std::str::FromStr>(&self, name: &str, default: T) -> Result<T> {
        match self.options.iter().find(|(n, _)| n == name) {
            Some((_, value)) => value
                .parse()
                .map_err(|_| format!("--{name} {value}\n{USAGE}").into()),
            None => Ok(default),
        }
    }
}

fn main() -> Result<()> {
    let args = Args::read()?;
    let rate: f64 = args.option("rate", 1.0)?;
    let body = Body {
        id: 1,
        radius_m: args.option("radius", 1000u32)? * 1000,
        fall: Fall::Water,
        storm_rate_q8: (rate * 256.0).round() as u16,
    };
    let weather = Weather::new(args.option("seed", 1)?, &[body])?;
    let keyframe: u32 = args.option("keyframe", 0)?;
    let threads: usize = args.option("threads", 8)?;
    let hours: u32 = args.option("hours", 21)?;
    let words: Vec<&str> = args.words.iter().map(String::as_str).collect();
    match words[..] {
        ["node", face, i, j] => {
            let level = weather.nodes_a_side(body.id).ilog2() as u8;
            let n = PostAddr::new(body.id, face.parse()?, level, i.parse()?, j.parse()?);
            let node = weather.node(n, args.option("level", 0)?, keyframe);
            println!("{node:?}\n{:?}", weather.climate(n));
            println!(
                "base {} m, top {} m, sight {} m",
                node.base_m(),
                node.top_m(),
                node.visibility_m()
            );
        }
        ["storms"] => {
            let mut storms = vec![];
            weather.storms(body.id, keyframe, &mut storms);
            for storm in &storms {
                print_storm(storm);
            }
            println!("{} storms", storms.len());
        }
        ["storm", id] => passport(
            &weather,
            body.id,
            StormId(u64::from_str_radix(id, 16)?),
            keyframe,
        )?,
        ["belts"] => belts(
            &weather,
            body,
            keyframe,
            hours * 60,
            args.option("step", 60)?,
            args.option("level", 2)?,
            threads,
        ),
        ["cost"] => cost(&weather, body, keyframe),
        ["picture", file] => {
            let screen = Screen::new(&weather, body, args.option("level", 1)?, rate, threads);
            write_png(Path::new(file), &screen.frame(&weather, keyframe, keyframe))?;
        }
        ["film", file] => {
            let screen = Screen::new(&weather, body, args.option("level", 1)?, rate, threads);
            film(Path::new(file), hours * 60, |n| {
                screen.frame(&weather, keyframe, keyframe + n)
            })?;
        }
        ["orbit", file] => {
            let ground = ground(&weather, body);
            let level = args.option("level", 0)?;
            let view = Orbit::new(&weather, body, level, threads, ground);
            let file = Path::new(file);
            let mut clouds = [keyframe, keyframe + 1].map(|k| view.clouds(k));
            if file.extension().is_some_and(|e| e == "png") {
                write_png(file, &view.frame([&clouds[0], &clouds[1]], 0.0))?;
            } else {
                // Two frames a keyframe, blended as a sample blends them.
                let frames = args.option("hours", DAY_H as u32)? * 120;
                film(file, frames, |n| {
                    if n > 0 && n % 2 == 0 {
                        clouds.rotate_left(1);
                        clouds[1] = view.clouds(keyframe + n / 2 + 1);
                    }
                    view.frame([&clouds[0], &clouds[1]], (n % 2) as f32 * 0.5)
                })?;
            }
        }
        _ => return Err(USAGE.into()),
    }
    Ok(())
}

fn print_storm(s: &Storm) {
    let [x, y, z] = s.place.map(|c| f64::from(c) / f64::from(1 << 30));
    let speed = s
        .velocity
        .iter()
        .map(|&c| f64::from(c).powi(2))
        .sum::<f64>()
        .sqrt()
        / 100.0;
    println!(
        "{:016x} {:?} born {} life {} min, at {:.1} N {:.1} E, {speed:.1} m/s, radius {:.1} km, strength {}",
        s.id.0,
        s.kind,
        s.born,
        s.life_ticks / 3600,
        z.asin().to_degrees(),
        y.atan2(x).to_degrees(),
        f64::from(s.radius_m) / 1000.0,
        s.strength
    );
}

/// A storm through its life, found at a keyframe at which it lives.
fn passport(weather: &Weather, body: u8, id: StormId, keyframe: u32) -> Result<()> {
    let mut storms = vec![];
    let mut find = |keyframe| {
        weather.storms(body, keyframe, &mut storms);
        storms.iter().find(|s| s.id == id).copied()
    };
    let storm = find(keyframe).ok_or("this storm does not live at the keyframe")?;
    let first = (storm.born.max(0) as u64).div_ceil(KEYFRAME_TICKS) as u32;
    let minutes = storm.life_ticks / KEYFRAME_TICKS as u32;
    for part in 0..=10 {
        let at = first + minutes * part / 10;
        let Some(storm) = find(at) else { continue };
        print_storm(&storm);
        let mut strikes = vec![];
        weather.strikes(id, at, &mut strikes);
        for s in strikes {
            println!(
                "    flash at {} {:?} strength {}",
                s.tick, s.place, s.strength
            );
        }
    }
    Ok(())
}

/// Mean weather by latitude over a time, weighted by the area of the nodes, and the whole body's cover hour by hour.
/// Bad weather is rain from 0.5 mm/h on or a storminess from an eighth on.
fn belts(
    weather: &Weather,
    body: Body,
    from: u32,
    keyframes: u32,
    step: u32,
    level: u8,
    threads: usize,
) {
    const ROWS: usize = 18;
    let mut sums = [[0.0; 9]; ROWS];
    let side = weather.nodes_a_side(body.id) >> level;
    let mut hourly = vec![];
    let mut lives = [0.0; 4];
    let mut storms = vec![];
    let frames: Vec<u32> = (from..from + keyframes).step_by(step as usize).collect();
    for &keyframe in &frames {
        let faces = whole(weather, body, level, keyframe, threads);
        let mut mean = [0.0; 5];
        for (face, nodes) in faces.iter().enumerate() {
            for (at, node) in nodes.iter().enumerate() {
                let (i, j) = (at % (side as usize + 1), at / (side as usize + 1));
                let [u, v] =
                    [i, j].map(|x| (FRAC_PI_4 * (2.0 * x as f64 / f64::from(side) - 1.0)).tan());
                let r = (1.0 + u * u + v * v).sqrt();
                let edge = |x: usize| {
                    if x == 0 || x == side as usize {
                        0.5
                    } else {
                        1.0
                    }
                };
                let area = (1.0 + u * u) * (1.0 + v * v) / r.powi(3) * edge(i) * edge(j);
                let post =
                    PostAddr::new(body.id, face as u8, side.ilog2() as u8, i as u32, j as u32);
                let row =
                    ((post.direction()[2].asin().to_degrees() / 10.0 + 9.0) as usize).min(ROWS - 1);
                let speed = |w: [i16; 3]| {
                    w.iter().map(|&c| f64::from(c).powi(2)).sum::<f64>().sqrt() / 100.0
                };
                let values = [
                    1.0,
                    f64::from(node.cover_low) / 255.0,
                    f64::from(node.cover_high) / 255.0,
                    f64::from(node.rain) * 0.25,
                    f64::from(u8::from(node.rain >= 2 || node.storminess >= 32)),
                    f64::from(u8::from(node.visibility_m() < 1000)),
                    speed(node.wind_low),
                    speed(node.wind_high),
                    f64::from(node.temperature) / 100.0,
                ];
                for (sum, value) in sums[row].iter_mut().zip(values) {
                    *sum += value * area;
                }
                for (sum, value) in mean.iter_mut().zip(values) {
                    *sum += value * area;
                }
            }
        }
        hourly.push(mean.map(|m| m / mean[0]));
        weather.storms(body.id, keyframe, &mut storms);
        for s in &storms {
            let kind = usize::from(s.kind == StormKind::Cell);
            lives[kind] += 1.0;
            lives[kind + 2] += (f64::from(s.radius_m) / (2.0 * f64::from(body.radius_m))).powi(2);
        }
    }
    println!("latitude  low% high% rain mm/d  climate  storm%  <1km%  wind low high  degC");
    for (row, sum) in sums.iter().enumerate().rev() {
        let [area, values @ ..] = sum;
        let [low, high, rain, wet, mist, slow, fast, warm] = values.map(|v| v / area);
        let latitude = row as f64 * 10.0 - 85.0;
        let climate = climate_at(weather, body, latitude);
        println!(
            "{latitude:8.0} {:5.0} {:5.0} {:9.2} {:8.2} {:8.1} {:6.2} {slow:9.1} {fast:4.1} {warm:5.1}",
            low * 100.0,
            high * 100.0,
            rain * 24.0,
            f64::from(climate.rain) / 16.0,
            wet * 100.0,
            mist * 100.0,
        );
    }
    let count = frames.len() as f64;
    let over = |x: usize| {
        let values = hourly.iter().map(|m| m[x]);
        let mean = values.clone().sum::<f64>() / count;
        (
            mean,
            values.clone().fold(f64::MAX, f64::min),
            values.fold(f64::MIN, f64::max),
        )
    };
    println!(
        "low cover {:.3?}\nhigh cover {:.3?}\nrain mm/h {:.3?}\nbad weather {:.3?}",
        over(1),
        over(2),
        over(3),
        over(4)
    );
    println!(
        "live lows {:.1}, {:.1} % of the body; cells {:.0}, {:.1} %",
        lives[0] / count,
        lives[2] / count * 100.0,
        lives[1] / count,
        lives[3] / count * 100.0
    );
}

/// The gates of section 6, on one thread: medians over the batches, over single nodes and over runs of samples.
fn cost(weather: &Weather, body: Body, keyframe: u32) {
    let side = weather.nodes_a_side(body.id);
    let line = side.ilog2() as u8;
    // (a step that touches every face and latitude in turn)
    let place = |n: u32| {
        PostAddr::new(
            body.id,
            (n % 6) as u8,
            line,
            n.wrapping_mul(7919) % side,
            n.wrapping_mul(104_729) % side,
        )
    };
    let report = |what: &str, mut each: Vec<f64>| {
        each.sort_by(f64::total_cmp);
        let at = |share: f64| each[((each.len() - 1) as f64 * share) as usize];
        println!(
            "{what}: median {:.3} us, 5 % {:.3}, 95 % {:.3}, worst {:.3}",
            at(0.5),
            at(0.05),
            at(0.95),
            at(1.0)
        );
    };
    let mut out = vec![];
    for (what, level, size, count) in [
        ("whole body, level 2", 2, side / 4, 24),
        ("window of 256 x 256, level 0", 0, 256, 60),
    ] {
        let each = (0..count).map(|n| {
            let (_, face, _, i, j) = place(n).parts();
            let first = if level == 2 {
                PostAddr::new(body.id, face, line, 0, 0)
            } else {
                PostAddr::new(body.id, face, line, i / 2, j / 2)
            };
            let start = Instant::now();
            weather.nodes(first, [size; 2], level, keyframe + n, &mut out);
            start.elapsed().as_secs_f64() * 1e6 / f64::from(size * size)
        });
        report(&format!("a node of the {what}"), each.collect());
    }
    for level in [0, 2] {
        let each = (0..20_000).map(|n| {
            let start = Instant::now();
            std::hint::black_box(weather.node(place(n), level, keyframe + n % 977));
            start.elapsed().as_secs_f64() * 1e6
        });
        report(&format!("a node alone, level {level}"), each.collect());
    }
    let mut spots = vec![];
    for n in 0..64 {
        let up = place(n * 31).direction();
        let at = up.map(|c| (c * (f64::from(body.radius_m) + 500.0) * 1024.0) as i64);
        let spot = weather.spot(body.id, at);
        spots.push((at, spot, weather.corners(spot.node, keyframe)));
    }
    for with_spot in [false, true] {
        let each = (0..2_000).map(|run| {
            let start = Instant::now();
            for (n, (at, spot, corners)) in spots.iter().enumerate() {
                let spot = if with_spot {
                    weather.spot(body.id, *at)
                } else {
                    *spot
                };
                let tick =
                    u64::from(keyframe) * KEYFRAME_TICKS + (run + n as u64 * 53) % KEYFRAME_TICKS;
                std::hint::black_box(weather.sample(corners, &spot, *at, tick));
            }
            start.elapsed().as_secs_f64() * 1e6 / spots.len() as f64
        });
        report(
            if with_spot {
                "a sample and its spot"
            } else {
                "a sample"
            },
            each.collect(),
        );
    }
}

fn climate_at(weather: &Weather, body: Body, latitude: f64) -> Climate {
    let side = weather.nodes_a_side(body.id);
    let (sin, cos) = latitude.to_radians().sin_cos();
    let (face, i, j) = project([cos * 0.8, cos * 0.6, sin]);
    let line = |x: f64| (x * f64::from(side)).round() as u32;
    weather.climate(PostAddr::new(
        body.id,
        face,
        side.ilog2() as u8,
        line(i),
        line(j),
    ))
}

/// The colour of the ground by whole degrees of latitude from the south pole: ochre where the climate is dry.
fn ground(weather: &Weather, body: Body) -> Vec<[f32; 3]> {
    (0..=180)
        .map(|d| {
            let rain = f32::from(climate_at(weather, body, f64::from(d) - 90.0).rain) / 16.0;
            let dry = ((3.4 - rain) / 3.4).clamp(0.0, 1.0)
                * if (40..=140).contains(&d) { 1.0 } else { 0.0 };
            mix(
                [36.0, 74.0, 124.0],
                [186.0, 142.0, 84.0],
                dry * dry * (3.0 - 2.0 * dry),
            )
        })
        .collect()
}

/// All nodes of a level: six faces, each with both its edges.
fn whole(
    weather: &Weather,
    body: Body,
    level: u8,
    keyframe: u32,
    threads: usize,
) -> Vec<Vec<Node>> {
    let lines = weather.nodes_a_side(body.id);
    let side = (lines >> level) + 1;
    let strips: Vec<(u8, u32, u32)> = (0..6u8)
        .flat_map(|face| {
            (0..side)
                .step_by(32)
                .map(move |j| (face, j, 32.min(side - j)))
        })
        .collect();
    let next = std::sync::atomic::AtomicUsize::new(0);
    let mut parts: Vec<(usize, Vec<Node>)> = thread::scope(|scope| {
        let workers: Vec<_> = (0..threads)
            .map(|_| {
                scope.spawn(|| {
                    let mut done = vec![];
                    loop {
                        let at = next.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                        let Some(&(face, j, rows)) = strips.get(at) else {
                            return done;
                        };
                        let first =
                            PostAddr::new(body.id, face, lines.ilog2() as u8, 0, j << level);
                        let mut out = vec![];
                        weather.nodes(first, [side, rows], level, keyframe, &mut out);
                        done.push((at, out));
                    }
                })
            })
            .collect();
        workers
            .into_iter()
            .flat_map(|w| w.join().unwrap())
            .collect()
    });
    parts.sort_by_key(|(at, _)| *at);
    let mut faces = vec![vec![]; 6];
    for (at, part) in parts {
        faces[usize::from(strips[at].0)].extend(part);
    }
    faces
}

/// The face of a direction and the place on it, 0 to 1.
fn project(d: Vec3) -> (u8, f64, f64) {
    let axis = (0..3)
        .max_by(|&a, &b| d[a].abs().total_cmp(&d[b].abs()))
        .unwrap();
    let share = |v: f64| (v.atan() / FRAC_PI_4 + 1.0) * 0.5;
    (
        2 * axis as u8 + u8::from(d[axis] < 0.0),
        share(d[(axis + 1) % 3] / d[axis].abs()),
        share(d[(axis + 2) % 3] / d[axis]),
    )
}

/// What one pixel of the body shows: four nodes with their weights, and its light and ground.
struct Pixel {
    at: u32,
    face: u8,
    node: u32,
    share: [f32; 2],
    light: f32,
    ground: [f32; 3],
}

struct Screen {
    body: Body,
    level: u8,
    side: usize,
    rate: f64,
    threads: usize,
    pixels: Vec<Pixel>,
    back: Vec<u8>,
}

impl Screen {
    fn new(weather: &Weather, body: Body, level: u8, rate: f64, threads: usize) -> Self {
        let side = (weather.nodes_a_side(body.id) >> level) as usize;
        let ground = ground(weather, body);
        let mut pixels = vec![];
        let mut pixel = |x: usize, y: usize, d: Vec3, light: f64| {
            let (face, i, j) = project(d);
            let line = |v: f64| {
                let v = v.clamp(0.0, 1.0) * side as f64;
                let node = (v as usize).min(side - 1);
                (node, (v - node as f64) as f32)
            };
            let ((i, s), (j, t)) = (line(i), line(j));
            let latitude = d[2].asin().to_degrees() + 90.0;
            let row = (latitude as usize).min(179);
            pixels.push(Pixel {
                at: (y * WIDTH + x) as u32,
                face,
                node: (j * (side + 1) + i) as u32,
                share: [s, t],
                light: light as f32,
                ground: mix(ground[row], ground[row + 1], (latitude - row as f64) as f32),
            });
        };
        // The globe hangs still over 25 degrees north.
        let (radius, middle) = (470.0, [490.0, 540.0]);
        let (up, out) = 25f64.to_radians().sin_cos();
        let (eye, right, top): (Vec3, Vec3, Vec3) =
            ([out, 0.0, up], [0.0, 1.0, 0.0], [-up, 0.0, out]);
        for y in 0..HEIGHT {
            for x in 0..980 {
                let a = (x as f64 + 0.5 - middle[0]) / radius;
                let b = (middle[1] - y as f64 - 0.5) / radius;
                let c2 = 1.0 - a * a - b * b;
                if c2 > 0.0 {
                    let c = c2.sqrt();
                    let d = std::array::from_fn(|k| right[k] * a + top[k] * b + eye[k] * c);
                    pixel(x, y, d, 0.35 + 0.65 * c.powf(0.6));
                }
            }
        }
        let (map_x, map_y, map_w) = (1000, 315, 900);
        for y in 0..map_w / 2 {
            for x in 0..map_w {
                let lon = ((x as f64 + 0.5) / map_w as f64 - 0.5) * TAU;
                let lat = (0.5 - (y as f64 + 0.5) / (map_w / 2) as f64) * PI;
                let d = [lat.cos() * lon.cos(), lat.cos() * lon.sin(), lat.sin()];
                pixel(map_x + x, map_y + y, d, 1.0);
            }
        }
        let mut back = vec![10u8; WIDTH * HEIGHT * 3];
        let key = 315 + 450 + 30;
        text(&mut back, 1000, key, 3, "CLOUD", [235, 240, 245]);
        text(&mut back, 1150, key, 3, "RAIN", RAIN.map(|c| c as u8));
        text(
            &mut back,
            1000,
            key + 40,
            2,
            "BODY 1000 KM  DAY OF 7 H  1 FRAME = 1 MIN",
            [130; 3],
        );
        Self {
            body,
            level,
            side,
            rate,
            threads,
            pixels,
            back,
        }
    }

    fn frame(&self, weather: &Weather, start: u32, keyframe: u32) -> Vec<u8> {
        let faces = whole(weather, self.body, self.level, keyframe, self.threads);
        let mut image = self.back.clone();
        let painted: Vec<[u8; 3]> = thread::scope(|scope| {
            let size = self.pixels.len().div_ceil(self.threads);
            let faces = &faces;
            let workers: Vec<_> = self
                .pixels
                .chunks(size)
                .map(|part| {
                    scope.spawn(move || {
                        part.iter()
                            .map(|p| self.paint(faces, p))
                            .collect::<Vec<_>>()
                    })
                })
                .collect();
            workers
                .into_iter()
                .flat_map(|w| w.join().unwrap())
                .collect()
        });
        for (pixel, rgb) in self.pixels.iter().zip(painted) {
            image[pixel.at as usize * 3..][..3].copy_from_slice(&rgb);
        }
        let hours = f64::from(keyframe - start) / 60.0;
        let (day, hour) = ((hours / DAY_H) as u32 + 1, hours % DAY_H);
        let clock = format!(
            "DAY {day}  {:02}:{:02}",
            hour as u32,
            ((hour % 1.0) * 60.0).round() as u32 % 60
        );
        text(&mut image, 1000, 230, 5, &clock, [235, 240, 245]);
        text(
            &mut image,
            1560,
            230,
            5,
            &format!("STORMS X{}", self.rate),
            [235, 200, 120],
        );
        image
    }

    fn paint(&self, faces: &[Vec<Node>], p: &Pixel) -> [u8; 3] {
        let nodes = &faces[usize::from(p.face)];
        let at = p.node as usize;
        let [s, t] = p.share;
        let corners = [at, at + 1, at + self.side + 1, at + self.side + 2].map(|n| &nodes[n]);
        let weights = [(1.0 - s) * (1.0 - t), s * (1.0 - t), (1.0 - s) * t, s * t];
        let field = |get: fn(&Node) -> u8| -> f32 {
            corners
                .iter()
                .zip(weights)
                .map(|(n, w)| f32::from(get(n)) * w)
                .sum()
        };
        let (low, high) = (
            field(|n| n.cover_low) / 255.0,
            field(|n| n.cover_high) / 255.0,
        );
        let rain = field(|n| n.rain) * 0.25;
        let cloud = mix(p.ground, [226.0, 230.0, 236.0], low * 0.92);
        let cloud = mix(cloud, [250.0, 252.0, 255.0], high * 0.7);
        let wet = 1.0 - (-rain / 5.0).exp();
        mix(cloud, RAIN, wet * 0.9).map(|c| (c * p.light).round() as u8)
    }
}

const RAIN: [f32; 3] = [196.0, 24.0, 128.0];

fn mix(p: [f32; 3], q: [f32; 3], t: f32) -> [f32; 3] {
    std::array::from_fn(|x| p[x] + (q[x] - p[x]) * t)
}

/// 30 frames a second, straight into ffmpeg.
fn film(file: &Path, frames: u32, mut frame: impl FnMut(u32) -> Vec<u8>) -> Result<()> {
    if let Some(folder) = file.parent() {
        fs::create_dir_all(folder)?;
    }
    let size = format!("{WIDTH}x{HEIGHT}");
    let mut ffmpeg = Command::new("ffmpeg")
        .args([
            "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", &size, "-r", "30",
            "-i", "-",
        ])
        .args([
            "-c:v", "libx264", "-preset", "slow", "-crf", "20", "-maxrate", "7000k", "-bufsize",
            "14000k",
        ])
        // (converted and tagged alike: ffmpeg takes the matrix of BT.601 for RGB when nobody says otherwise)
        .args(["-vf", BT709, "-pix_fmt", "yuv420p"])
        .args(["-movflags", "+faststart"])
        .arg(file)
        .stdin(Stdio::piped())
        .spawn()?;
    let mut to = ffmpeg.stdin.take().unwrap();
    for n in 0..frames {
        to.write_all(&frame(n))?;
    }
    drop(to);
    if !ffmpeg.wait()?.success() {
        return Err("ffmpeg failed".into());
    }
    println!(
        "{} {} frames, {} bytes",
        file.display(),
        frames,
        fs::metadata(file)?.len()
    );
    Ok(())
}

fn write_png(file: &Path, rgb: &[u8]) -> Result<()> {
    if let Some(folder) = file.parent() {
        fs::create_dir_all(folder)?;
    }
    let mut encoder = png::Encoder::new(
        BufWriter::new(fs::File::create(file)?),
        WIDTH as u32,
        HEIGHT as u32,
    );
    encoder.set_color(png::ColorType::Rgb);
    encoder.set_depth(png::BitDepth::Eight);
    encoder.write_header()?.write_image_data(rgb)?;
    Ok(())
}

/// Letters of 5 x 7 points, a row in the low five bits, the top row first.
fn glyph(c: char) -> [u8; 7] {
    match c {
        '0' => [14, 17, 19, 21, 25, 17, 14],
        '1' => [4, 12, 4, 4, 4, 4, 14],
        '2' => [14, 17, 1, 2, 4, 8, 31],
        '3' => [31, 2, 4, 2, 1, 17, 14],
        '4' => [2, 6, 10, 18, 31, 2, 2],
        '5' => [31, 16, 30, 1, 1, 17, 14],
        '6' => [6, 8, 16, 30, 17, 17, 14],
        '7' => [31, 1, 2, 4, 8, 8, 8],
        '8' => [14, 17, 17, 14, 17, 17, 14],
        '9' => [14, 17, 17, 15, 1, 2, 12],
        'A' => [14, 17, 17, 31, 17, 17, 17],
        'B' => [30, 17, 17, 30, 17, 17, 30],
        'C' => [14, 17, 16, 16, 16, 17, 14],
        'D' => [30, 17, 17, 17, 17, 17, 30],
        'E' => [31, 16, 16, 30, 16, 16, 31],
        'F' => [31, 16, 16, 30, 16, 16, 16],
        'H' => [17, 17, 17, 31, 17, 17, 17],
        'I' => [14, 4, 4, 4, 4, 4, 14],
        'K' => [17, 18, 20, 24, 20, 18, 17],
        'L' => [16, 16, 16, 16, 16, 16, 31],
        'M' => [17, 27, 21, 21, 17, 17, 17],
        'N' => [17, 25, 21, 19, 17, 17, 17],
        'O' => [14, 17, 17, 17, 17, 17, 14],
        'R' => [30, 17, 17, 30, 20, 18, 17],
        'S' => [15, 16, 16, 14, 1, 1, 30],
        'T' => [31, 4, 4, 4, 4, 4, 4],
        'U' => [17, 17, 17, 17, 17, 17, 14],
        'X' => [17, 17, 10, 4, 10, 17, 17],
        'Y' => [17, 17, 10, 4, 4, 4, 4],
        '.' => [0, 0, 0, 0, 0, 12, 12],
        ':' => [0, 12, 12, 0, 12, 12, 0],
        '=' => [0, 0, 31, 0, 31, 0, 0],
        _ => [0; 7],
    }
}

fn text(image: &mut [u8], x: usize, y: usize, size: usize, words: &str, rgb: [u8; 3]) {
    for (n, c) in words.chars().enumerate() {
        for (row, bits) in glyph(c).into_iter().enumerate() {
            for column in (0..5).filter(|c| bits >> (4 - c) & 1 == 1) {
                for dy in 0..size {
                    for dx in 0..size {
                        let at = (y + row * size + dy) * WIDTH + x + (n * 6 + column) * size + dx;
                        image[at * 3..][..3].copy_from_slice(&rgb);
                    }
                }
            }
        }
    }
}
