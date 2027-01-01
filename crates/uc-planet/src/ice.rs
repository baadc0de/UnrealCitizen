//! Lasting snow and floating sea ice in the body frame.

use crate::{climate, noise};

const ONE: i64 = 1 << 22;
const Q: i64 = 1 << 16;
pub(crate) const MAX_ICE_MM: i32 = 2000;

/// Surface cover that changes contact, stored independently of the paint.
#[repr(u8)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Surface {
    #[default]
    Ground = 0,
    Ice = 1,
    Snow = 2,
}

pub(crate) fn polar(z: i64, radius_m: u32) -> bool {
    z.abs() * 4 >= i64::from(radius_m) * (3 * 1024)
}

pub(crate) struct Ice {
    pack: noise::Noise,
    channels: noise::Noise,
    seams: noise::Noise,
    shards: noise::Noise,
}

impl Ice {
    pub(crate) fn new(seed: u64) -> Self {
        Self {
            pack: noise::Noise::new(seed ^ 0x7d70_fef4, 25),
            channels: noise::Noise::new(seed ^ 0x4a32_71a9, 21),
            seams: noise::Noise::new(seed ^ 0xa82e_46bf, 20),
            shards: noise::Noise::new(seed ^ 0x645c_a63a, 18),
        }
    }

    pub(crate) fn surface<const SNOW: bool, const RENDER: bool>(
        &self,
        place: [i64; 3],
        radius_m: u32,
        height: i32,
        sea: i32,
        geometry: i32,
    ) -> ((i32, Surface), i32) {
        let altitude = i64::from(height) - i64::from(sea);
        let polar = polar(place[2], radius_m);
        let mut visible = geometry;
        if polar && (altitude < 0 || (RENDER && geometry < sea)) {
            let latitude = place[2] * 64 / i64::from(radius_m);
            let (ice, lead) =
                self.sheet::<RENDER>(place, i64::from(climate::temperature(latitude, 0)));
            if let Some(h) = ice.filter(|_| altitude < 0) {
                let h = sea.saturating_add(h);
                return ((h, Surface::Ice), h);
            }
            if RENDER && lead > 0 {
                // The renderer needs a short submerged edge under a floating sheet.
                // Height and water queries still see the seabed through the lead.
                let rise = (i64::from(sea.saturating_sub(120)) - i64::from(geometry)).max(0);
                visible = (i64::from(geometry) + (rise * lead >> 16)) as i32;
            }
        }
        if SNOW && altitude >= 0 && (altitude > 900_000 || polar) {
            let latitude = place[2] * 64 / i64::from(radius_m);
            if climate::temperature(latitude, altitude) < -820 {
                return ((height, Surface::Snow), visible);
            }
        }
        ((height, Surface::Ground), visible)
    }

    fn sheet<const RENDER: bool>(&self, place: [i64; 3], temperature: i64) -> (Option<i32>, i64) {
        if temperature >= -400 {
            return (None, 0);
        }
        // Broad cold patches set the pack margin. Smaller patches break it into floes.
        let broad = self.pack.sample_at::<25>(place);
        let cold = -temperature - 1260 + broad * 600 / ONE;
        if cold <= if RENDER { -700 } else { -260 } {
            return (None, 0);
        }
        let channels = self.channels.sample_at::<21>(place);
        let cover = cold + channels * 260 / ONE;
        if cover <= 0 {
            return (
                None,
                if RENDER {
                    noise::smooth16(cover, -440, -120)
                } else {
                    0
                },
            );
        }
        // A band around an open lead marks compressed ice. The band narrows
        // in the interior of the pack as the leads become cracks.
        let angle = [
            (place[0] + 2 * place[1] + 2 * place[2]) / 3,
            (2 * place[0] + place[1] - 2 * place[2]) / 3,
            (-2 * place[0] + 2 * place[1] - place[2]) / 3,
        ];
        let seam = self.seams.sample_at::<20>(angle);
        let shards = self.shards.sample_at::<18>(angle);
        let distance = (seam + channels / 4 + shards / 4).abs();
        let solid = noise::smooth16(cover, 0, 420);
        let fracture = (Q - noise::smooth16(solid, Q * 2 / 3, Q * 7 / 8)).max(noise::smooth16(
            channels,
            ONE / 3,
            ONE / 2,
        ));
        let lead = (((Q - solid) * 5 + 20_000) * fracture) >> 16;
        let bank = distance - lead;
        if bank < 0 {
            return (None, Q);
        }
        let edge = Q - ((Q - noise::smooth16(bank, 0, 85_000)) * fracture >> 16);
        let ridge =
            noise::smooth16(bank, 0, 65_000) * (Q - noise::smooth16(bank, 95_000, 260_000)) >> 16;
        let packed = noise::smooth16(shards + channels / 2, -ONE / 2, ONE / 3);
        let lift = 350 + (packed * 800 >> 16);
        let sheet = ((460 + (shards * 70 >> 22)) * solid) >> 16;
        (
            Some((300 + ((sheet * edge + lift * ridge) >> 16)) as i32),
            Q,
        )
    }
}

