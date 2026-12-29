//! Lazy per-face maps, post evaluation and the cross-platform witness.
use std::sync::OnceLock;

use crate::{Node, PatchFrame, PostAddr, r#gen::v1::Generator, hash::mix, lattice, map::Map};

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Body {
    pub id: u8,
    pub radius_m: u32,
    pub sea_mm: i32,
    pub relief_q16: u32,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Post {
    /// Height above the reference sphere, in millimetres.
    pub height_mm: i32,
}

#[derive(Debug, Eq, PartialEq)]
pub struct Chunk {
    pub frame: PatchFrame,
    pub node: Node,
    pub triangles: Vec<[[i32; 3]; 3]>,
    pub z: (i32, i32),
}

pub struct Planet {
    seed: u64,
    body: Body,
    k: u8,
    generator: Generator,
    maps: [OnceLock<Map>; 6],
}

impl Planet {
    pub fn new(seed: u64, body: Body) -> Result<Self, String> {
        if !(10_000..=1_300_000).contains(&body.radius_m) || body.relief_q16 > 65536 {
            return Err(
                "planet needs radius_m in 10000..=1300000 and relief_q16 at most 65536".into(),
            );
        }
        let k = lattice_level(body.radius_m);
        Ok(Self {
            seed,
            body,
            k,
            generator: Generator::new(seed, body),
            maps: std::array::from_fn(|_| OnceLock::new()),
        })
    }

    pub fn k(&self) -> u8 {
        self.k
    }

    /// Evaluate on the named face, including when another face also holds the post.
    pub fn post(&self, a: PostAddr, detail: u8) -> Post {
        let (body, face, level, i, j) = a.parts();
        assert!(body == self.body.id && face < 6 && level <= self.k && detail <= self.k);
        assert!(i <= 1 << level && j <= 1 << level);
        let map = self.maps[usize::from(face)]
            .get_or_init(|| Map::new(&self.generator, face, self.k, self.body.radius_m));
        let shift = self.k - level;
        let texel = map.sample(i << shift, j << shift);
        let octaves = Generator::octaves_at(self.k - detail);
        let height_mm = if octaves == 0 {
            Generator::clamp_height(texel[0])
        } else {
            self.generator
                .height(texel, a.place(self.body.radius_m), octaves)
        };
        Post { height_mm }
    }

    pub fn left_out_mm(&self, detail: u8) -> i32 {
        assert!(detail <= self.k);
        self.generator
            .left_out_mm(Generator::octaves_at(self.k - detail))
    }

    fn posts_hash(&self) -> blake3::Hash {
        let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen planet probe v1");
        let body = self.body;
        hash.update(&self.seed.to_le_bytes());
        hash.update(&[body.id]);
        hash.update(&body.radius_m.to_le_bytes());
        hash.update(&body.sea_mm.to_le_bytes());
        hash.update(&body.relief_q16.to_le_bytes());
        hash.update(&[self.k]);
        let n = 1 << self.k;
        let mut post = |face, i, j| {
            let a = PostAddr::new(body.id, face, self.k, i, j);
            for detail in [self.k, self.k - 6] {
                hash.update(&self.post(a, detail).height_mm.to_le_bytes());
            }
        };
        for face in 0..6 {
            for q in 0..1024 {
                let z = mix(((u64::from(face) << 32) | q) + 1);
                let (mut i, mut j) = indexes(z, n + 1);
                match q % 16 {
                    0 => i = 0,
                    4 => i = n,
                    8 => j = 0,
                    12 => j = n,
                    _ => {}
                }
                post(face, i, j);
            }
        }
        for face in 0..2 {
            for (i, j) in [(0, 0), (n, 0), (0, n), (n, n)] {
                post(face, i, j);
            }
        }
        hash.finalize()
    }
}

fn lattice_level(radius_m: u32) -> u8 {
    (12..)
        .find(|&k| 1_570_797 * i64::from(radius_m) <= 1_000_000i64 << k)
        .unwrap()
}

fn indexes(z: u64, side: u32) -> (u32, u32) {
    let side = u64::from(side);
    ((z % side) as u32, ((z >> 32) % side) as u32)
}

fn lattice_hash() -> blake3::Hash {
    let mut hash = blake3::Hasher::new_derive_key("UnrealCitizen planet lattice v1");
    let radius_m = 1_000_000;
    let k = lattice_level(radius_m);
    let n = 1 << k;
    for q in 0..1_000_000 {
        let z = mix(q + 1);
        let (mut i, j) = indexes(z, n + 1);
        if q % 8 == 0 {
            i = (z >> 63) as u32 * n;
        }
        let d = PostAddr::new(3, (q % 6) as u8, k, i, j).direction();
        for value in d {
            hash.update(&value.to_bits().to_le_bytes());
        }
        for p in lattice::place(d, radius_m) {
            hash.update(&p.to_le_bytes());
        }
    }
    for q in 0..1000 {
        let z = mix(((1 << 42) | q) + 1);
        let (i, j) = indexes(z, 512);
        let frame = PatchFrame::new(3, (q % 6) as u8, (z >> 62) as u8, i, j);
        for value in frame.axes(radius_m).into_iter().flatten() {
            hash.update(&value.to_bits().to_le_bytes());
        }
    }
    hash.finalize()
}

pub fn witness() -> String {
    let corpus = Body {
        id: 1,
        radius_m: 10_000,
        sea_mm: 0,
        relief_q16: 4096,
    };
    let planet = Planet::new(0x7C3A_91E5_0000_0001, corpus).unwrap();
    format!(
        "planet lattice={} posts={}",
        lattice_hash(),
        planet.posts_hash()
    )
}
