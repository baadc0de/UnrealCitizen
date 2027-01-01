//! Catchments and slope position on the fitted heightfield.

use crate::integer::{ONE, lerp, mul, ramp, round};

const NEIGHBOURS: [[i32; 2]; 8] = [
    [-1, -1],
    [0, -1],
    [1, -1],
    [-1, 0],
    [1, 0],
    [-1, 1],
    [0, 1],
    [1, 1],
];
pub(crate) const STEP: i32 = 16_000;

#[derive(Clone, Copy, Default)]
pub(crate) struct Shape {
    pub wet: i64,
    pub crest: i64,
    pub talus: i64,
}

pub(crate) struct LandShape {
    half: i32,
    side: usize,
    fields: Vec<[u8; 3]>,
}

impl LandShape {
    pub fn new<E>(half: i32, height: impl Fn([i32; 2]) -> i32, mut check: impl FnMut() -> Result<(), E>) -> Result<Self, E> {
        let side = (2 * half / STEP + 1) as usize;
        let mut z = Vec::with_capacity(side * side);
        for i in 0..side * side {
            if i % side == 0 { check()?; }
            let [x, y] = [i % side, i / side].map(|v| v as i32 * STEP - half);
            z.push(height([x, y]));
        }
        let route = downhill(&z, side);
        let area = catchment(&z, &route);
        let mut fields = Vec::with_capacity(z.len());
        for i in 0..z.len() {
            if i % side == 0 { check()?; }
            let [x, y] = [(i % side) as i32, (i / side) as i32];
            let at = |dx, dy| {
                let [a, b] = [x + dx, y + dy].map(|p: i32| p.clamp(0, side as i32 - 1) as usize);
                i64::from(z[b * side + a])
            };
            let here = i64::from(z[i]);
            let around = NEIGHBOURS.map(|[dx, dy]| at(dx * 4, dy * 4));
            let relative = here - around.iter().sum::<i64>() / 8;
            let upslope = NEIGHBOURS
                .into_iter()
                .map(|[dx, dy]| at(dx, dy) - here)
                .max()
                .unwrap();
            let crest = mul(
                ramp(1_500, 15_000, relative),
                ramp(18, 1, i64::from(area[i])),
            );
            let runon = ramp(3, 70, i64::from(area[i]));
            let hollow = ramp(0, 20_000, -relative);
            let wet = (runon + mul(480_000, hollow)).min(ONE);
            let talus = mul(ramp(3_200, 10_000, upslope), ONE - wet);
            fields.push([wet, crest, talus].map(|v| round(v * 255, ONE) as u8));
        }
        Ok(Self { half, side, fields })
    }

    pub fn sample(&self, point: [i32; 2]) -> Shape {
        let [x, y] = point.map(|p| (p + self.half).clamp(0, 2 * self.half - 1));
        let [ix, iy] = [x, y].map(|p| (p / STEP) as usize);
        let [u, v] = [x, y].map(|p| i64::from(p % STEP) * ONE / i64::from(STEP));
        let a = iy * self.side + ix;
        let b = a + self.side;
        let [wet, crest, talus] = std::array::from_fn(|i| {
            let row = |j: usize| {
                lerp(
                    i64::from(self.fields[j][i]) * ONE,
                    i64::from(self.fields[j + 1][i]) * ONE,
                    u,
                )
            };
            lerp(row(a), row(b), v) / 255
        });
        Shape { wet, crest, talus }
    }
}

// Every step falls strictly in integer height, so flats and closed hollows retain their water.
fn downhill(z: &[i32], n: usize) -> Vec<usize> {
    let mut route: Vec<_> = (0..z.len()).collect();
    for y in 1..n - 1 {
        for x in 1..n - 1 {
            let i = y * n + x;
            let mut best = 0;
            for [dx, dy] in NEIGHBOURS {
                let next = (y as i32 + dy) as usize * n + (x as i32 + dx) as usize;
                let fall = (i64::from(z[i]) - i64::from(z[next]))
                    * if dx == 0 || dy == 0 { 1_414 } else { 1_000 };
                if fall > best {
                    best = fall;
                    route[i] = next;
                }
            }
        }
    }
    route
}

fn catchment(z: &[i32], route: &[usize]) -> Vec<u32> {
    let mut order: Vec<_> = (0..z.len()).collect();
    order.sort_unstable_by_key(|&i| std::cmp::Reverse(z[i]));
    let mut area = vec![1; z.len()];
    for i in order {
        if route[i] != i {
            area[route[i]] += area[i];
        }
    }
    area
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn drains_end_at_the_edge_or_in_a_hollow() {
        let n = 9usize;
        let height: Vec<_> = (0..n * n)
            .map(|i| {
                let (x, y) = (i % n, i / n);
                if x < 4 {
                    (x + y) as i32
                } else {
                    8 + x.abs_diff(6) as i32 + y.abs_diff(4) as i32
                }
            })
            .collect();
        let route = downhill(&height, n);
        let area = catchment(&height, &route);
        let mut exits = 0;
        for (i, &next) in route.iter().enumerate() {
            if next != i {
                assert!(height[next] < height[i]);
                continue;
            }
            if i == 4 * n + 6 {
                assert!(area[i] > 1);
            } else {
                assert!(i / n == 0 || i / n == n - 1 || i % n == 0 || i % n == n - 1);
            }
            exits += area[i];
        }
        assert_eq!(exits as usize, n * n);
    }
}
