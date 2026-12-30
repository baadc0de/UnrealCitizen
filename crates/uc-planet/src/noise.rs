//! Q22 gradient noise on an independently shifted lattice per octave.
use crate::hash::mix;

pub(crate) const ONE: i64 = 1 << 22;
const MASK: i64 = (1 << 21) - 1;
const GRAD: [[i64; 3]; 16] = [
    [1, 1, 0],
    [-1, 1, 0],
    [1, -1, 0],
    [-1, -1, 0],
    [1, 0, 1],
    [-1, 0, 1],
    [1, 0, -1],
    [-1, 0, -1],
    [0, 1, 1],
    [0, -1, 1],
    [0, 1, -1],
    [0, -1, -1],
    [1, 1, 0],
    [0, -1, 1],
    [-1, 1, 0],
    [0, -1, -1],
];

pub(crate) struct Noise {
    stream: u64,
    m: u32,
    offsets: [i64; 3],
}

impl Noise {
    pub(crate) fn new(stream: u64, m: u32) -> Self {
        let mask = (1u64 << m) - 1;
        let offsets =
            std::array::from_fn(|x| (mix(stream.wrapping_add(x as u64 + 1)) & mask) as i64);
        Self { stream, m, offsets }
    }

    pub(crate) fn sample(&self, p: [i64; 3]) -> i64 {
        let m = self.m;
        let [x, y, z] = std::array::from_fn(|axis| p[axis] + self.offsets[axis]);
        let [cx, cy, cz] = [x >> m, y >> m, z >> m];
        let mask = (1 << m) - 1;
        let fractions = [x & mask, y & mask, z & mask];
        let [tx, ty, tz] = if m <= 22 {
            fractions.map(|f| f << (22 - m))
        } else {
            fractions.map(|f| f >> (m - 22))
        };
        let [wx, wy, wz] = [tx, ty, tz].map(|t| (((t * t) >> 14) * (3 * ONE - 2 * t)) >> 30);
        let x0 = (cx & MASK) as u64;
        let x1 = ((cx + 1) & MASK) as u64;
        let y0 = ((cy & MASK) as u64) << 21;
        let y1 = (((cy + 1) & MASK) as u64) << 21;
        let z0 = ((cz & MASK) as u64) << 42;
        let z1 = (((cz + 1) & MASK) as u64) << 42;
        let along_x = |yz, dy, dz| {
            let dot = |key, dx| {
                let [gx, gy, gz] = GRAD[(mix(self.stream ^ key) >> 60) as usize];
                gx * dx + gy * dy + gz * dz
            };
            lerp(dot(x0 | yz, tx), dot(x1 | yz, tx - ONE), wx)
        };
        let low = lerp(along_x(y0 | z0, ty, tz), along_x(y1 | z0, ty - ONE, tz), wy);
        let high = lerp(
            along_x(y0 | z1, ty, tz - ONE),
            along_x(y1 | z1, ty - ONE, tz - ONE),
            wy,
        );
        lerp(low, high, wz).clamp(-ONE, ONE)
    }
}

fn lerp(p: i64, q: i64, w: i64) -> i64 {
    p + (((q - p) * w) >> 22)
}

pub(crate) fn ridged(n: i64) -> i64 {
    let mut a = n.abs();
    if a < ONE >> 4 {
        a = ((n * n) >> 19) + (ONE >> 5);
    }
    let s = ONE - a;
    2 * ((s * s) >> 22) - ONE
}

pub(crate) fn smooth16(x: i64, lo: i64, hi: i64) -> i64 {
    let t = ((x - lo) * 65536).div_euclid(hi - lo).clamp(0, 65536);
    (t * t * (3 * 65536 - 2 * t)) >> 32
}

#[cfg(test)]
mod tests {
    //! Noise and stream vectors from the independent model.
    use super::*;
    use crate::{hash::stream, tests::P0};

    #[test]
    fn vectors() {
        assert_eq!(mix(1), 0x5692_161d_100b_05e5);
        assert_eq!(stream(0x0000_0001_0000_2000, 1, 112), 0x4275_b5a3_76c5_4947);
        assert_eq!(
            [112, 122, 229, 500].map(|salt| stream(1, 1, salt)),
            [
                0xc847_8885_acac_fda2,
                0xbc4b_144d_8115_fc52,
                0xed74_e534_e142_e070,
                0x8a81_bbcf_45c0_2ff3
            ],
        );
        assert_eq!(
            Noise::new(stream(1, 1, 112), 12).offsets,
            [1699, 2952, 2686]
        );
        assert_eq!(
            [12, 22, 29].map(|m| Noise::new(stream(1, 1, 100 + m), m).sample(P0)),
            [385452, -762562, 1189634],
        );
        assert_eq!(
            [0, 100000, -2000000, ONE].map(ridged),
            [3678208, 3604472, -1898348, -4194304]
        );
    }
}
