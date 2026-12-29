//! PNG previews of the model face, a mountain range and the whole body.
use std::{env, error::Error, fs, io::BufWriter, path::Path};
use uc_planet::{Body, Planet, PostAddr};

const BODY: Body = Body {
    id: 1,
    radius_m: 1_000_000,
    sea_mm: 0,
    relief_q16: 65536,
};
type Vec3 = [f64; 3];

struct Crop {
    name: &'static str,
    side: usize,
    stride: u32,
    centre: [u32; 2],
    detail: u8,
}

fn main() -> Result<(), Box<dyn Error>> {
    let [dir] = &env::args_os().skip(1).collect::<Vec<_>>()[..] else {
        return Err("usage: view <dir>".into());
    };
    let dir = Path::new(dir);
    fs::create_dir_all(dir)?;
    let planet = Planet::new(1, BODY)?;
    let centre = 1 << (planet.k() - 1);
    for crop in [
        Crop {
            name: "orbit",
            side: 1025,
            stride: 2048,
            centre: [centre; 2],
            detail: 10,
        },
        Crop {
            name: "20km",
            side: 769,
            stride: 32,
            centre: [241664, 1679360],
            detail: 16,
        },
        Crop {
            name: "2km",
            side: 769,
            stride: 4,
            centre: [243776, 1685248],
            detail: 19,
        },
        Crop {
            name: "60km",
            side: 769,
            stride: 112,
            centre: [263168, 1708032],
            detail: 14,
        },
    ] {
        face_view(dir, &planet, crop)?;
    }
    ball_view(dir, &planet)
}

fn face_view(dir: &Path, planet: &Planet, crop: Crop) -> Result<(), Box<dyn Error>> {
    let Crop {
        name,
        side,
        stride,
        centre: [ci, cj],
        detail,
    } = crop;
    let half = (side / 2) as u32 * stride;
    let addr = |i, j| PostAddr::new(BODY.id, 0, planet.k(), i, j);
    let mut heights = Vec::with_capacity(side * side);
    for j in 0..side as u32 {
        for i in 0..side as u32 {
            heights.push(
                planet
                    .post(addr(ci - half + i * stride, cj - half + j * stride), detail)
                    .height_mm,
            );
        }
    }
    let h = |i: usize, j: usize| heights[j * side + i];
    let ground = |i, j| f64::from(h(i, j).max(BODY.sea_mm)) * 0.001;
    let spacing = |p: PostAddr, q: PostAddr| {
        length(sub(p.direction(), q.direction())) * f64::from(BODY.radius_m)
    };
    let dx = spacing(addr(ci, cj), addr(ci + stride, cj));
    let dy = spacing(addr(ci, cj), addr(ci, cj + stride));
    let sun = unit([-1.0, -1.0, 1.414]);
    let mut rgb = Vec::with_capacity(side * side * 3);
    for j in (0..side).rev() {
        for i in 0..side {
            let a = metres_above_sea(h(i, j));
            let i0 = i.saturating_sub(1);
            let i1 = (i + 1).min(side - 1);
            let j0 = j.saturating_sub(1);
            let j1 = (j + 1).min(side - 1);
            let rise_x = (ground(i1, j) - ground(i0, j)) / (dx * (i1 - i0) as f64);
            let rise_y = (ground(i, j1) - ground(i, j0)) / (dy * (j1 - j0) as f64);
            let normal = unit([-rise_x, -rise_y, 1.0]);
            let light = if a < 0.0 {
                1.0
            } else {
                0.25 + dot(normal, sun).max(0.0)
            };
            rgb.extend(paint(a, normal[2], light));
        }
    }
    let lo = heights.iter().min().unwrap();
    let hi = heights.iter().max().unwrap();
    let land = heights
        .iter()
        .filter(|&&height| height >= BODY.sea_mm)
        .count();
    write_png(dir, name, side, &rgb)?;
    println!("{name}.png low_mm={lo} high_mm={hi} land_posts={land}");
    Ok(())
}

#[derive(Clone, Copy)]
struct Point {
    radial: Vec3,
    height: i32,
}

impl Point {
    fn surface(self) -> Vec3 {
        scale(
            self.radial,
            1.0 + f64::from(self.height.max(BODY.sea_mm)) / (1000.0 * f64::from(BODY.radius_m)),
        )
    }
}

