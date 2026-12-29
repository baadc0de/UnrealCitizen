//! Continental causes, warped ridges and the omitted-octave bound.
use crate::{
    Body,
    hash::stream,
    noise::{Noise, ONE, ridged, smooth16},
};

const FINE: u8 = 12;
const COARSE: u8 = 22;
const G: [i64; 11] = [65536, 24576, 9216, 3456, 1296, 486, 182, 68, 25, 9, 3];

pub(crate) struct Generator {
    continental: Vec<Noise>,
    ranges: Vec<Noise>,
    hills: Vec<Noise>,
    warp: [Noise; 3],
    relief: [Noise; G.len()],
    cont: i64,
    hill: i64,
    lift: i64,
    massif: i64,
    amp0: i64,
    amph: i64,
    amp1: i64,
}

impl Generator {
    pub(crate) fn new(seed: u64, body: Body) -> Self {
        let m = (body.radius_m * 1024).ilog2();
        let noise = |salt, octave| Noise::new(stream(seed, body.id, salt), octave);
        let octaves = |salt, top| (23..=top).rev().map(|m| noise(salt + m, m)).collect();
        let scale = |mm| (mm * i64::from(body.relief_q16)) >> 16;
        Self {
            continental: octaves(200, m),
            ranges: octaves(300, m.min(27)),
            hills: octaves(400, m.min(25)),
            warp: std::array::from_fn(|x| noise(500 + x as u32, u32::from(COARSE))),
            relief: std::array::from_fn(|idx| {
                let m = u32::from(COARSE) - idx as u32;
                noise(100 + m, m)
            }),
            cont: scale(2_500_000),
            hill: scale(180_000),
            lift: scale(900_000),
            massif: scale(600_000),
            amp0: scale(120_000),
            amph: scale(140_000),
            amp1: scale(360_000),
        }
    }

    pub(crate) fn causes(&self, p: [i64; 3]) -> [i32; 3] {
        let sum = |octaves: &[Noise]| {
            octaves
                .iter()
                .enumerate()
                .map(|(idx, n)| n.sample(p) >> idx)
                .sum::<i64>()
        };
        let cont = sum(&self.continental);
        let ranges = sum(&self.ranges);
        let mut hills = 0;
        let mut massif = 0;
        for (idx, octave) in self.hills.iter().enumerate() {
            let n = octave.sample(p);
            hills += n >> idx;
            massif += ridged(n) >> idx;
        }
        let land = smooth16(cont, -ONE / 16, ONE / 8);
        let r = ONE - 2 * ranges.abs();
        let mu = (smooth16(r, 5 * ONE / 8, 15 * ONE / 16) * land) >> 16;
        let foot = (smooth16(r, ONE / 4, 3 * ONE / 4) * land) >> 16;
        let h = ((cont * self.cont) >> 22)
            + ((hills * self.hill) >> 22)
            + ((mu * (self.lift + ((massif * self.massif) >> 22))) >> 16);
        let amp = self.amp0 + ((self.amph * foot) >> 16) + ((self.amp1 * mu) >> 16);
        [h as i32, amp as i32, mu as i32]
    }

    pub(crate) fn octaves_at(dropped_levels: u8) -> usize {
        usize::from((COARSE + 1).saturating_sub(FINE + dropped_levels))
    }

    pub(crate) fn height(&self, [base, amp, mu]: [i64; 3], p: [i64; 3], octaves: usize) -> i32 {
        let warp =
            std::array::from_fn(|axis| p[axis] + ((self.warp[axis].sample(p) * 786432) >> 22));
        let acc = self.accumulate(warp, mu.clamp(0, 65536), octaves);
        Self::clamp_height(base + ((amp.max(0) * acc + (1 << 21)) >> 22))
    }

    pub(crate) fn clamp_height(h: i64) -> i32 {
        h.clamp(-10_000_000, 10_000_000) as i32
    }

    fn accumulate(&self, p: [i64; 3], rho: i64, octaves: usize) -> i64 {
        let mut w = ONE;
        let mut acc = 0;
        for (octave, gain) in self.relief[..octaves].iter().zip(G) {
            let n = octave.sample(p);
            let v = n + (((ridged(n) - n) * rho) >> 16);
            acc += (((v * w) >> 22) * gain) >> 16;
            w = ((w * (v + ONE)) >> 22).clamp(ONE / 4, ONE);
        }
        acc
    }

    pub(crate) fn left_out_mm(&self, octaves: usize) -> i32 {
        if octaves == G.len() {
            return 0;
        }
        let swing = self.amph + self.amp1;
        let amp_sup = self.amp0 + swing + (9 * swing + 31) / 32;
        let gain: i64 = G[octaves..].iter().sum();
        (((amp_sup * gain) >> 16) + 1) as i32
    }
}

#[cfg(test)]
mod tests {
    //! Independent model vectors for map causes and the relief accumulator.
    use super::*;
    use crate::tests::P0;

    #[test]
    fn vectors() {
        let big = Generator::new(
            1,
            Body {
                id: 1,
                radius_m: 1_000_000,
                sea_mm: 0,
                relief_q16: 65536,
            },
        );
        assert_eq!(big.causes(P0), [2247937, 609282, 63585]);
        let moon = Generator::new(
            1,
            Body {
                id: 2,
                radius_m: 100_000,
                sea_mm: 0,
                relief_q16: 16384,
            },
        );
        assert_eq!(moon.causes(P0), [237595, 108623, 32132]);
        assert_eq!(
            [0, 65536].map(|rho| big.accumulate(P0, rho, 11)),
            [-700677, 2784888]
        );
        assert_eq!(
            [0, 65536].map(|rho| big.accumulate(P0, rho, 7)),
            [-701830, 2782183]
        );
    }
}
