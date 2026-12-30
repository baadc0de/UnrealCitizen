//! Views from above without air: the ball, a face, and crops. The sun of a map stands in the upper left, 45 degrees
//! high; two by two samples a pixel.
use crate::{
    field::{Field, Reader},
    maths::{
        N, RADIUS, V3, add, compass, cross, dot, from_face, length, parallel, scale, sub, unit,
    },
    paint::{land, water},
};

/// Averages 2 x 2 samples a pixel. `sample` takes a place in the picture in pixels.
fn render<'a>(
    field: &Field<'a>,
    side: usize,
    threads: usize,
    sample: impl Fn(&mut Reader<'_, 'a>, f64, f64) -> V3 + Sync,
) -> Vec<V3> {
    let rows = parallel(
        side,
        threads,
        || Reader::new(field),
        |reader, y| {
            (0..side)
                .map(|x| {
                    let mut sum = [0.0; 3];
                    for (dx, dy) in [(0.25, 0.25), (0.75, 0.25), (0.25, 0.75), (0.75, 0.75)] {
                        sum = add(sum, sample(reader, x as f64 + dx, y as f64 + dy));
                    }
                    scale(sum, 0.25)
                })
                .collect::<Vec<_>>()
        },
    );
    rows.concat()
}

/// One sample of a map: `x` points right and `y` up in the picture, on the ground at `up`.
fn map_colour(reader: &mut Reader, up: V3, [x, y]: [V3; 2], spacing: f64) -> V3 {
    let surface = reader.surface(up, spacing);
    if surface.wet() {
        return water(surface.top - surface.ground);
    }
    let [sx, sy] = reader.slopes(up, [x, y], spacing);
    let normal = unit([-sx, -sy, 1.0]);
    let light = 0.35 + 0.88 * dot(normal, unit([-1.0, 1.0, 1.414])).max(0.0);
    scale(land(surface.ground, sx.hypot(sy)), light)
}

/// `metres` across, north up.
pub fn crop(field: &Field, centre: V3, metres: f64, side: usize, threads: usize) -> Vec<V3> {
    let (east, north) = compass(centre);
    let pixel = metres / side as f64;
    render(field, side, threads, |reader, px, py| {
        let x = (px - side as f64 / 2.0) * pixel / RADIUS;
        let y = (side as f64 / 2.0 - py) * pixel / RADIUS;
        let up = unit(add(centre, add(scale(east, x), scale(north, y))));
        map_colour(reader, up, [east, north], 0.5 * pixel)
    })
}

/// A whole face, i to the right and j upwards.
pub fn face(field: &Field, face: u8, side: usize, threads: usize) -> Vec<V3> {
    let pixel = N / side as f64;
    render(field, side, threads, |reader, px, py| {
        let (x, y) = (px * pixel, N - py * pixel);
        let up = from_face(face, x, y);
        let along = sub(
            from_face(face, (x + pixel).min(N), y),
            from_face(face, x - pixel, y),
        );
        let right = unit(sub(along, scale(up, dot(along, up))));
        let metres = 0.25 * length(along) * RADIUS;
        map_colour(reader, up, [right, cross(up, right)], metres)
    })
}

/// The planet from far away, the sun at its left, as the first picture shows it.
pub fn ball(field: &Field, side: usize, threads: usize) -> Vec<V3> {
    let radius_px = 0.47 * side as f64;
    let eye = unit([1.0, -0.5, 0.42]);
    let right = unit(cross([0.0, 0.0, 1.0], eye));
    let up = cross(eye, right);
    let sun = unit(add(
        add(scale(right, -0.92), scale(up, 0.32)),
        scale(eye, 0.25),
    ));
    let pixel = RADIUS / radius_px;
    render(field, side, threads, |reader, px, py| {
        let x = (px - side as f64 / 2.0) / radius_px;
        let y = (side as f64 / 2.0 - py) / radius_px;
        let z2 = 1.0 - x * x - y * y;
        if z2 <= 0.0 {
            return [0.0; 3];
        }
        let radial = unit(add(
            add(scale(right, x), scale(up, y)),
            scale(eye, z2.sqrt()),
        ));
        let day = (dot(radial, sun) * 32.0).clamp(0.0, 1.0);
        let spacing = 0.5 * pixel / z2.sqrt().max(0.08);
        let surface = reader.surface(radial, spacing);
        let (colour, normal) = if surface.wet() {
            (water(surface.top - surface.ground), radial)
        } else {
            let (east, north) = compass(radial);
            let [se, sn] = reader.slopes(radial, [east, north], spacing);
            let tilt = add(scale(east, -se), scale(north, -sn));
            (land(surface.ground, se.hypot(sn)), unit(add(radial, tilt)))
        };
        scale(
            colour,
            0.018 + day * (0.12 + 1.18 * dot(normal, sun).max(0.0)),
        )
    })
}
