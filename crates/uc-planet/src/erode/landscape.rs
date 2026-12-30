//! The eight landscapes: how fast the ground rises, what it is made of and what wears it down.
use super::noise::chance;

/// In the order of the eight weights of a body map's texel.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Landscape {
    Alpine,
    Glacial,
    Fluvial,
    Old,
    Arid,
    Canyon,
    Volcanic,
    Plain,
}

impl Landscape {
    /// Part of the seed of its squares: another name gives other ground.
    pub fn name(self) -> &'static str {
        match self {
            Self::Alpine => "alpine",
            Self::Glacial => "glacial",
            Self::Fluvial => "fluvial",
            Self::Old => "old",
            Self::Arid => "arid",
            Self::Canyon => "canyon",
            Self::Volcanic => "volcanic",
            Self::Plain => "plain",
        }
    }
}

/// What makes a square of a landscape. Slopes are metres of fall a metre; time is counted in rounds of the solver, the
/// steps.
#[derive(Clone)]
pub(super) struct Dials {
    /// Rise of the ground where it rises fastest, m a step.
    pub uplift_m: f64,
    /// The rise that the rivers just keep up with, m a step; `None`: `uplift_m`. Another one where rivers cut into
    /// ground that hardly rises.
    pub cutting_m: Option<f64>,
    /// Slope of a river in weak rock where cutting equals the rise, times its catchment (m2) to the power
    /// `river_power`.
    pub river_slope: f64,
    pub river_power: f64,
    /// Catchment from which water runs in a channel, m2. Above it slopes are shaped by sliding and creep alone.
    pub channel_m2: f64,
    /// Rise of the slowest ground as a share of the fastest: basins between ranges.
    pub least_uplift: f64,
    /// Width of ranges and basins, m.
    pub range_m: f64,
    pub blocks: Option<Blocks>,
    /// Steepest slope that weak and that strong rock stand at.
    pub weak_rest: f64,
    pub strong_rest: f64,
    /// How much the angle of rest differs from place to place, as a logarithm.
    pub rest_spread: f64,
    /// The angle of rest falls with the catchment to this power: hollows gather soil and water.
    pub hollow_ease: f64,
    /// Wear of strong rock as a share of that of weak rock.
    pub strong_wear: f64,
    /// How much the wear differs from place to place, as a logarithm.
    pub wear_spread: f64,
    /// Thickness of one strong and one weak layer together, m, and the share of the strong one.
    pub layers_m: f64,
    pub strong_share: f64,
    /// Slope of the layers across the strike.
    pub dip: f64,
    /// Height of the folds of the layers and the distance between them, m.
    pub fold_m: f64,
    pub fold_length_m: f64,
    /// Soil creep, m2 a step.
    pub creep_m2: f64,
    /// Slope of the sediment that fills a hollow.
    pub infill_slope: f64,
    /// Share of a river's sediment that settles on ground without a river of its own.
    pub settling: f64,
    /// Half the width of a valley floor over the root of the river's catchment.
    pub floor_width: f64,
    pub ice: Option<Ice>,
    /// How many sides of the square the water leaves by, 1 to 4.
    pub open_sides: usize,
    /// Rivers that enter by a closed side, and the catchment each brings, m2.
    pub rivers_in: usize,
    pub river_in_m2: f64,
    /// Lowest height of the first surface and the height of its bumps, m.
    pub first_m: f64,
    pub first_bumps_m: f64,
    /// Steps on the grids of 256, 128, 64, 32 and 16 m.
    pub steps: [u32; 5],
    pub volcanoes: Volcanoes,
}

/// Ranges that rise at a fault and sink on their far side, side by side.
#[derive(Clone)]
pub(super) struct Blocks {
    /// From one range to the next, m.
    pub period_m: f64,
    /// 0: as much ground sinks as rises; larger: more sinks.
    pub sinking: f64,
}

#[derive(Clone)]
pub(super) struct Ice {
    /// Snow gathers above this height, m.
    pub snow_line_m: f64,
    /// Ice wears like a river of this many times its area.
    pub wear: f64,
    /// Half the width of a trough, m, over the ice's area (m2) to the power 0.4.
    pub width: f64,
    /// Height of a trough's sides over half its width.
    pub depth: f64,
}