fn ball_view(dir: &Path, planet: &Planet) -> Result<(), Box<dyn Error>> {
    let side = 1500usize;
    let radius_px = 0.47 * side as f64;
    let eye = unit([1.0, -0.5, 0.42]);
    let right = unit(cross([0.0, 0.0, 1.0], eye));
    let up = cross(eye, right);
    let sun = unit(add(
        add(scale(right, -0.92), scale(up, 0.32)),
        scale(eye, 0.25),
    ));
    let mut points = Vec::with_capacity(side * side);
    for j in 0..side {
        for i in 0..side {
            let x = (i as f64 + 0.5 - side as f64 / 2.0) / radius_px;
            let y = (side as f64 / 2.0 - j as f64 - 0.5) / radius_px;
            let z2 = 1.0 - (x * x + y * y);
            points.push((z2 >= 0.0).then(|| {
                let radial = add(add(scale(right, x), scale(up, y)), scale(eye, z2.sqrt()));
                let height = planet.post(project(radial, planet.k()), 10).height_mm;
                Point { radial, height }
            }));
        }
    }
    let mut rgb = Vec::with_capacity(side * side * 3);
    for (p, point) in points.iter().enumerate() {
        let Some(point) = point else {
            rgb.extend([0, 0, 0]);
            continue;
        };
        let a = metres_above_sea(point.height);
        // The disk has a black margin, so only points with four in-image neighbours reach here.
        let normal = match (
            points[p - 1],
            points[p + 1],
            points[p - side],
            points[p + side],
        ) {
            (Some(l), Some(r), Some(u), Some(d)) if a >= 0.0 => {
                let relief = unit(cross(
                    sub(r.surface(), l.surface()),
                    sub(u.surface(), d.surface()),
                ));
                // A screen pixel covers increasing ground towards the limb.
                let t = ((dot(point.radial, eye) - 0.08) / 0.22).clamp(0.0, 1.0);
                let w = t * t * (3.0 - 2.0 * t);
                unit(add(scale(point.radial, 1.0 - w), scale(relief, w)))
            }
            _ => point.radial,
        };
        let horizon = (dot(point.radial, sun) * 32.0).clamp(0.0, 1.0);
        let light = 0.018 + horizon * (0.12 + 0.92 * dot(normal, sun).max(0.0));
        rgb.extend(paint(a, dot(normal, point.radial), light));
    }
    write_png(dir, "ball", side, &rgb)?;
    println!("ball.png {side} x {side}");
    Ok(())
}

fn project(d: Vec3, k: u8) -> PostAddr {
    use std::f64::consts::FRAC_PI_4;
    let axis = (0..3)
        .max_by(|&a, &b| d[a].abs().total_cmp(&d[b].abs()))
        .unwrap();
    let sign = d[axis].signum();
    let face = 2 * axis as u8 + u8::from(sign < 0.0);
    let n = f64::from(1u32 << k);
    let index = |v: f64| ((v.atan() / FRAC_PI_4 + 1.0) * (n * 0.5)).round() as u32;
    let i = index(d[(axis + 1) % 3] / d[axis].abs());
    let j = index(d[(axis + 2) % 3] / d[axis]);
    PostAddr::new(BODY.id, face, k, i, j)
}

fn metres_above_sea(h: i32) -> f64 {
    (f64::from(h) - f64::from(BODY.sea_mm)) * 0.001
}

fn paint(a: f64, cos_slope: f64, light: f64) -> [u8; 3] {
    const LAND: [(f64, Vec3); 6] = [
        (0.0, [86.0, 122.0, 70.0]),
        (300.0, [120.0, 140.0, 80.0]),
        (900.0, [150.0, 140.0, 100.0]),
        (1800.0, [128.0, 116.0, 104.0]),
        (2900.0, [150.0, 140.0, 132.0]),
        (3300.0, [240.0, 240.0, 245.0]),
    ];
    let blend = |p, q, t: f64| add(scale(p, 1.0 - t), scale(q, t));
    let colour = if a < 0.0 {
        let t = (1.0 - (-a / 3000.0).min(1.0)).powi(2);
        blend([10.0, 30.0, 70.0], [60.0, 120.0, 170.0], t)
    } else {
        let mut colour = LAND[LAND.len() - 1].1;
        for window in LAND.windows(2) {
            let [(lo, low), (hi, high)] = [window[0], window[1]];
            if a <= hi {
                colour = blend(low, high, (a - lo) / (hi - lo));
                break;
            }
        }
        let degrees = cos_slope.clamp(-1.0, 1.0).acos().to_degrees();
        let rock = ((degrees - 22.0) / 14.0).clamp(0.0, 1.0);
        let sand = (1.0 - a / 6.0).max(0.0);
        blend(
            blend(colour, [112.0, 106.0, 100.0], rock),
            [214.0, 200.0, 160.0],
            sand,
        )
    };
    colour.map(|c| (c * light).round().clamp(0.0, 255.0) as u8)
}

fn write_png(dir: &Path, name: &str, side: usize, rgb: &[u8]) -> Result<(), Box<dyn Error>> {
    let mut encoder = png::Encoder::new(
        BufWriter::new(fs::File::create(dir.join(format!("{name}.png")))?),
        side as u32,
        side as u32,
    );
    encoder.set_color(png::ColorType::Rgb);
    encoder.set_depth(png::BitDepth::Eight);
    encoder.write_header()?.write_image_data(rgb)?;
    Ok(())
}

fn add(p: Vec3, q: Vec3) -> Vec3 {
    std::array::from_fn(|i| p[i] + q[i])
}

fn sub(p: Vec3, q: Vec3) -> Vec3 {
    std::array::from_fn(|i| p[i] - q[i])
}

fn scale(p: Vec3, s: f64) -> Vec3 {
    p.map(|x| x * s)
}

fn dot(p: Vec3, q: Vec3) -> f64 {
    (0..3).map(|i| p[i] * q[i]).sum()
}

fn cross(p: Vec3, q: Vec3) -> Vec3 {
    [
        p[1] * q[2] - p[2] * q[1],
        p[2] * q[0] - p[0] * q[2],
        p[0] * q[1] - p[1] * q[0],
    ]
}

fn length(p: Vec3) -> f64 {
    dot(p, p).sqrt()
}

fn unit(p: Vec3) -> Vec3 {
    scale(p, 1.0 / length(p))
}
