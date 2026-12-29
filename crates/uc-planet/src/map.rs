//! One face of line-centred texels, with two independently made border lines.
use crate::{
    r#gen::v1::Generator,
    lattice::{coord, direction_uv, place},
    spline,
};

pub(crate) struct Map {
    stride: usize,
    texels: Vec<[i32; 3]>,
}

impl Map {
    pub(crate) fn new(generator: &Generator, face: u8, k: u8, radius_m: u32) -> Self {
        let n = 1 << (k - 10);
        let lines: Vec<_> = (-2..=n + 2).map(|t| coord(t, n)).collect();
        let stride = lines.len();
        let mut texels = Vec::with_capacity(stride * stride);
        for &u in &lines {
            for &v in &lines {
                texels.push(generator.causes(place(direction_uv(face, u, v), radius_m)));
            }
        }
        Self { stride, texels }
    }

    pub(crate) fn sample(&self, i: u32, j: u32) -> [i64; 3] {
        let first = ((i >> 10) as usize + 1) * self.stride + (j >> 10) as usize + 1;
        let wi = spline::weights(i64::from(i & 1023));
        let wj = spline::weights(i64::from(j & 1023));
        spline::sample(&self.texels[first..], self.stride, wi, wj)
    }
}