/// Cones that stand on the first surface; they are built, not uplifted.
#[derive(Clone)]
pub(super) struct Volcanoes {
    pub large: usize,
    /// Factors on the height and the radius of the large ones.
    pub height: f64,
    pub width: f64,
    /// The first large one has lost its summit.
    pub caldera: bool,
    /// Small steep cones, built late, so that they are little worn.
    pub cinder: usize,
}

/// What most landscapes share.
const COMMON: Dials = Dials {
    uplift_m: 12.0,
    cutting_m: None,
    river_slope: 110.0,
    river_power: 0.45,
    channel_m2: 0.0,
    least_uplift: 0.25,
    range_m: 14_000.0,
    blocks: None,
    weak_rest: 0.75,
    strong_rest: 1.3,
    rest_spread: 0.25,
    hollow_ease: 0.05,
    strong_wear: 0.4,
    wear_spread: 0.5,
    layers_m: 300.0,
    strong_share: 0.45,
    dip: 0.15,
    fold_m: 0.0,
    fold_length_m: 6_000.0,
    creep_m2: 60.0,
    infill_slope: 0.003,
    settling: 0.0,
    floor_width: 0.006,
    ice: None,
    open_sides: 3,
    rivers_in: 1,
    river_in_m2: 3e9,
    first_m: 20.0,
    first_bumps_m: 60.0,
    steps: [120, 60, 30, 14, 4],
    volcanoes: Volcanoes {
        large: 0,
        height: 1.0,
        width: 1.0,
        caldera: false,
        cinder: 0,
    },
};

impl Dials {
    /// The landscape's dials, some of them turned by the seed: each square is another place of its kind.
    pub(super) fn new(landscape: Landscape, seed: u64, chances: u64) -> Self {
        let mut dials = Self::of(landscape);
        if landscape == Landscape::Volcanic {
            (dials.volcanoes, dials.cutting_m) = volcanoes(seed);
        }
        for (k, dial) in [
            &mut dials.uplift_m,
            &mut dials.river_slope,
            &mut dials.layers_m,
            &mut dials.range_m,
            &mut dials.creep_m2,
            &mut dials.fold_length_m,
            &mut dials.dip,
        ]
        .into_iter()
        .enumerate()
        {
            *dial *= 0.65 + 0.7 * chance(chances, k as i64, 0);
        }
        dials
    }

