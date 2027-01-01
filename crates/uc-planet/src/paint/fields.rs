//! Local soil, water and seasonal limits. Biome names are a reading of these fields.

use super::{BANK_MM, DRAIN_MM, PaintInput, RANGE_MM, RIB_MM, SurfaceRecord, ramp};
use crate::SurfaceFields;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
#[repr(u8)]
pub enum RockKind {
    #[default]
    Granite,
    Limestone,
    Volcanic,
}

impl RockKind {
    pub(crate) fn from_byte(byte: u8) -> Self {
        [Self::Granite, Self::Limestone, Self::Volcanic][usize::from(byte)]
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum SoilKind {
    Bare,
    Thin,
    Loam,
    Deep,
    Saturated,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Biome {
    Grassland,
    Prairie,
    Forest,
    Swamp,
    Alpine,
    Mountain,
    Desert,
    Coast,
    Arctic,
}

impl Biome {
    pub const ALL: [Self; 9] = [
        Self::Grassland,
        Self::Prairie,
        Self::Forest,
        Self::Swamp,
        Self::Alpine,
        Self::Mountain,
        Self::Desert,
        Self::Coast,
        Self::Arctic,
    ];
}

/// Land properties at the paint post, before choosing layers.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct LandFields {
    /// Local strength of the marsh surface.
    pub marsh: u8,
    pub rock_kind: RockKind,
    pub soil_kind: SoilKind,
    pub soil_depth_mm: u16,
    pub coast_m: u16,
    pub waterlogging: u8,
    pub permanent_ice: u8,
    /// Local strength of the dune, limestone riser and granite shoulder.
    pub dune: u8,
    pub riser: u8,
    pub granite: u8,
    pub temperature_centi: i16,
    pub rain_mm_year: u16,
    altitude_mm: i64,
    moisture: u8,
}

impl LandFields {
    /// Describe the dominant environment at a post. The painter uses the fields directly.
    pub fn biome(self, record: SurfaceRecord) -> Biome {
        let altitude = self.altitude_mm;
        let temp = i64::from(self.temperature_centi);
        let wet = i64::from(self.moisture);
        let soil = i64::from(self.soil_depth_mm);
        let coast = (255 - ramp(self.coast_m.into(), 900, 12_000))
            .min(255 - ramp(altitude, 12_000, 240_000));
        let high = ramp(altitude, 450_000, 1_500_000);
        let exposed = i64::from(record.layers[1]) + i64::from(record.layers[2]);
        let ice = i64::from(self.permanent_ice);
        let scores = [
            145,
            (255 - ramp(wet, 72, 152)).min(ramp(wet, 21, 60)) * (255 - high / 2) / 255,
            ramp(wet, 108, 186)
                .min(ramp(soil, 680, 1250))
                .min(ramp(temp, 100, 800)),
            ramp(self.waterlogging.into(), 80, 175),
            high.min(255 - ramp(temp, 400, 1200))
                .min(255 - ramp(ice, 120, 255)),
            high.max(ramp(exposed, 85, 180)) * (160 + ramp(temp, 100, 850) * 95 / 255) / 255
                * (255 - ice / 2)
                / 255,
            (255 - ramp(wet, 37, 85)).min(ramp(temp, 500, 1400)),
            coast,
            ice,
        ];
        Biome::ALL[(0..scores.len())
            .max_by_key(|&i| (scores[i], std::cmp::Reverse(i)))
            .unwrap()]
    }
}

pub(super) struct Local {
    pub land: LandFields,
    pub bank: i64,
    pub hollow: i64,
    pub crest: i64,
    pub slope: i64,
}

impl Local {
    pub fn new(fields: &SurfaceFields, input: PaintInput) -> Self {
        let [base, middle, high] = fields.heights_mm.map(i64::from);
        let altitude = high - i64::from(input.sea_mm);
        let low = 255 - ramp(fields.over_river_mm.into(), 2_000, DRAIN_MM);
        let bank = fields
            .bed_distance_mm
            .map_or(0, |d| 255 - ramp(d.into(), 0, BANK_MM))
            * low
            / 255;
        let lake_bank = fields.lake_level_mm.map_or(0, |level| {
            let rise = (high - i64::from(level)).max(0);
            i64::from(fields.lake_shore) * (255 - ramp(rise, 1000, 9000)) / 255
        });
        let bank = bank.max(lake_bank);
        let shape = (((high - middle) * 255 / RIB_MM).clamp(-255, 255)
            + ((middle - base) * 160 / RANGE_MM).clamp(-160, 160))
        .clamp(-255, 255);
        let (hollow, crest) = ((-shape).max(0), shape.max(0));
        let slope = i64::from(fields.slope_q16) * 1000 / 65_536;
        let sun = i64::from(input.sun_side) - 128;
        let rain = i64::from(input.rain);
        let coast = i64::from(fields.coast_m);
        let dry_heat =
            (255 - ramp(rain, 16, 44)).min(ramp(input.temperature_centi.into(), 1200, 2250))
                * (300 + ramp(coast, 1_000, 24_000))
                / 255;
        let temp =
            i64::from(input.temperature_centi) + sun * 8 + dry_heat + i64::from(fields.meso) * 5;
        let flat = 255 - ramp(slope, 65, 340);
        let floodplain = low.min(60 + i64::from(fields.flow) * 2);
        let waterlogging = flat
            * (floodplain * 2 / 3 + bank / 3 + rain + hollow / 5)
                .max(lake_bank)
                .max(i64::from(fields.marsh))
                .min(255)
            / 255;
        let moisture = (24 + rain * 2 + bank * 2 / 3 + waterlogging / 4 + hollow / 6
            - crest / 7
            - sun / 3
            - slope / 36
            + i64::from(input.patch) * (64 + flat * 3 / 4) / 255
            + i64::from(fields.meso) / 3)
            .clamp(0, 255);
        let winter = temp - sun * 5;
        let permanent_ice = if fields.surface == crate::Surface::Ice {
            255
        } else if altitude < 0 {
            255 - ramp(winter, -1_250, -800)
        } else {
            let frost = 255 - ramp(winter, -850, -180);
            let retain = 255 - ramp(slope, 650, 1_180);
            let snowfall = 155 + ramp(rain, 5, 55) * 100 / 255;
            frost * retain * snowfall / (255 * 255)
        };
        let soil_depth = (330 + i64::from(fields.sediment) * 6 + rain * 4 + bank + hollow * 2
            - crest * 2
            - slope * 2 / 3
            - permanent_ice * 3)
            .clamp(0, 2_000);
        let soil_kind = match (soil_depth, waterlogging) {
            (0..=149, _) => SoilKind::Bare,
            (_, 180..) => SoilKind::Saturated,
            (150..=399, _) => SoilKind::Thin,
            (400..=899, _) => SoilKind::Loam,
            _ => SoilKind::Deep,
        };
        Self {
            land: LandFields {
                marsh: fields.marsh,
                rock_kind: fields.rock_kind,
                soil_kind,
                soil_depth_mm: soil_depth as u16,
                coast_m: fields.coast_m,
                waterlogging: waterlogging as u8,
                permanent_ice: permanent_ice as u8,
                dune: fields.dune,
                riser: fields.riser,
                granite: fields.granite,
                temperature_centi: temp.clamp(i16::MIN.into(), i16::MAX.into()) as i16,
                rain_mm_year: (rain * 365 / 16) as u16,
                altitude_mm: altitude,
                moisture: moisture as u8,
            },
            bank,
            hollow,
            crest,
            slope,
        }
    }

    pub fn altitude(&self) -> i64 {
        self.land.altitude_mm
    }

    pub fn moisture(&self) -> i64 {
        i64::from(self.land.moisture)
    }
}