#[cfg(test)]
mod tests {
    //! Ice shares its sheet with water, and snow keeps the original ground height.
    use super::*;
    use crate::{Node, Planet, PostAddr};

    #[test]
    fn polar_ice_stands_above_water_and_leaves_leads() {
        let ice = &Ice::new(1);
        let sample = |z, height| {
            (0..1000).map(move |x| {
                ice.surface::<true, false>([x * 4096, 54_000_000, z], 100_000, height, 321, height)
                    .0
            })
        };
        let cold = 87_000_000;
        let mut floes = 0;
        let mut leads = 0;
        for (height, surface) in sample(cold, -1000) {
            match surface {
                Surface::Ice => {
                    assert!((621..=321 + MAX_ICE_MM).contains(&height));
                    floes += 1;
                }
                Surface::Ground => {
                    assert_eq!(height, -1000);
                    leads += 1;
                }
                Surface::Snow => panic!("snow under water"),
            }
        }
        assert!(floes > 200 && leads > 10, "{floes} ice, {leads} open");
        assert!(sample(0, -1000).all(|p| p == (-1000, Surface::Ground)));
        assert!(sample(cold, 1_000_000).all(|p| p == (1_000_000, Surface::Snow)));

        let planet = Planet::test_body();
        let k = planet.k();
        let n = 1 << k;
        let at = (4..6)
            .flat_map(|f| {
                (n / 4..3 * n / 4)
                    .step_by(n as usize / 64)
                    .flat_map(move |i| {
                        (n / 4..3 * n / 4)
                            .step_by(n as usize / 64)
                            .map(move |j| PostAddr::new(0, f, k, i, j))
                    })
            })
            .find(|&at| planet.post(at, k).surface == Surface::Ice)
            .expect("a frozen sea post on the corpus body");
        let post = planet.post(at, k);
        let texel = planet
            .paint_post(at, &crate::paint::Painter::new(0.18))
            .unwrap();
        assert_eq!(texel.height_mm, post.height_mm);
        let facing = crate::lattice::dot(
            at.direction(),
            texel.normal_q15.map(|x| f64::from(x) / 32767.0),
        );
        assert!(facing > 0.99);
        assert_eq!(
            planet.height_and_water_at(at.direction()),
            (post.height_mm, None)
        );
        let (_, f, _, i, j) = at.parts();
        let tile = planet.tile(Node::new(0, f, k - 6, i >> 6, j >> 6)).unwrap();
        let q = (j as usize % 64 + 1) * crate::TILE_SIDE + i as usize % 64 + 1;
        assert_eq!(tile.surface[q].surface, Surface::Ice);
        assert_eq!(tile.heights_mm[q], post.height_mm);
        assert!(planet.bound(Node::new(0, f, k, i, j)).1 >= post.height_mm);
    }

    #[test]
    fn a_tile_at_an_open_lead_has_a_short_submerged_edge() {
        let planet = Planet::test_body();
        let k = planet.k();
        let stride = 1 << (k - 7);
        let search = (4..6).find_map(|face| {
            let post = |i, j| planet.post(PostAddr::new(0, face, k, i, j), k);
            for j in (32..96).map(|j| j * stride) {
                for i in (32..96).map(|i| i * stride) {
                    if post(i, j).surface != Surface::Ice || post(i + stride, j).height_mm > -1000 {
                        continue;
                    }
                    let (mut frozen, mut open) = (i, i + stride);
                    while open - frozen > 1 {
                        let at = (open + frozen) / 2;
                        if post(at, j).surface == Surface::Ice {
                            frozen = at;
                        } else {
                            open = at;
                        }
                    }
                    if post(open, j).height_mm < -1000 {
                        return Some((face, open, j));
                    }
                }
            }
            None
        });
        let (face, i, j) = search.expect("an open lead above deep water");
        let node = Node::new(0, face, k - 6, i >> 6, j >> 6);
        let tile = planet.tile(node).unwrap();
        let geometry = planet.tile_heights(node).unwrap();
        let index = (j as usize % 64 + 1) * crate::TILE_SIDE + i as usize % 64 + 1;
        for height in [geometry.heights_mm[index], tile.heights_mm[index]] {
            assert!((-120..0).contains(&height), "lead bottom {height} mm");
        }
        let direction = PostAddr::new(0, face, k, i, j).direction();
        assert!(planet.height_at(direction) < -1000);
        assert_eq!(planet.render_height_at(direction), tile.heights_mm[index]);
        assert!(tile.skirt_mm < 4_000, "lead skirt {} mm", tile.skirt_mm);
    }
}
