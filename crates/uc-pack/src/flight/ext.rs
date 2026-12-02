//! Flight schema 2's extension (WP-F5 §5.2, owner decision 2026-12-01): every leaf of the client's flight records that
//! schema 1 does not carry and that is used (**U**) or carried unused (**C**), so a later model needs no format change.
//! The inventory that classifies every leaf of `IFCSParams`, `AeroSurface`, `SCItemThrusterParams` and
//! `CapacitorAssignmentInputOutputDef` is `scviewer-core/src/flight_inventory.rs` (Appendix A).
//! - Floating leaves keep the record's `f32` bits exactly, never pre-quantised; triples and pairs keep record order and
//!   are never mapped to the pack frame (their axis meaning is not established).
//! - Each leaf knows its record path ([`Leaves::visit`]), so the archive test compares it with an independent reading of
//!   the record, and the writer fills it from the same path ([`Leaves::extract`] over a [`Source`]). Nothing is
//!   defaulted: a missing leaf is an extraction error naming the path.
//! - The wire form (bincode, as the rest of the pack): `Scalar` a `u32`, `Triple`/`Pair` three/two `u32`, `Int` an
//!   `i64`, `Flag` a `u8`, `Enum` a `u32` code into a committed table, `Curve` a flag then a `u32` point count and
//!   `(x, y)` bits, `Name` a UTF-8 string, `List` a `u32` count then the items, `Ref` the GUID text then the referenced
//!   record's leaves. A human-readable form (the JSON fixtures) writes the values themselves.
//! - [`FlightExt::validate`] is the decoder's check (finite, the sign rule, flags 0 or 1, enum codes, curve counts,
//!   integer ranges); `Section::validate` runs it on encode, decode and in-memory admission alike.
use anyhow::{Result, bail};
use serde::{Deserialize, Deserializer, Serialize, Serializer, de, ser::SerializeTuple};
use std::fmt;

/// A curve's largest point count (§5.2): 21 knots as `(in-handle, knot, out-handle)` triples.
pub const CURVE_POINTS_MAX: usize = 63;

/// `EMotionProcessorLimiterType`'s values, in DataCore's declaration order (LIVE 4.10.201.48085). The archive test
/// checks the table against the enumeration; an `Enum` leaf stores its index.
pub const MOTION_LIMITER: [&str; 6] = [
    "NormalizedUniform",
    "NormalizedUniformWithMaxRadius",
    "NormalizedUniformWithMaxRadiusForwardOnly",
    "Ellipsoid",
    "PerAxis",
    "PerAxisLateral",
];

/// The sign rule of a floating leaf.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sign {
    /// `≥ 0`; −0 is allowed.
    NonNeg,
    /// Any finite value.
    Signed,
}
impl Sign {
    /// Whether `bits` is a finite `f32` this rule admits.
    pub fn admits(self, bits: u32) -> bool {
        let finite = bits & 0x7f80_0000 != 0x7f80_0000;
        finite && (self == Sign::Signed || bits & 0x8000_0000 == 0 || bits == 0x8000_0000)
    }
}

/// One leaf as [`Leaves::visit`] reports it, at its record path.
#[derive(Clone, Copy, Debug)]
pub enum Leaf<'a> {
    Scalar(Sign, u32),
    Pair(Sign, [u32; 2]),
    Triple(Sign, [u32; 3]),
    /// An `Int` with its admitted range.
    Int(i64, (i64, i64)),
    Flag(bool),
    Flags(&'a [Flag]),
    /// A code into its committed table.
    Enum(&'static [&'static str], u32),
    Curve(&'a Curve),
    Name(&'a str),
    /// A `Ref`'s GUID text; the referenced record's leaves follow below the same path.
    Guid(&'a str),
}

/// Where the writer reads leaves from: a record (`scviewer-core` reads DataCore JSON). Each method reads the value at
/// `path` (`.`-separated record field names) or fails naming it; a floating value is returned as its `f32` bits.
pub trait Source {
    fn scalar(&mut self, path: &str) -> Result<u32>;
    fn vector<const N: usize>(&mut self, path: &str) -> Result<[u32; N]>;
    fn int(&mut self, path: &str) -> Result<i64>;
    fn flag(&mut self, path: &str) -> Result<bool>;
    fn flags(&mut self, path: &str) -> Result<Vec<bool>>;
    /// The enumeration value's text.
    fn text(&mut self, path: &str) -> Result<String>;
    /// A curve's `useLUT` and its points' bits, record order.
    fn curve(&mut self, path: &str) -> Result<(bool, Vec<[u32; 2]>)>;
    /// The referenced record's GUID text and a source rooted at it.
    fn reference(&mut self, path: &str) -> Result<(String, Box<Self>)>;
}

/// A value made of leaves with record paths.
pub trait Leaves: Sized {
    /// Report every leaf below `at`.
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>));
    /// Read the value at `at` from a record.
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self>;
}

