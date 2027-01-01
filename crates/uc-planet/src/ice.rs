//! Lasting snow and floating sea ice in the body frame.

use crate::{climate, noise};

const ONE: i64 = 1 << 22;
const Q: i64 = 1 << 16;
const COVER_Q: i64 = 1 << 12;
const LEAD_FLOOR_MM: i64 = 120;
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
    finest_mm: i64,
    pack: noise::Noise,
    channels: noise::Noise,
    seams: noise::Noise,
    shards: noise::Noise,
}

impl Ice {
    pub(crate) fn new(seed: u64, radius_m: u32, k: u8) -> Self {
        let intervals = 1000i64 << k;
        Self {
            finest_mm: (1_570_797 * i64::from(radius_m) + intervals - 1) / intervals,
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
        coarser_by: u8,
    ) -> ((i32, Surface), i32) {
        let altitude = i64::from(height) - i64::from(sea);
        let polar = polar(place[2], radius_m);
        let mut visible = geometry;
        if polar && (altitude < 0 || (RENDER && geometry < sea)) {
            let radius = i64::from(radius_m);
            let width = self.finest_mm << (coarser_by + 1);
            let (cover, channels) = self.cover(place, radius);
            let sea_fade = if RENDER {
                noise::smooth16(cover, -440 * COVER_Q, -120 * COVER_Q)
            } else {
                0
            };
            if (cover > 0 && altitude < 0) || (sea_fade > 0 && geometry < sea) {
                let profile = self.profile(place, cover, channels);
                if cover > 0 && profile.bank >= 0 && altitude < 0 {
                    let distance = self.rim(place, radius, width, cover, profile.bank);
                    let height_at = |width| {
                        sea.saturating_add(
                            (profile.thickness * edge_fraction(distance, width) >> 16) as i32,
                        )
                    };
                    let contact = height_at(if RENDER { self.finest_mm * 2 } else { width });
                    return ((contact, Surface::Ice), height_at(width));
                }
                if sea_fade > 0 && geometry < sea {
                    let distance = self.rim(place, radius, width, cover, profile.bank);
                    // End the drawn rim below the water while retaining the seabed in queries.
                    let depth = LEAD_FLOOR_MM * edge_fraction(-distance, (width / 4).max(1)) >> 16;
                    let rise = (i64::from(sea) - depth - i64::from(geometry)).max(0);
                    visible = (i64::from(geometry) + (rise * sea_fade >> 16)) as i32;
                }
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

    fn cover(&self, place: [i64; 3], radius: i64) -> (i64, i64) {
        // Keep sub-centidegree precision so the pack margin has no latitude steps.
        let z = ((place[2] << 12) / radius).clamp(-ONE, ONE);
        let temperature = 2800 * COVER_Q - (5300 * (z * z >> 22) >> 10);
        let broad = self.pack.sample_at::<25>(place);
        let cold = -temperature - 1260 * COVER_Q + (broad * 600 >> 10);
        if cold <= -700 * COVER_Q {
            return (cold, 0);
        }
        let channels = self.channels.sample_at::<21>(place);
        (cold + (channels * 260 >> 10), channels)
    }

    fn profile(&self, place: [i64; 3], cover: i64, channels: i64) -> Profile {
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
        let solid = noise::smooth16(cover, 0, 420 * COVER_Q);
        let fracture = (Q - noise::smooth16(solid, Q * 2 / 3, Q * 7 / 8)).max(noise::smooth16(
            channels,
            ONE / 3,
            ONE / 2,
        ));
        let lead = (((Q - solid) * 5 + 20_000) * fracture) >> 16;
        let bank = distance - lead;
        let edge = Q - ((Q - noise::smooth16(bank, 0, 85_000)) * fracture >> 16);
        let ridge =
            noise::smooth16(bank, 0, 65_000) * (Q - noise::smooth16(bank, 95_000, 260_000)) >> 16;
        let packed = noise::smooth16(shards + channels / 2, -ONE / 2, ONE / 3);
        let lift = 350 + (packed * 800 >> 16);
        let sheet = ((460 + (shards * 70 >> 22)) * solid) >> 16;
        Profile {
            bank,
            thickness: 300 + ((sheet * edge + lift * ridge) >> 16),
        }
    }

    fn rim(&self, place: [i64; 3], radius: i64, width: i64, cover: i64, bank: i64) -> i64 {
        // The two contour fields have different units. Take their intersection in metres.
        let pack = contour_distance(
            place,
            radius,
            width,
            cover,
            8_000 + 44_000_000 / radius,
            |p| self.cover(p, radius).0,
        );
        let lead = contour_distance(
            place,
            radius,
            width,
            bank,
            200_000 + 600_000_000 / radius,
            |p| {
                let (cover, channels) = self.cover(p, radius);
                self.profile(p, cover, channels).bank
            },
        );
        pack.min(lead)
    }
}

struct Profile {
    bank: i64,
    thickness: i64,
}

/// Local signed distance in mm. Only evaluate the gradient within reach of the rim.
fn contour_distance(
    place: [i64; 3],
    radius: i64,
    width: i64,
    value: i64,
    max_per_m: i64,
    field: impl Fn([i64; 3]) -> i64,
) -> i64 {
    if value.abs() * 1000 >= width * max_per_m {
        return value.signum() * width;
    }
    let gradient: [i64; 3] = std::array::from_fn(|axis| {
        let mut p = place;
        p[axis] += 1024;
        let forward = field(p);
        p[axis] -= 2048;
        forward - field(p)
    });
    let radial = gradient.iter().zip(place).map(|(a, b)| a * b).sum::<i64>() / (radius * 1024);
    let tangent_sq = gradient.iter().map(|g| g * g).sum::<i64>() - radial * radial;
    let rise = (tangent_sq.max(1) as u64).isqrt() as i64;
    (value * 2000 / rise).clamp(-width, width)
}

fn edge_fraction(distance: i64, width: i64) -> i64 {
    let t = distance.clamp(0, width) * Q / width;
    t + (t * (Q - t) >> 16)
}

#[cfg(test)]
mod tests {
    //! Ice shares its sheet with water, and snow keeps the original ground height.
    use super::*;
    use crate::{Node, Planet, PostAddr};

    #[test]
    fn a_lead_rim_can_be_resolved_at_fine_and_coarse_post_spacing() {
        let ice = Ice::new(1, 100_000, 18);
        let mut fine_rim = 0;
        for coarser_by in [0, 3, 5] {
            let spacing = ice.finest_mm << coarser_by;
            let height = |x| {
                ice.surface::<false, true>(
                    [x, 54_000_000, 87_000_000],
                    100_000,
                    -250_000,
                    0,
                    -250_000,
                    coarser_by,
                )
                .1
            };
            let (mut frozen, mut open) = (0..1000)
                .map(|x| (x * 4096, (x + 1) * 4096))
                .find(|&(a, b)| height(a) > 0 && height(b) < 0)
                .expect("a falling lead rim");
            while open - frozen > 1 {
                let center = (frozen + open) / 2;
                if height(center) > 0 {
                    frozen = center;
                } else {
                    open = center;
                }
            }
            let step = spacing * 1024 / 1000;
            let at_water = height(frozen);
            assert!(
                at_water <= 5,
                "{spacing} mm posts jump {at_water} mm at the waterline"
            );
            assert!((at_water + 1..=MAX_ICE_MM).contains(&height(frozen - step)));
            assert!((-120..=0).contains(&height(open + step / 2)));
            let near = height(frozen - ice.finest_mm * 1024 / 1000);
            if coarser_by == 0 {
                fine_rim = near;
            } else {
                assert!(near * 2 < fine_rim, "the coarse rim kept the finest slope");
            }
        }
    }

    #[test]
    fn polar_ice_stands_above_water_and_leaves_leads() {
        let ice = &Ice::new(1, 100_000, 18);
        let sample = |z, height| {
            (0..1000).map(move |x| {
                ice.surface::<true, false>(
                    [x * 4096, 54_000_000, z],
                    100_000,
                    height,
                    321,
                    height,
                    0,
                )
                .0
            })
        };
        let cold = 87_000_000;
        let mut floes = 0;
        let mut leads = 0;
        for (height, surface) in sample(cold, -1000) {
            match surface {
                Surface::Ice => {
                    assert!((321..=321 + MAX_ICE_MM).contains(&height));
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
        assert!(tile.surface[index].ice_lead, "mark the lifted bed as lead water");
        assert!(tile.skirt_mm < 4_000, "lead skirt {} mm", tile.skirt_mm);
    }
}
