//! Q22 gradient noise on an independently shifted lattice per octave.
use crate::hash::mix;

pub(crate) const ONE: i64 = 1 << 22;
const MASK: i64 = (1 << 21) - 1;
const GRAD: [[i8; 3]; 16] = [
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
    fraction_shift: u32,
    offsets: [i64; 3],
}

impl Noise {
    pub(crate) fn new(stream: u64, m: u32) -> Self {
        debug_assert!((1..64).contains(&m));
        let mask = (1u64 << m) - 1;
        let offsets =
            std::array::from_fn(|x| (mix(stream.wrapping_add(x as u64 + 1)) & mask) as i64);
        Self {
            stream,
            m,
            fraction_shift: 64 - m,
            offsets,
        }
    }

    pub(crate) fn sample(&self, p: [i64; 3]) -> i64 {
        self.sample_with_shift(p, self.m, self.fraction_shift)
    }

    #[inline]
    pub(crate) fn sample_at<const M: u32>(&self, p: [i64; 3]) -> i64 {
        debug_assert_eq!(self.m, M);
        self.sample_with_shift(p, M, 64 - M)
    }

    #[inline(always)]
    fn sample_with_shift(&self, p: [i64; 3], m: u32, fraction_shift: u32) -> i64 {
        let [x, y, z] = std::array::from_fn(|axis| p[axis] + self.offsets[axis]);
        let [cx, cy, cz] = [x >> m, y >> m, z >> m];
        // Move the low m bits to the top, then take the 22 most significant.
        let [tx, ty, tz] = [x, y, z].map(|v| (((v as u64) << fraction_shift) >> 42) as i64);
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
                i64::from(
                    i32::from(gx) * dx as i32
                        + i32::from(gy) * dy as i32
                        + i32::from(gz) * dz as i32,
                )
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

/// Three Q15 displacements share the hashes of one body-frame lattice.
#[inline]
pub(crate) fn vector<const M: u32>(seed: u64, p: [i64; 3]) -> [i64; 3] {
    let c = p.map(|x| (x >> M) as u64);
    let [u, v, w] = p.map(lattice_fade::<M>);
    let hash = |x: u64, y: u64, z: u64| {
        mix(seed ^ ((x & MASK as u64) | ((y & MASK as u64) << 21) | ((z & MASK as u64) << 42)))
    };
    let [x, y, z] = c;
    let x1 = x.wrapping_add(1);
    let y1 = y.wrapping_add(1);
    let z1 = z.wrapping_add(1);
    let row = |y, z| [hash(x, y, z), hash(x1, y, z)];
    let [a, b] = [row(y, z), row(y1, z)];
    let [c, d] = [row(y, z1), row(y1, z1)];
    let mix = |x, y, t| x + ((y - x) * t >> 16);
    std::array::from_fn(|i| {
        let at = |r: [u64; 2]| {
            let byte = |s: u64| i64::from((s >> (i * 8)) as i8) << 8;
            mix(byte(r[0]), byte(r[1]), u)
        };
        mix(mix(at(a), at(b), v), mix(at(c), at(d), v), w)
    })
}

fn lattice_fade<const M: u32>(x: i64) -> i64 {
    const Q: i64 = 65536;
    let t = (x >> (M - 16)) & (Q - 1);
    let t2 = t * t >> 16;
    let t3 = t2 * t >> 16;
    t3 * (10 * Q - 15 * t + 6 * t2) >> 16
}

#[inline]
pub(crate) fn smooth16(x: i64, lo: i64, hi: i64) -> i64 {
    if x <= lo {
        return 0;
    }
    if x >= hi {
        return 65536;
    }
    let t = (x - lo) * 65536 / (hi - lo);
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
    }
}