/// `at` and `field` joined with a `.` (or `field` alone at the root).
pub fn join(at: &str, field: &str) -> String {
    if at.is_empty() { field.to_owned() } else { format!("{at}.{field}") }
}

macro_rules! bits {
    ($(#[$m:meta])* $name:ident, $sign:expr) => {
        $(#[$m])*
        #[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
        pub struct $name(pub u32);
        impl $name {
            pub fn value(self) -> f32 {
                f32::from_bits(self.0)
            }
        }
        impl Serialize for $name {
            fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
                if s.is_human_readable() { s.serialize_f32(self.value()) } else { s.serialize_u32(self.0) }
            }
        }
        impl<'de> Deserialize<'de> for $name {
            fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
                if d.is_human_readable() {
                    f32::deserialize(d).map(|v| $name(v.to_bits()))
                } else {
                    u32::deserialize(d).map($name)
                }
            }
        }
        impl Leaves for $name {
            fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
                f(at, Leaf::Scalar($sign, self.0));
            }
            fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
                src.scalar(at).map($name)
            }
        }
    };
}
bits!(
    /// `Scalar(NonNeg)`: an `f32`'s bits, finite and `≥ 0` (−0 allowed).
    NonNeg,
    Sign::NonNeg
);
bits!(
    /// `Scalar(Signed)`: an `f32`'s bits, any finite value.
    Signed,
    Sign::Signed
);
impl Leaves for [NonNeg; 3] {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Triple(Sign::NonNeg, self.map(|v| v.0)));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        src.vector::<3>(at).map(|v| v.map(NonNeg))
    }
}
impl Leaves for [NonNeg; 2] {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Pair(Sign::NonNeg, self.map(|v| v.0)));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        src.vector::<2>(at).map(|v| v.map(NonNeg))
    }
}

/// `Flag`: a `u8` on the wire, 0 or 1; a bool in the human-readable form.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct Flag(pub bool);
impl Serialize for Flag {
    fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
        if s.is_human_readable() { s.serialize_bool(self.0) } else { s.serialize_u8(u8::from(self.0)) }
    }
}
impl<'de> Deserialize<'de> for Flag {
    fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
        if d.is_human_readable() {
            return bool::deserialize(d).map(Flag);
        }
        match u8::deserialize(d)? {
            0 => Ok(Flag(false)),
            1 => Ok(Flag(true)),
            other => Err(de::Error::custom(format!("a flag of {other}: flags are 0 or 1"))),
        }
    }
}
impl Leaves for Flag {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Flag(self.0));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        src.flag(at).map(Flag)
    }
}

/// `Int(0..=2³¹ − 1)`: a count.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, Serialize, Deserialize)]
pub struct Count31(pub i64);
impl Count31 {
    pub const RANGE: (i64, i64) = (0, (1 << 31) - 1);
}
impl Leaves for Count31 {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Int(self.0, Self::RANGE));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        let v = src.int(at)?;
        if !(Self::RANGE.0..=Self::RANGE.1).contains(&v) {
            bail!("{at}: {v} is outside 0..=2^31-1");
        }
        Ok(Count31(v))
    }
}

/// `Enum(EMotionProcessorLimiterType)`: a `u32` code into [`MOTION_LIMITER`]; its text in the human-readable form.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct MotionLimiter(pub u32);
impl MotionLimiter {
    pub fn text(self) -> Option<&'static str> {
        MOTION_LIMITER.get(self.0 as usize).copied()
    }
    pub fn of(text: &str) -> Option<Self> {
        MOTION_LIMITER.iter().position(|&v| v == text).map(|i| MotionLimiter(i as u32))
    }
}
impl Serialize for MotionLimiter {
    fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
        if !s.is_human_readable() {
            return s.serialize_u32(self.0);
        }
        match self.text() {
            Some(t) => s.serialize_str(t),
            None => Err(serde::ser::Error::custom(format!("motion limiter code {} is beyond its table", self.0))),
        }
    }
}
impl<'de> Deserialize<'de> for MotionLimiter {
    fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
        if !d.is_human_readable() {
            return u32::deserialize(d).map(MotionLimiter);
        }
        let t = String::deserialize(d)?;
        MotionLimiter::of(&t).ok_or_else(|| de::Error::custom(format!("unknown EMotionProcessorLimiterType {t:?}")))
    }
}
impl Leaves for MotionLimiter {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Enum(&MOTION_LIMITER, self.0));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        let t = src.text(at)?;
        MotionLimiter::of(&t).ok_or_else(|| anyhow::anyhow!("{at}: unknown EMotionProcessorLimiterType value {t:?}"))
    }
}

