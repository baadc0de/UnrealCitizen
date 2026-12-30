//! Integer angles and the rotation used by both the instance and its contact.

use anyhow::{Context, Result};
use uc_pack::Point;

use crate::integer::round;

const Q: i64 = 1 << 30;
// atan(2^-i), in microdegrees. The CORDIC gain is removed by its starting X.
const ATAN: [i64; 27] = [
    45_000_000, 26_565_051, 14_036_243, 7_125_016, 3_576_334, 1_789_911, 895_174, 447_614, 223_811,
    111_906, 55_953, 27_976, 13_988, 6_994, 3_497, 1_749, 874, 437, 219, 109, 55, 27, 14, 7, 3, 2,
    1,
];

fn sin_cos(angle_udeg: i64) -> [i64; 2] {
    let theta = (angle_udeg + 180_000_000).rem_euclid(360_000_000) - 180_000_000;
    if theta == 0 {
        return [0, Q];
    }
    let (mut a, sign) = match theta {
        a if a > 90_000_000 => (a - 180_000_000, -1),
        a if a < -90_000_000 => (a + 180_000_000, -1),
        a => (a, 1),
    };
    let [mut x, mut y] = [652_032_874_i64, 0];
    for (i, &delta) in ATAN.iter().enumerate() {
        let d = if a < 0 { -1 } else { 1 };
        (x, y) = (x - d * (y >> i), y + d * (x >> i));
        a -= d * delta;
    }
    [y * sign, x * sign]
}

pub fn slope_mdeg(run_rise: [i64; 2]) -> i64 {
    let [dx, dy] = run_rise;
    let length = (dx * dx + dy * dy).isqrt();
    if length == 0 {
        return 0;
    }
    let (mut x, mut y, mut angle) = (crate::integer::ONE << 10, length << 10, 0);
    for (i, &delta) in ATAN.iter().enumerate() {
        let d = y.signum();
        (x, y) = (x + d * (y >> i), y - d * (x >> i));
        angle += d * delta;
    }
    round(angle, 1_000)
}

fn product([x, y, z, w]: [i64; 4], [a, b, c, d]: [i64; 4]) -> [i64; 4] {
    [
        w * a + x * d + y * c - z * b,
        w * b - x * c + y * d + z * a,
        w * c + x * b - y * a + z * d,
        w * d - x * a - y * b - z * c,
    ]
    .map(|v| round(v, Q))
}

/// Compose turns about X, Y, then Z and apply the surface tilt.
pub fn quaternion(turns_mdeg: [i64; 3], gradient_ppm: [i64; 2], tilt_mdeg: i64) -> [i16; 4] {
    let [[sx, cx], [sy, cy], [sz, cz]] = turns_mdeg.map(|mdeg| sin_cos(mdeg * 500));
    let base = product([0, 0, sz, cz], product([0, sy, 0, cy], [sx, 0, 0, cx]));
    let mut q = if tilt_mdeg == 0 {
        base
    } else {
        let [dx, dy] = gradient_ppm;
        let len = (dx * dx + dy * dy).isqrt();
        let [s, c] = sin_cos(tilt_mdeg * 500);
        product([round(s * dy, len), round(-s * dx, len), 0, c], base)
    };
    if q[3] < 0 {
        q = q.map(|v| -v);
    }
    q.map(|v| round(v * 32_767, Q).clamp(-32_767, 32_767) as i16)
}

pub struct Rotation {
    matrix: [[i64; 3]; 3],
    squared: i64,
}

impl Rotation {
    pub fn from_quaternion(q: [i16; 4]) -> Self {
        let [x, y, z, w] = q.map(i64::from);
        let squared = x * x + y * y + z * z + w * w;
        let matrix = [
            [
                squared - 2 * (y * y + z * z),
                2 * (x * y - z * w),
                2 * (x * z + y * w),
            ],
            [
                2 * (x * y + z * w),
                squared - 2 * (x * x + z * z),
                2 * (y * z - x * w),
            ],
            [
                2 * (x * z - y * w),
                2 * (y * z + x * w),
                squared - 2 * (x * x + y * y),
            ],
        ];
        Self { matrix, squared }
    }

    pub fn place(&self, point: Point, scale: u16, origin: Point) -> Result<Point> {
        let divisor = i128::from(self.squared) * 10_000;
        let mut world = origin;
        for (axis, row) in self.matrix.iter().enumerate() {
            let dot = row
                .iter()
                .zip(point)
                .map(|(&m, p)| i128::from(m) * i128::from(p))
                .sum::<i128>();
            let num = i128::from(origin[axis]) * divisor + dot * i128::from(scale);
            let mm = (num + num.signum() * (divisor / 2)) / divisor;
            world[axis] = i32::try_from(mm).context("contact point outside i32 mm")?;
        }
        Ok(world)
    }
}
