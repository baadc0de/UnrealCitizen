//! Retained water in inland crust depressions and the sills that drain them.

use super::{Grid, State};
use crate::{BakeError, Progress, progress::check};
use std::collections::{HashMap, HashSet};

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub(in crate::r#gen::v1) struct LakeNode {
    pub index: u32,
    /// Zero for a dry pan.
    pub level_mm: i32,
}

#[derive(Clone, Copy, Debug, Eq, Ord, PartialEq, PartialOrd)]
struct Sill {
    level: i32,
    bank: usize,
    outlet: usize,
}

fn across(g: &Grid, c: usize) -> impl Iterator<Item = usize> + '_ {
    [0, 1, 4, 5]
        .into_iter()
        .map(move |d| g.owner_of(g.target(c, d)))
}

fn filled(g: &Grid, st: &State, c: usize) -> bool {
    g.kind[c] == 1 && st.cause[st.ix[c] as usize].lake_basin()
}

fn region(
    g: &Grid,
    first: usize,
    is_member: impl Fn(usize) -> bool,
    seen: &mut [u64],
    height: &[i32],
    progress: &dyn Progress,
) -> Result<(Vec<u32>, Vec<u32>, Option<Sill>), BakeError> {
    let mut nodes = vec![first as u32];
    let mut edge = vec![];
    let mut sill = None;
    seen[first / 64] |= 1 << (first % 64);
    let mut i = 0;
    while i < nodes.len() {
        if i & 4095 == 0 {
            check(progress)?;
        }
        let c = nodes[i] as usize;
        i += 1;
        let mut rim = false;
        for t in across(g, c) {
            if is_member(t) {
                let bit = 1 << (t % 64);
                if seen[t / 64] & bit == 0 {
                    seen[t / 64] |= bit;
                    nodes.push(t as u32);
                }
            } else if g.kind[t] != 0 {
                rim = true;
                let crossing = Sill {
                    level: height[c].max(height[t]),
                    bank: c,
                    outlet: t,
                };
                sill = Some(sill.map_or(crossing, |old: Sill| old.min(crossing)));
            }
        }
        if rim {
            edge.push(c as u32);
        }
    }
    Ok((nodes, edge, sill))
}

// Reopen the bottom of the depression while leaving a full ring of original
// terrain at the rim. Thin basins and steep sides retain very little water.
fn floor(
    g: &Grid,
    inside: impl Fn(usize) -> bool,
    edge: &[u32],
    sill: Sill,
    height: &[i32],
    depth: i32,
) -> Vec<(usize, i32)> {
    let mut distance: HashMap<u32, u8> = edge.iter().map(|&c| (c, 0)).collect();
    const LIMIT: u8 = 8;
    let mut rim: [Vec<u32>; LIMIT as usize + 1] = std::array::from_fn(|_| Vec::new());
    rim[0] = edge.to_vec();
    // Two units across a side, three along a diagonal. The old equal-cost
    // rings made the lake floors follow the eight grid directions.
    for band in 0..LIMIT {
        for c in std::mem::take(&mut rim[band as usize]) {
            if distance[&c] != band {
                continue;
            }
            for d in 0..8 {
                let t = g.owner_of(g.target(c as usize, d));
                let next = band + [2, 2, 3, 3, 2, 2, 3, 3][d];
                if next > LIMIT || !inside(t) {
                    continue;
                }
                let best = distance.entry(t as u32).or_insert(u8::MAX);
                if next < *best {
                    *best = next;
                    rim[next as usize].push(t as u32);
                }
            }
        }
    }
    let bed = |c: usize| {
        let d = i32::from(*distance.get(&(c as u32)).unwrap_or(&LIMIT));
        let bedding = depth * d * (12 - d) / 64;
        height[c].saturating_sub(bedding).max(1)
    };
    let mut seen = HashSet::new();
    let mut flooded = vec![(sill.bank, height[sill.bank])];
    seen.insert(sill.bank);
    let mut i = 0;
    while i < flooded.len() {
        let c = flooded[i].0;
        i += 1;
        for t in across(g, c).filter(|&t| inside(t)) {
            let z = bed(t);
            if z < sill.level && seen.insert(t) {
                flooded.push((t, z));
            }
        }
    }
    if height[sill.bank] >= sill.level {
        flooded.swap_remove(0);
    }
    flooded
}