/// `List(T)`: a `u32` count, then the items.
#[derive(Clone, Debug, Default, PartialEq, Eq, Hash)]
pub struct List<T>(pub Vec<T>);
impl<T: Serialize> Serialize for List<T> {
    fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
        if s.is_human_readable() {
            return self.0.serialize(s);
        }
        let count = u32::try_from(self.0.len()).map_err(|_| serde::ser::Error::custom("a list beyond u32"))?;
        let mut t = s.serialize_tuple(1 + self.0.len())?;
        t.serialize_element(&count)?;
        for item in &self.0 {
            t.serialize_element(item)?;
        }
        t.end()
    }
}
impl<'de, T: Deserialize<'de>> Deserialize<'de> for List<T> {
    fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
        if d.is_human_readable() {
            return Vec::<T>::deserialize(d).map(List);
        }
        struct Counted<T>(std::marker::PhantomData<T>);
        impl<'de, T: Deserialize<'de>> de::Visitor<'de> for Counted<T> {
            type Value = List<T>;
            fn expecting(&self, f: &mut fmt::Formatter) -> fmt::Result {
                f.write_str("a u32 count and its items")
            }
            fn visit_seq<A: de::SeqAccess<'de>>(self, mut seq: A) -> Result<List<T>, A::Error> {
                let count: u32 = seq.next_element()?.ok_or_else(|| de::Error::custom("a truncated list"))?;
                // The count comes from the wire: grow as items arrive rather than reserving it.
                let mut items = Vec::with_capacity((count as usize).min(64));
                for _ in 0..count {
                    items.push(seq.next_element()?.ok_or_else(|| de::Error::custom("a truncated list"))?);
                }
                Ok(List(items))
            }
        }
        d.deserialize_tuple(1 + u32::MAX as usize, Counted(std::marker::PhantomData))
    }
}
impl Leaves for List<Flag> {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Flags(&self.0));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        Ok(List(src.flags(at)?.into_iter().map(Flag).collect()))
    }
}

/// `Curve`: a DataCore `BezierCurve`: `useLUT`, then its points' `(x, y)` bits in record order (at most 63).
#[derive(Clone, Debug, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Curve {
    pub use_lut: Flag,
    pub points: List<[Signed; 2]>,
}
impl Leaves for Curve {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Curve(self));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        let (lut, points) = src.curve(at)?;
        if points.len() > CURVE_POINTS_MAX {
            bail!("{at}: {} points, more than {CURVE_POINTS_MAX}", points.len());
        }
        Ok(Curve { use_lut: Flag(lut), points: List(points.into_iter().map(|p| p.map(Signed)).collect()) })
    }
}

/// `Name`: a part name as authored.
#[derive(Clone, Debug, PartialEq, Eq, Hash, Serialize, Deserialize)]
pub struct Name(pub String);
impl Leaves for Name {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Name(&self.0));
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        src.text(at).map(Name)
    }
}

/// `Ref(CapacitorAssignmentInputOutputDef)`: the referenced record inline, with its GUID for audit.
#[derive(Clone, Debug, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CapacitorRef {
    pub guid: String,
    pub input_output_mapping: Curve,
}
impl Leaves for CapacitorRef {
    fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        f(at, Leaf::Guid(&self.guid));
        self.input_output_mapping.visit(&join(at, "inputOutputMapping"), f);
    }
    fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
        let (guid, mut record) = src.reference(at)?;
        Ok(CapacitorRef { guid, input_output_mapping: Curve::extract(&mut *record, "inputOutputMapping")? })
    }
}