    fn of(landscape: Landscape) -> Self {
        match landscape {
            Landscape::Alpine => Self {
                uplift_m: 22.0,
                river_slope: 150.0,
                channel_m2: 60_000.0,
                weak_rest: 0.6,
                strong_rest: 1.2,
                rest_spread: 0.45,
                hollow_ease: 0.06,
                strong_wear: 0.45,
                layers_m: 380.0,
                strong_share: 0.35,
                dip: 0.12,
                creep_m2: 45.0,
                floor_width: 0.005,
                ice: Some(Ice {
                    snow_line_m: 1_900.0,
                    wear: 3.0,
                    width: 0.7,
                    depth: 0.45,
                }),
                steps: [120, 60, 40, 16, 4],
                ..COMMON
            },
            Landscape::Glacial => Self {
                uplift_m: 18.0,
                river_slope: 190.0,
                channel_m2: 60_000.0,
                weak_rest: 0.62,
                strong_rest: 1.2,
                rest_spread: 0.45,
                hollow_ease: 0.06,
                strong_wear: 0.45,
                layers_m: 450.0,
                strong_share: 0.35,
                dip: 0.12,
                creep_m2: 45.0,
                infill_slope: 0.001,
                ice: Some(Ice {
                    snow_line_m: 800.0,
                    wear: 8.0,
                    width: 1.4,
                    depth: 0.5,
                }),
                ..COMMON
            },
            Landscape::Fluvial => Self {
                uplift_m: 15.0,
                river_slope: 55.0,
                channel_m2: 30_000.0,
                least_uplift: 0.3,
                range_m: 10_000.0,
                weak_rest: 0.5,
                strong_rest: 0.8,
                rest_spread: 0.6,
                hollow_ease: 0.2,
                strong_wear: 0.6,
                layers_m: 250.0,
                creep_m2: 80.0,
                floor_width: 0.004,
                steps: [120, 60, 40, 16, 4],
                ..COMMON
            },
            Landscape::Old => Self {
                uplift_m: 15.0,
                river_slope: 35.0,
                channel_m2: 30_000.0,
                least_uplift: 0.7,
                weak_rest: 0.3,
                strong_rest: 0.55,
                rest_spread: 0.35,
                hollow_ease: 0.12,
                strong_wear: 0.25,
                wear_spread: 0.2,
                layers_m: 350.0,
                strong_share: 0.5,
                dip: 0.0,
                fold_m: 900.0,
                fold_length_m: 8_000.0,
                steps: [120, 60, 40, 16, 4],
                ..COMMON
            },
            Landscape::Arid => Self {
                channel_m2: 40_000.0,
                least_uplift: 0.15,
                range_m: 9_000.0,
                blocks: Some(Blocks {
                    period_m: 19_000.0,
                    sinking: 0.25,
                }),
                weak_rest: 0.58,
                strong_rest: 0.9,
                rest_spread: 0.3,
                hollow_ease: 0.1,
                creep_m2: 25.0,
                infill_slope: 0.006,
                settling: 0.6,
                floor_width: 0.0,
                open_sides: 2,
                rivers_in: 0,
                steps: [80, 60, 30, 14, 4],
                ..COMMON
            },
            Landscape::Canyon => Self {
                uplift_m: 0.5,
                cutting_m: Some(9.0),
                river_slope: 1_000.0,
                river_power: 0.5,
                least_uplift: 0.9,
                weak_rest: 0.55,
                strong_rest: 1.8,
                strong_wear: 0.3,
                wear_spread: 0.3,
                layers_m: 320.0,
                strong_share: 0.4,
                dip: 0.01,
                creep_m2: 12.0,
                floor_width: 0.002,
                open_sides: 1,
                rivers_in: 2,
                river_in_m2: 3e10,
                first_m: 1_400.0,
                first_bumps_m: 120.0,
                steps: [30, 25, 16, 10, 4],
                ..COMMON
            },
            Landscape::Volcanic => Self {
                uplift_m: 0.0,
                river_slope: 100.0,
                channel_m2: 15_000.0,
                weak_rest: 0.62,
                strong_rest: 0.9,
                wear_spread: 0.8,
                layers_m: 150.0,
                dip: 0.0,
                creep_m2: 20.0,
                floor_width: 0.0,
                open_sides: 4,
                rivers_in: 0,
                first_bumps_m: 150.0,
                steps: [5, 5, 5, 5, 3],
                ..COMMON
            },
            Landscape::Plain => Self {
                uplift_m: 8.0,
                river_slope: 3.0,
                channel_m2: 20_000.0,
                least_uplift: 0.3,
                weak_rest: 0.12,
                strong_rest: 0.25,
                creep_m2: 300.0,
                floor_width: 0.012,
                open_sides: 1,
                river_in_m2: 2e10,
                first_bumps_m: 25.0,
                ..COMMON
            },
        }
    }
}

/// Four kinds, in turn by the seed: a cone, one with a caldera, a flat shield with many small cones, two cones. With
/// them the rise that their rivers keep up with, m a step.
fn volcanoes(seed: u64) -> (Volcanoes, Option<f64>) {
    let cone = Volcanoes {
        large: 1,
        height: 1.0,
        width: 1.0,
        caldera: false,
        cinder: 9,
    };
    match seed % 4 {
        0 => (cone, Some(9.0)),
        1 => {
            let caldera = Volcanoes {
                width: 1.3,
                caldera: true,
                ..cone
            };
            (caldera, Some(9.0))
        }
        2 => {
            let shield = Volcanoes {
                height: 0.4,
                width: 2.2,
                cinder: 30,
                ..cone
            };
            (shield, Some(4.0))
        }
        _ => {
            let twins = Volcanoes {
                large: 2,
                height: 0.8,
                cinder: 5,
                ..cone
            };
            (twins, Some(9.0))
        }
    }
}