pub(super) fn retain(
    g: &Grid,
    st: &State,
    height: &mut [i32],
    water: &mut [u32],
    progress: &dyn Progress,
) -> Result<Vec<LakeNode>, BakeError> {
    let mut seen = vec![0u64; g.kind.len().div_ceil(64)];
    let mut retained = Vec::new();
    let member = |c| filled(g, st, c);
    for c in 0..g.kind.len() {
        if c & 65_535 == 0 {
            check(progress)?;
        }
        if seen[c / 64] & (1 << (c % 64)) != 0 || !member(c) {
            continue;
        }
        let (nodes, edge, sill) = region(g, c, member, &mut seen, height, progress)?;
        let Some(sill) = sill else { continue };
        if sill.level <= 1000
            || nodes.len() < 5
            || nodes.len() == edge.len()
            || nodes.iter().any(|&node| height[node as usize] <= 0)
        {
            continue;
        }
        let (mut supply, mut cold, mut flow) = (0u64, 0u64, 0);
        for &node in &nodes {
            let node = node as usize;
            let cause = st.cause[st.ix[node] as usize];
            supply += u64::from(cause.rain);
            cold += u64::from(cause.f[4]);
            flow = flow.max(water[node]);
        }
        let count = nodes.len() as u64;
        let evap = 185 - cold / count / 3;
        let inflow = supply / count + (u64::from(flow) * 12 / count).min(55);
        let perennial = inflow >= evap;
        // A broad basin has more room to reopen its old floor. The rim stays
        // fixed and only abundant inflow supports the broadest lakes.
        let extra = super::smooth(inflow.saturating_sub(evap) as i64, 80, 190) * 110_000 >> 16;
        let depth = (nodes.len().isqrt() as i32 * 5200).clamp(12_000, 55_000 + extra as i32);
        let bed = floor(g, member, &edge, sill, height, depth);
        if bed.is_empty() {
            continue;
        }
        if perennial {
            for (index, z) in bed {
                height[index] = z.max(sill.level - i32::from(u16::MAX));
                retained.push(LakeNode {
                    index: index as u32,
                    level_mm: sill.level,
                });
            }
            // An outlet carries the inflow even when it came through a second arm.
            if height[sill.outlet] < sill.level {
                water[sill.bank] = water[sill.bank].max(flow);
            }
            let mut out = sill.outlet;
            while height[out] > 0 {
                let water_before = water[out];
                water[out] = water_before.max(flow);
                let next = (0..8)
                    .map(|way| g.owner_of(g.target(out, way)))
                    .filter(|&t| !member(t) && g.kind[t] != 0 && height[t] < height[out])
                    .min_by_key(|&t| {
                        (
                            height[t] > 0 && water[t] < water_before.max(flow),
                            height[t],
                            t,
                        )
                    });
                let Some(next) = next else { break };
                out = next;
            }
        } else {
            let bottom = sill.level - (depth / 2).min(sill.level - 1);
            for (index, z) in bed {
                height[index] = z.max(bottom);
                water[index] = 0;
                retained.push(LakeNode {
                    index: index as u32,
                    level_mm: 0,
                });
            }
        }
    }
    retained.sort_unstable_by_key(|lake| lake.index);
    let owners = retained.len();
    for &(d, s) in &g.copies {
        let d = d as usize;
        if !(1..=g.n + 1).contains(&(d % g.w)) || !(1..=g.n + 1).contains(&(d / g.w % g.w)) {
            continue;
        }
        if let Ok(i) = retained[..owners].binary_search_by_key(&s, |lake| lake.index) {
            retained.push(LakeNode {
                index: d as u32,
                level_mm: retained[i].level_mm,
            });
        }
    }
    retained.sort_unstable_by_key(|lake| lake.index);
    Ok(retained)
}

#[cfg(test)]
mod tests {
    use super::super::{Cause, state};
    use super::*;
    use crate::progress::NoProgress;

    #[test]
    fn rain_fills_the_bowl_without_cutting_the_rim() {
        let g = Grid::new(16, 10_000);
        let index = |i, j| g.id(0, i, j) as usize;
        let (sill, outside) = (index(4, 8), index(3, 8));
        let run = |rain| {
            let mut height = vec![40_000; g.kind.len()];
            let mut causes = vec![Cause::default(); height.len()];
            for j in 4..=12 {
                for i in 4..=12 {
                    let c = index(i, j);
                    height[c] = 12_000;
                    causes[c].geology = 128;
                    causes[c].rain = rain;
                }
            }
            height[sill] = 9000;
            height[outside] = 5000;
            let st = state(&g, causes, vec![0; height.len()]);
            let mut flow = vec![0; height.len()];
            flow[index(8, 8)] = 60;
            let lake = retain(&g, &st, &mut height, &mut flow, &NoProgress).unwrap();
            assert_eq!((height[sill], height[outside]), (9000, 5000));
            (lake, height[index(8, 8)], flow[sill], flow[outside])
        };
        let (wet, bottom, outflow, downstream) = run(240);
        assert!(wet.len() > 25);
        assert!(wet.iter().all(|node| node.level_mm == 9000));
        assert!(bottom < 9000 && outflow == 60);
        assert_eq!(downstream, outflow);
        let (dry, pan, outflow, _) = run(50);
        assert!(dry.iter().all(|node| node.level_mm == 0) && pan < 12_000 && outflow == 0);
    }
}
