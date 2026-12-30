//! Weather of a round body: the node record, storms, lightning, and the trait that every version answers
//! (`docs/07-sky-and-weather.md`, sections 6 and 9). Nothing here is stored or sent, and no rule reads it yet.
mod fixed;
pub mod v1;

use crate::PostAddr;

/// One keyframe of the nodes is a minute.
pub const KEYFRAME_TICKS: u64 = 3600;
/// The finest nodes lie on every 4,096th line of the lattice.
pub const NODE_SHIFT: u8 = 12;

/// A node is the post of the lattice at level `k - NODE_SHIFT`: the packing, the edge rule and the owner are a post's.
pub type SkyNode = PostAddr;

/// What a body's manifest says about its weather.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Body {
    pub id: u8,
    pub radius_m: u32,
    pub fall: Fall,
    /// Storm births against the table of section 6, scaled by 256; at most 1,024. A lower rate has a part of the storms
    /// of a higher one, not others.
    pub storm_rate_q8: u16,
}

/// What falls from the clouds of a body.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u8)]
pub enum Fall {
    Water = 0,
    Dust = 1,
    Ash = 2,
}

/// The canonical weather of one node at one keyframe.
#[derive(Clone, Copy, Debug, Default, Eq, PartialEq)]
#[repr(C)]
pub struct Node {
    /// Wind at 10 m above the climate's ground, body axes, cm/s.
    pub wind_low: [i16; 3],
    /// Wind at 8 km above it.
    pub wind_high: [i16; 3],
    /// Share of the node's cell under the low and under the high deck, 255 = all.
    pub cover_low: u8,
    pub cover_high: u8,
    /// Base and top of the low deck, steps of 64 m from -2,048 m.
    pub base: u8,
    pub top: u8,
    /// Precipitation, steps of 0.25 mm/h.
    pub rain: u8,
    /// `Fall` as a number.
    pub fall: u8,
    /// Sight below the base on a logarithmic scale: 0 = 50 m, 255 = 100 km (`visibility_m`).
    pub visibility: u8,
    /// 0 = calm, 255 = the middle of the strongest storm.
    pub storminess: u8,
    /// Temperature at sea level, 0.01 degrees Celsius.
    pub temperature: i16,
    pub reserved: [u8; 2],
}

const _: () = assert!(size_of::<Node>() == 24);

impl Node {
    /// The 24 bytes, little endian, in the order of the fields.
    pub fn to_bytes(&self) -> [u8; 24] {
        let mut bytes = [0; 24];
        for (to, wind) in bytes
            .chunks_exact_mut(2)
            .zip(self.wind_low.iter().chain(&self.wind_high))
        {
            to.copy_from_slice(&wind.to_le_bytes());
        }
        bytes[12..20].copy_from_slice(&[
            self.cover_low,
            self.cover_high,
            self.base,
            self.top,
            self.rain,
            self.fall,
            self.visibility,
            self.storminess,
        ]);
        bytes[20..22].copy_from_slice(&self.temperature.to_le_bytes());
        bytes[22..].copy_from_slice(&self.reserved);
        bytes
    }

    pub fn base_m(&self) -> i32 {
        i32::from(self.base) * 64 - 2048
    }

    pub fn top_m(&self) -> i32 {
        i32::from(self.top) * 64 - 2048
    }

    pub fn visibility_m(&self) -> u32 {
        fixed::sight_m(i64::from(self.visibility) << 16) as u32
    }
}

/// Body, kind, birth slot, birth cell and draw. A storm is read back from it alone.
#[derive(Clone, Copy, Debug, Eq, Hash, Ord, PartialEq, PartialOrd)]
pub struct StormId(pub u64);

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
#[repr(u8)]
pub enum StormKind {
    /// A low with its cloud band; on a dry body a dust storm.
    Low = 0,
    /// A thunder cell.
    Cell = 1,
}

/// A storm's passport at one keyframe.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Storm {
    pub id: StormId,
    pub kind: StormKind,
    /// Tick of birth: before tick 0 for the storms that an episode starts with.
    pub born: i64,
    pub life_ticks: u32,
    /// Direction from the body's centre, scaled by 2^30.
    pub place: [i32; 3],
    /// How the storm travels, body axes, cm/s.
    pub velocity: [i16; 3],
    pub radius_m: u32,
    /// 0 at birth and at the end.
    pub strength: u8,
}

/// One flash of lightning.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Strike {
    pub tick: u64,
    /// Direction from the body's centre, scaled by 2^30.
    pub place: [i32; 3],
    pub strength: u8,
}

/// One line over nodes, storm lists, strikes and samples of the newest version, equal on every system.
pub fn witness() -> String {
    v1::witness()
}

/// The weather of a set of bodies as a pure function. Level 0 = 3 km nodes, 2 = 12 km.
pub trait Sky: Send + Sync {
    /// `n` may be named on any face that holds it. A level leaves out what is finer than its spacing.
    fn node(&self, n: SkyNode, level: u8, keyframe: u32) -> Node;
    /// The storms alive at a keyframe, in the order of their ids; replaces the content of `out`.
    fn storms(&self, body: u8, keyframe: u32, out: &mut Vec<Storm>);
    /// The flashes of a storm within a minute, in the order of their ticks; replaces the content of `out`.
    fn strikes(&self, storm: StormId, minute: u32, out: &mut Vec<Strike>);
}