/// A record struct whose fields are leaves or nested records, each at its record path.
macro_rules! record {
    ($(#[$m:meta])* $name:ident { $($(#[$fm:meta])* $field:ident: $ty:ty = $path:literal,)* }) => {
        $(#[$m])*
        #[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
        #[serde(deny_unknown_fields)]
        pub struct $name {
            $($(#[$fm])* pub $field: $ty,)*
        }
        impl Leaves for $name {
            fn visit(&self, at: &str, f: &mut dyn FnMut(&str, Leaf<'_>)) {
                $(self.$field.visit(&join(at, $path), f);)*
            }
            fn extract<S: Source>(src: &mut S, at: &str) -> Result<Self> {
                Ok($name { $($field: <$ty as Leaves>::extract(src, &join(at, $path))?,)* })
            }
        }
    };
}

record!(
    /// `AfterburnerParams`' C leaves (`afterburner`, `afterburnerNew`; layout `sub_1447fcd20`); its S1 multipliers are
    /// schema 1's.
    AfterburnerExt {
        ang_capacitor_scaling: Flag = "afterburnerAngCapacitorScaling",
        ang_capacitor_scaling_curve: Curve = "afterburnerAngCapacitorScalingCurve",
        ramp_mapping: Curve = "afterburnerRampMapping",
        capacitor_threshold_ratio: NonNeg = "afterburnerCapacitorThresholdRatio",
        capacitor_angular_cost: NonNeg = "capacitorAfterburnerAngularCost",
        capacitor_idle_cost: NonNeg = "capacitorAfterburnerIdleCost",
        capacitor_linear_cost: NonNeg = "capacitorAfterburnerLinearCost",
        capacitor_max: NonNeg = "capacitorMax",
        capacitor_regen_per_sec: NonNeg = "capacitorRegenPerSec",
        pre_delay_time: NonNeg = "afterburnerPreDelayTime",
        ramp_down_time: NonNeg = "afterburnerRampDownTime",
        ramp_up_time: NonNeg = "afterburnerRampUpTime",
        capacitor_regen_delay_after_use: NonNeg = "capacitorRegenDelayAfterUse",
        capacitor_regen: CapacitorRef = "capacitorAssignmentInputOutputRegen",
        capacitor_regen_nav_mode: CapacitorRef = "capacitorAssignmentInputOutputRegenNavMode",
        capacitor_usage: CapacitorRef = "capacitorAssignmentInputOutputUsage",
    }
);
record!(
    /// `accelerationData` (`SIFCSAccelerationData`).
    AccelerationData {
        angular_acceleration_limiter: MotionLimiter = "angularAccelerationLimiter",
        linear_acceleration_limiter_default: MotionLimiter = "linearAccelerationLimiterDefault",
        angular_thrust_power_assignment_modifier: Curve = "angularThrustPowerAssignmentModifier",
        linear_thrust_power_assignment_modifier: Curve = "linearThrustPowerAssignmentModifier",
        positive_linear_scale: [NonNeg; 3] = "positiveLinearScale",
        negative_linear_scale: [NonNeg; 3] = "negativeLinearScale",
        positive_angular_scale: [NonNeg; 3] = "positiveAngularScale",
        negative_angular_scale: [NonNeg; 3] = "negativeAngularScale",
    }
);
record!(
    /// `jerkProfile` (`SIFCSJerkProfile`; `sub_1447f8030`).
    JerkProfile {
        ang_acceleration_decay: NonNeg = "angAccelerationDecay",
        lin_acceleration_decay: NonNeg = "linAccelerationDecay",
        ang_jerk_time: [NonNeg; 3] = "angJerkTime",
        lin_jerk_time: [NonNeg; 3] = "linJerkTime",
    }
);
record!(
    /// `aerodynamicsParams.turbulence` (`STurbulenceParams`).
    AeroTurbulence {
        ground_turbulence_enabled: Flag = "groundTurbulenceEnabled",
        wind_turbulence_enabled: Flag = "windTurbulenceEnabled",
        ground_turbulence_altitude_max: NonNeg = "groundTurbulenceAltitudeMax",
        ground_turbulence_altitude_min: NonNeg = "groundTurbulenceAltitudeMin",
        ground_turbulence_speed_max: NonNeg = "groundTurbulenceSpeedMax",
        ground_turbulence_speed_min: NonNeg = "groundTurbulenceSpeedMin",
        wind_turbulence_speed_max: NonNeg = "windTurbulenceSpeedMax",
        wind_turbulence_speed_min: NonNeg = "windTurbulenceSpeedMin",
        ground_turbulence_amplitude: NonNeg = "groundTurbulenceAmplitude",
        wind_turbulence_amplitude: NonNeg = "windTurbulenceAmplitude",
        wind_turbulence_cloud_density_modifier: NonNeg = "windTurbulenceCloudDensityModifier",
    }
);
record!(
    /// `atmosphericFlightParams.aerodynamicsParams`' U and C leaves (`AerodynamicsParams`; layout `sub_1447fc6a0`,
    /// evaluated by `sub_1447ebed0`). Its base coefficients and `controlSurfaceMinLinSpeed` are schema 1's.
    Aerodynamics {
        // U: read by the reference model's law (§5.3).
        max_pitch_lift_coefficient: NonNeg = "maxPitchLiftCoefficient",
        max_yaw_lift_coefficient: NonNeg = "maxYawLiftCoefficient",
        max_pitch_drag_coefficient: NonNeg = "maxPitchDragCoefficient",
        max_yaw_drag_coefficient: NonNeg = "maxYawDragCoefficient",
        landing_gear_drag_coefficient: NonNeg = "landingGearDragCoefficient",
        lift_induced_drag_reduction_factor: NonNeg = "liftInducedDragReductionFactor",
        pitch_lift_coefficient: Curve = "pitchLiftCoefficient",
        inverted_pitch_lift_coefficient: Curve = "invertedPitchLiftCoefficient",
        yaw_lift_coefficient: Curve = "yawLiftCoefficient",
        pitch_drag_coefficient: Curve = "pitchDragCoefficient",
        yaw_drag_coefficient: Curve = "yawDragCoefficient",
        // C: carried, unused.
        stall_speed_modifier: NonNeg = "stallSpeedModifier",
        max_induced_roll_coefficient: NonNeg = "maxInducedRollCoefficient",
        thruster_control_surface_mix_ratio_lerp_time: NonNeg = "thrusterControlSurfaceMixRatioLerpTime",
        angular_thrust_modifier: [NonNeg; 3] = "angularThrustModifier",
        linear_thrust_modifier: [NonNeg; 3] = "linearThrustModifier",
        stability_torque_derivative: [NonNeg; 3] = "stabilityTorqueDerivative",
        damping_torque_derivative: [NonNeg; 3] = "dampingTorqueDerivative",
        max_control_torque_coefficient: [NonNeg; 3] = "maxControlTorqueCoefficient",
        torque_coefficient: Curve = "torqueCoefficient",
        yaw_induced_roll_coefficient: Curve = "yawInducedRollCoefficient",
        turbulence: AeroTurbulence = "turbulence",
    }
);
record!(
    /// `atmosphericFlightParams.commandControlParams` (`CommandControl`; `sub_1447f8030`).
    CommandControl {
        angular_trim_limits: [NonNeg; 2] = "angularTrimLimits",
        angular_trim_limits_transition_buffer: NonNeg = "angularTrimLimitsTransitionBuffer",
        g_limiter_curve_power: NonNeg = "gLimiterCurvePower",
        max_angular_velocity_goal: [NonNeg; 3] = "maxAngularVelocityGoal",
    }
);
record!(
    /// `atmosphericFlightParams` without `aerodynamicFXParams` (visual effects, not carried) and the aerodynamics'
    /// `surfaceAnimations` (presentation).
    AtmosphericFlight {
        aerodynamics: Aerodynamics = "aerodynamicsParams",
        command_control: CommandControl = "commandControlParams",
    }
);
record!(
    /// `damageHandling` (`SIFCSDamageHandling`).
    DamageHandling {
        thrust_threshold_ang_neg: [NonNeg; 3] = "thrustThresholdAngNeg",
        thrust_threshold_ang_pos: [NonNeg; 3] = "thrustThresholdAngPos",
        thrust_threshold_lin_neg: [NonNeg; 3] = "thrustThresholdLinNeg",
        thrust_threshold_lin_pos: [NonNeg; 3] = "thrustThresholdLinPos",
    }
);
record!(
    /// `formationModeParams` without its HUD messages.
    FormationMode {
        handover_time_angular_control: NonNeg = "handoverTimeAngularControl",
        handover_time_linear_control: NonNeg = "handoverTimeLinearControl",
    }
);
record!(
    /// `fuelUsageParams` (`SIFCSFuelUsageParams`); its two resource units are `SStandardResourceUnit`s behind
    /// `SBaseResourceUnit` pointers.
    FuelUsage {
        atmospheric_curve_multiplier: NonNeg = "atmosphericCurveMultiplier",
        no_fuel_threshold_ratio: NonNeg = "noFuelThresholdRatio",
        atmospheric_modifier: Curve = "atmosphericModifier",
        fuel_cost_per_10k_newton: NonNeg = "fuelCostPer10KNewton.standardResourceUnits",
        idle_cost: NonNeg = "idleCost.standardResourceUnits",
    }
);
record!(
    /// `noFuelParams` (`SIFCSNoFuelParams`).
    NoFuel {
        angular_acceleration_modifier: NonNeg = "angularAccelerationModifier",
        angular_velocity_modifier: NonNeg = "angularVelocityModifier",
        linear_acceleration_modifier: NonNeg = "linearAccelerationModifier",
    }
);
record!(
    /// `noFuelParamsLegacy` (`SIFCSNoFuelParamsLegacy`).
    NoFuelLegacy {
        angular_acceleration_modifier: NonNeg = "angularAccelerationModifier",
        angular_velocity_modifier: NonNeg = "angularVelocityModifier",
        linear_acceleration_modifier: NonNeg = "linearAccelerationModifier",
        linear_max_speed: NonNeg = "linearMaxSpeed",
    }
);
record!(
    /// `thrusterEfficiencyParams` and `legacyThrusterEfficiencyParams` (`SIFCSThrusterEfficiencyParams`).
    ThrusterEfficiency {
        atmospheric_efficiency_curve: Curve = "atmosphericEfficiencyCurve",
        max_supported_atmospheric_efficiency: NonNeg = "maxSupportedAtmosphericEfficiency",
    }
);
record!(
    /// `partDamageParams` (`SIFCSPartDamageParams`).
    PartDamage {
        drag_decrease_coefficient: NonNeg = "dragDecreaseCoefficient",
        lift_decrease_coefficient: NonNeg = "liftDecreaseCoefficient",
        roll_torque_coefficient: NonNeg = "rollTorqueCoefficient",
        yaw_torque_coefficient: NonNeg = "yawTorqueCoefficient",
        drag_influence_mapping: Curve = "dragInfluenceMapping",
        lift_influence_mapping: Curve = "liftInfluenceMapping",
    }
);
record!(
    /// `ifcsCoreParams` (`SIFCSCoreParams`; `sub_1447f8030`).
    CoreParams {
        boot_wait_time: NonNeg = "bootWaitTime",
        spool_up_time: NonNeg = "spoolUpTime",
        stun_threshold_gs: NonNeg = "stunThresholdGs",
    }
);
record!(
    /// One of `speedProfile`'s four rotation-rate modifiers (`SIFCSRotationRateModifier`).
    RotationModifier {
        enabled: Flag = "enabled",
        mapping: Curve = "mapping",
        smoothing: NonNeg = "smoothing",
    }
);
record!(
    /// `speedProfile.proximityAssist` (`SIFCSProximityAssistData`) without its HUD message.
    ProximityAssist {
        activation_mapped_ray_ratio_threshold: NonNeg = "activationMappedRayRatioThreshold",
        activation_time: NonNeg = "activationTime",
        assigned_spline_activation_time: NonNeg = "assignedSplineActivationTime",
        activation_rotation_speed_threshold: [NonNeg; 3] = "activationRotationSpeedThreshold",
        activation_speed_threshold: NonNeg = "activationSpeedThreshold",
        deactivation_speed_threshold: NonNeg = "deactivationSpeedThreshold",
        assigned_spline_min_speed: NonNeg = "assignedSplineMinSpeed",
        sphere_test_min_speed: NonNeg = "sphereTestMinSpeed",
        target_test_min_speed: NonNeg = "targetTestMinSpeed",
        target_test_speed_threshold: NonNeg = "targetTestSpeedThreshold",
        velocity_test_min_speed: NonNeg = "velocityTestMinSpeed",
        assigned_spline_min_distance: NonNeg = "assignedSplineMinDistance",
        sphere_test_max_distance: NonNeg = "sphereTestMaxDistance",
        sphere_test_min_distance: NonNeg = "sphereTestMinDistance",
        target_test_max_distance: NonNeg = "targetTestMaxDistance",
        target_test_min_distance: NonNeg = "targetTestMinDistance",
        sphere_test_number_of_closest_rays: Count31 = "sphereTestNumberOfClosestRays",
        sphere_test_distance_speed_mapping: Curve = "sphereTestDistanceSpeedMapping",
        sphere_test_mapping_ray_count: Curve = "sphereTestMappingRayCount",
        target_test_distance_mapping: Curve = "targetTestDistanceMapping",
    }
);
record!(
    /// `speedProfile`'s C leaves (`SIFCSSpeedProfile`; `sub_144800730`); its `angularVelocity` is schema 1's.
    SpeedProfile {
        angular_velocity_limiter: MotionLimiter = "angularVelocityLimiter",
        linear_velocity_limiter: MotionLimiter = "linearVelocityLimiter",
        positive_linear_time_to_full_speed: [NonNeg; 3] = "positiveLinearTimeToFullSpeed",
        negative_linear_time_to_full_speed: [NonNeg; 3] = "negativeLinearTimeToFullSpeed",
        core_off_rotation_modifier: RotationModifier = "coreOffRotationModifier",
        linear_acceleration_rotation_modifier: RotationModifier = "linearAccelerationRotationModifier",
        linear_speed_rotation_modifier: RotationModifier = "linearSpeedRotationModifier",
        power_assignment_rotation_modifier: RotationModifier = "powerAssignmentRotationModifier",
        proximity_assist: ProximityAssist = "proximityAssist",
    }
);
record!(
    /// `turbulenceParams.groundTurbulenceNoise` (`SIFCSNoiseParams`).
    Noise {
        frequencies: [NonNeg; 3] = "frequencies",
        hurst_index: NonNeg = "hurstIndex",
        multiplier: NonNeg = "multiplier",
        threshold: Signed = "threshold",
    }
);
record!(
    /// `turbulenceParams` (`SIFCSTurbulenceParams`).
    Turbulence {
        ground_turbulence_enabled: Flag = "groundTurbulenceEnabled",
        wind_speed_turbulence_enabled: Flag = "windSpeedTurbulenceEnabled",
        cloud_density_mapping: Curve = "cloudDensityMapping",
        wind_speed_mapping: Curve = "windSpeedMapping",
        cloud_density_turbulence_amplitude: NonNeg = "cloudDensityTurbulenceAmplitude",
        wind_speed_turbulence_amplitude: NonNeg = "windSpeedTurbulenceAmplitude",
        ground_turbulence_max_ang_acceleration: NonNeg = "groundTurbulenceMaxAngAcceleration",
        ground_turbulence_altitude_max: NonNeg = "groundTurbulenceAltitudeMax",
        ground_turbulence_altitude_min: NonNeg = "groundTurbulenceAltitudeMin",
        ground_turbulence_speed_max: NonNeg = "groundTurbulenceSpeedMax",
        ground_turbulence_speed_min: NonNeg = "groundTurbulenceSpeedMin",
        wind_speed_max: NonNeg = "windSpeedMax",
        wind_speed_min: NonNeg = "windSpeedMin",
        ground_turbulence_noise: Noise = "groundTurbulenceNoise",
    }
);
record!(
    /// The flight controller's `IFCSParams` U and C leaves (layout `StarCitizen.exe 4.10.201.48085 sub_1447ff5c0` and
    /// the members' layouts cited on each struct). DataCore declares `afterburnerNew` by value, so a schema-2 section carries
    /// it in schema 1's fields too.
    IfcsExt {
        afterburner: AfterburnerExt = "afterburner",
        afterburner_new: AfterburnerExt = "afterburnerNew",
        acceleration_data: AccelerationData = "accelerationData",
        positive_linear_scale: [NonNeg; 3] = "positiveLinearScale",
        negative_linear_scale: [NonNeg; 3] = "negativeLinearScale",
        positive_angular_scale: [NonNeg; 3] = "positiveAngularScale",
        negative_angular_scale: [NonNeg; 3] = "negativeAngularScale",
        linear_limiter_type: MotionLimiter = "linearLimiterType",
        pitch_yaw_limiter_type: MotionLimiter = "pitchYawLimiterType",
        linear_accel_decay: NonNeg = "linearAccelDecay",
        angular_accel_decay: NonNeg = "angularAccelDecay",
        jerk_profile: JerkProfile = "jerkProfile",
        scm_max_drag_multiplier: NonNeg = "scmMaxDragMultiplier",
        precision_landing_multiplier: NonNeg = "precisionLandingMultiplier",
        torque_imbalance_multiplier: NonNeg = "torqueImbalanceMultiplier",
        max_speed_precision_mode_full_proximity_assist: NonNeg = "maxSpeedPrecisionModeFullProximityAssist",
        max_speed_precision_mode_zero_proximity_assist: NonNeg = "maxSpeedPrecisionModeZeroProximityAssist",
        precision_min_distance: NonNeg = "precisionMinDistance",
        precision_max_distance: NonNeg = "precisionMaxDistance",
        precision_accel_curve: Curve = "precisionAccelCurve",
        /// −1 on the Golem: a sentinel whose meaning is not established.
        torque_distance_threshold: Signed = "torqueDistanceThreshold",
        thruster_types_for_angular_control: List<Flag> = "thrusterTypesForAngularControl",
        refresh_caches_on_landing_mode: Flag = "refreshCachesOnLandingMode",
        atmospheric_flight: AtmosphericFlight = "atmosphericFlightParams",
        damage_handling: DamageHandling = "damageHandling",
        formation_mode: FormationMode = "formationModeParams",
        fuel_usage: FuelUsage = "fuelUsageParams",
        no_fuel: NoFuel = "noFuelParams",
        no_fuel_legacy: NoFuelLegacy = "noFuelParamsLegacy",
        thruster_efficiency: ThrusterEfficiency = "thrusterEfficiencyParams",
        legacy_thruster_efficiency: ThrusterEfficiency = "legacyThrusterEfficiencyParams",
        part_damage: PartDamage = "partDamageParams",
        ifcs_core: CoreParams = "ifcsCoreParams",
        speed_profile: SpeedProfile = "speedProfile",
        turbulence: Turbulence = "turbulenceParams",
    }
);
record!(
    /// One `AeroSurface`'s C leaves (layout `sub_1447fc2b0`), in schema 1's surface order.
    SurfaceExt {
        detach_parent_part_name: Name = "detachParentPartName",
        flat_plate_surface: Flag = "flatPlateSurface",
        flat_plate_multiplier: NonNeg = "flatPlateMultiplier",
        min_lift: NonNeg = "minLift",
        lift_level_flight: NonNeg = "liftLevelFlight",
        negative_aoa_multiplier: NonNeg = "negativeAoAMultiplier",
        torque_multiplier: [NonNeg; 3] = "torqueMultiplier",
    }
);
record!(
    /// One gimbal axis (`ThrusterGimbalAxis`); its joint and animation names are not carried.
    GimbalAxis {
        angle_min: Signed = "angleMin",
        angle_max: Signed = "angleMax",
        speed: NonNeg = "speed",
        accel: NonNeg = "accel",
    }
);
record!(
    /// A thruster's `gimbal` (`ThrusterGimbal`).
    Gimbal {
        is_flex: Flag = "isFlex",
        pitch_axis: GimbalAxis = "pitchAxis",
        yaw_axis: GimbalAxis = "yawAxis",
    }
);
record!(
    /// One fitted thruster's `SCItemThrusterParams` C leaves (layout `sub_1447fd840`), in schema 1's thruster order.
    ThrusterExt {
        min_health_thrust_multiplier: NonNeg = "minHealthThrustMultiplier",
        no_fuel_threshold_ratio: NonNeg = "noFuelThresholdRatio",
        thruster_strength_smoothing: NonNeg = "thrusterStrengthSmoothing",
        fuel_burn_rate_per_10k_newton: NonNeg = "fuelBurnRatePer10KNewton",
        fuel_burn_rate_per_10k_newton_rn: NonNeg = "fuelBurnRatePer10KNewtonRN.standardResourceUnits",
        only_active_in_vtol: Flag = "onlyActiveInVTOL",
        ship_integrity_loss_modifier_curve: Curve = "shipIntegrityLossModifierCurve",
        gimbal: Gimbal = "gimbal",
    }
);

/// Flight schema 2's extension: the controller's leaves, then one entry per schema-1 aero surface and thruster, in
/// their order.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FlightExt {
    pub ifcs: IfcsExt,
    pub surfaces: List<SurfaceExt>,
    pub thrusters: List<ThrusterExt>,
}
impl FlightExt {
    /// Every leaf, with its path below its record: `IFCSParams.<path>`, `AeroSurface[i].<path>` and
    /// `SCItemThrusterParams[i].<path>`.
    pub fn visit(&self, f: &mut dyn FnMut(&str, Leaf<'_>)) {
        self.ifcs.visit("IFCSParams", f);
        for (i, s) in self.surfaces.0.iter().enumerate() {
            s.visit(&format!("AeroSurface[{i}]"), f);
        }
        for (i, t) in self.thrusters.0.iter().enumerate() {
            t.visit(&format!("SCItemThrusterParams[{i}]"), f);
        }
    }

    /// The decoder's checks on every leaf (§5.2's "Checked at decode" column): finite floating values under their
    /// sign rule, enumeration codes inside their table, at most 63 curve points with finite coordinates, integers in
    /// range. Flags are 0 or 1 by their codec; names are UTF-8 by theirs.
    pub fn validate(&self) -> Result<()> {
        let mut error = None;
        self.visit(&mut |path, leaf| {
            if error.is_some() {
                return;
            }
            let bad = |what: String| Some(format!("{path}: {what}"));
            let sign = |s: Sign, bits: &[u32]| {
                bits.iter().find(|&&b| !s.admits(b)).map(|b| format!("{} is not a {s:?} finite value", f32::from_bits(*b)))
            };
            error = match leaf {
                Leaf::Scalar(s, b) => sign(s, &[b]).and_then(bad),
                Leaf::Pair(s, b) => sign(s, &b).and_then(bad),
                Leaf::Triple(s, b) => sign(s, &b).and_then(bad),
                Leaf::Int(v, (lo, hi)) if !(lo..=hi).contains(&v) => bad(format!("{v} is outside {lo}..={hi}")),
                Leaf::Enum(table, code) if code as usize >= table.len() => {
                    bad(format!("code {code} is beyond its table of {}", table.len()))
                }
                Leaf::Curve(c) if c.points.0.len() > CURVE_POINTS_MAX => {
                    bad(format!("{} points, more than {CURVE_POINTS_MAX}", c.points.0.len()))
                }
                Leaf::Curve(c) => c
                    .points
                    .0
                    .iter()
                    .flatten()
                    .find(|v| !Sign::Signed.admits(v.0))
                    .and_then(|v| bad(format!("a point coordinate {} is not finite", v.value()))),
                _ => None,
            };
        });
        match error {
            Some(e) => bail!("flight schema 2 {e}"),
            None => Ok(()),
        }
    }
}

#[cfg(test)]
#[path = "ext_tests.rs"]
mod tests;
