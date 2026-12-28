//! The flight schema 2 inventory (WP-F5 §5.2 and Appendix A, which is this file's text): every path of the four record
//! types the client's flight model reads from a ship, each classified once.
//! - **S1:** in flight schema 1 (WP-F2), kept as schema 1 encodes it;
//! - **U:** new, used by the reference model's aerodynamics (WP-F5 §5.3);
//! - **C:** carried, unused (owner decision 2026-12-01);
//! - **X:** not carried, with its reason;
//! - **Z:** checked at extraction and not stored (an empty array, or the zero reference);
//! - **Container:** a struct the walk expands by the layout named in `ty`; a member whose declared type is a base
//!   (`*SBaseResourceUnit`) names the concrete layout every route record holds, and a record with another fails.
//!
//! Each entry gives its path below its record type's root, its class, its pack type (WP-F5 §5.2's table), the source
//! type the DataCore record schema declares at that path (as [`crate::SchemaField::ty`] spells it) and its unit or
//! reason. The archive test (`tests/flight_inventory.rs`) walks each record type's schema from its root and compares the
//! walk with these tables both ways; an always-on test compares the C and U rows with flight schema 2's own leaves.
//! Layouts are cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>` (WP-F5 §5.2).

/// A path's class.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Class {
    S1,
    U,
    C,
    X,
    Z,
    Container,
}

/// One inventory row.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    /// `.`-separated field names below the record type's root.
    pub path: &'static str,
    pub class: Class,
    /// The pack type of a U or C leaf (`Scalar(NonNeg)`, `Triple(NonNeg)`, `Curve`, …); schema 1's for an S1 leaf; the
    /// layout expanded for a container or a list of records; `—` for X and Z.
    pub ty: &'static str,
    /// The type the record schema declares at the path.
    pub source: &'static str,
    /// The unit as authored (inferred unless the law settles it), or the reason for X and Z.
    pub note: &'static str,
}

/// A record type the flight model reads, with its inventory.
#[derive(Clone, Copy, Debug)]
pub struct RecordType {
    /// The DataCore struct at the root.
    pub root: &'static str,
    pub entries: &'static [Entry],
}

const fn e(path: &'static str, class: Class, ty: &'static str, source: &'static str, note: &'static str) -> Entry {
    Entry { path, class, ty, source, note }
}
use Class::*;

const NN: &str = "Scalar(NonNeg)";
const SG: &str = "Scalar(Signed)";
const T3: &str = "Triple(NonNeg)";
const P2: &str = "Pair(NonNeg)";
const CURVE: &str = "Curve";
const FLAG: &str = "Flag";
const LIMITER: &str = "Enum(EMotionProcessorLimiterType)";
const CAP: &str = "Ref(CapacitorAssignmentInputOutputDef)";
const F1: &str = "schema 1 (WP-F2)";
const LIMITER_SRC: &str = "enum EMotionProcessorLimiterType";
const CAP_SRC: &str = "&CapacitorAssignmentInputOutputDef";

/// One `AfterburnerParams` member's rows (`sub_1447fcd20`), for `afterburner` and `afterburnerNew`.
macro_rules! afterburner {
    ($p:literal) => {
        [
            e($p, Container, "AfterburnerParams", "AfterburnerParams", "sub_1447fcd20"),
            e(concat!($p, ".afterburnAccelMultiplierPositive"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnAccelMultiplierNegative"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnLinSpeedMultiplierPositive"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnLinSpeedMultiplierNegative"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnLinTimeToFullAccelerationMultiplier"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnAngAccelMultiplier"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnAngVelocityMultiplier"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnAngTimeToFullAccelerationMultiplier"), S1, F1, "Vec3", "multiplier"),
            e(concat!($p, ".afterburnerAngCapacitorScaling"), C, FLAG, "Boolean", "—"),
            e(concat!($p, ".afterburnerAngCapacitorScalingCurve"), C, CURVE, "BezierCurve", "x, y as authored"),
            e(concat!($p, ".afterburnerRampMapping"), C, CURVE, "BezierCurve", "x, y as authored"),
            e(concat!($p, ".afterburnerCapacitorThresholdRatio"), C, NN, "Single", "capacitor units"),
            e(concat!($p, ".capacitorAfterburnerAngularCost"), C, NN, "Single", "capacitor units"),
            e(concat!($p, ".capacitorAfterburnerIdleCost"), C, NN, "Single", "capacitor units"),
            e(concat!($p, ".capacitorAfterburnerLinearCost"), C, NN, "Single", "capacitor units"),
            e(concat!($p, ".capacitorMax"), C, NN, "Single", "capacitor units"),
            e(concat!($p, ".capacitorRegenPerSec"), C, NN, "Single", "capacitor units per second"),
            e(concat!($p, ".afterburnerPreDelayTime"), C, NN, "Single", "s"),
            e(concat!($p, ".afterburnerRampDownTime"), C, NN, "Single", "s"),
            e(concat!($p, ".afterburnerRampUpTime"), C, NN, "Single", "s"),
            e(concat!($p, ".capacitorRegenDelayAfterUse"), C, NN, "Single", "s"),
            e(concat!($p, ".capacitorAssignmentInputOutputRegen"), C, CAP, CAP_SRC, "—"),
            e(concat!($p, ".capacitorAssignmentInputOutputRegenNavMode"), C, CAP, CAP_SRC, "—"),
            e(concat!($p, ".capacitorAssignmentInputOutputUsage"), C, CAP, CAP_SRC, "—"),
        ]
    };
}
macro_rules! rotation_modifier {
    ($p:literal) => {
        [
            e($p, Container, "SIFCSRotationRateModifier", "SIFCSRotationRateModifier", "sub_144800730"),
            e(concat!($p, ".enabled"), C, FLAG, "Boolean", "—"),
            e(concat!($p, ".mapping"), C, CURVE, "BezierCurve", "as authored"),
            e(concat!($p, ".smoothing"), C, NN, "Single", "as authored"),
        ]
    };
}
macro_rules! efficiency {
    ($p:literal) => {
        [
            e($p, Container, "SIFCSThrusterEfficiencyParams", "SIFCSThrusterEfficiencyParams", "sub_1447f8030"),
            e(concat!($p, ".atmosphericEfficiencyCurve"), C, CURVE, "BezierCurve", "as authored"),
            e(concat!($p, ".maxSupportedAtmosphericEfficiency"), C, NN, "Single", "ratio"),
        ]
    };
}
const AFTERBURNER: [Entry; 25] = afterburner!("afterburner");
const AFTERBURNER_NEW: [Entry; 25] = afterburner!("afterburnerNew");
const CORE_OFF: [Entry; 4] = rotation_modifier!("speedProfile.coreOffRotationModifier");
const LIN_ACCEL: [Entry; 4] = rotation_modifier!("speedProfile.linearAccelerationRotationModifier");
const LIN_SPEED: [Entry; 4] = rotation_modifier!("speedProfile.linearSpeedRotationModifier");
const POWER: [Entry; 4] = rotation_modifier!("speedProfile.powerAssignmentRotationModifier");
const EFFICIENCY: [Entry; 3] = efficiency!("thrusterEfficiencyParams");
const LEGACY_EFFICIENCY: [Entry; 3] = efficiency!("legacyThrusterEfficiencyParams");

const AERO: &str = "atmosphericFlightParams.aerodynamicsParams";
macro_rules! aero {
    ($f:literal) => {
        concat!("atmosphericFlightParams.aerodynamicsParams", $f)
    };
}

const IFCS_OWN: &[Entry] = &[
    e("modifiers", Z, "—", "&SIFCSModifiers", "the zero reference (all three ships); not walked"),
    e("modifiersLegacy", Z, "—", "&SIFCSModifiersLegacy", "the zero reference (all three ships); not walked"),
    e("intoxicationModifierRef", X, "—", "&IntoxicationIFCSModifierParams", "the pilot's state (an actor effect); not walked"),
    e("scmSpeed", S1, F1, "Single", "m/s"),
    e("boostSpeedForward", S1, F1, "Single", "m/s"),
    e("boostSpeedBackward", S1, F1, "Single", "m/s"),
    e("maxSpeed", S1, F1, "Single", "m/s"),
    e("maxAngularVelocity", S1, F1, "Vec3", "deg/s"),
    e("liftMultiplier", S1, F1, "Single", "multiplier"),
    e("dragMultiplier", S1, F1, "Single", "multiplier"),
    e("positiveLinearScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("negativeLinearScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("positiveAngularScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("negativeAngularScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("pitchYawLimiterType", C, LIMITER, LIMITER_SRC, "—"),
    e("linearLimiterType", C, LIMITER, LIMITER_SRC, "—"),
    e("linearAccelDecay", C, NN, "Single", "per second (inferred)"),
    e("angularAccelDecay", C, NN, "Single", "per second (inferred)"),
    e("torqueImbalanceMultiplier", C, NN, "Single", "multiplier"),
    e("scmMaxDragMultiplier", C, NN, "Single", "multiplier"),
    e("precisionLandingMultiplier", C, NN, "Single", "multiplier"),
    e("maxSpeedPrecisionModeFullProximityAssist", C, NN, "Single", "m/s"),
    e("maxSpeedPrecisionModeZeroProximityAssist", C, NN, "Single", "m/s"),
    e("precisionMinDistance", C, NN, "Single", "m"),
    e("precisionMaxDistance", C, NN, "Single", "m"),
    e("precisionAccelCurve", C, CURVE, "BezierCurve", "as authored"),
    e("torqueDistanceThreshold", C, SG, "Single", "m (−1 on the Golem and the Gladius, 3 on the C2: a sentinel, meaning not established)"),
    e("thrusterTypesForAngularControl", C, "List(Flag)", "[Boolean]", "—"),
    e("refreshCachesOnLandingMode", C, FLAG, "Boolean", "—"),
    e("thrusterImbalanceMessage", X, "—", "Locale", "a localisation key (interface)"),
    e("aeroSurfaces", C, "List(AeroSurface)", "[AeroSurface]", "each surface by the AeroSurface rows (sub_1447fc2b0)"),
    // speedProfile (sub_144800730)
    e("speedProfile", Container, "SIFCSSpeedProfile", "SIFCSSpeedProfile", "sub_144800730"),
    e("speedProfile.angularVelocity", S1, F1, "Vec3", "deg/s"),
    e("speedProfile.angularVelocityLimiter", C, LIMITER, LIMITER_SRC, "—"),
    e("speedProfile.linearVelocityLimiter", C, LIMITER, LIMITER_SRC, "—"),
    e("speedProfile.positiveLinearTimeToFullSpeed", C, T3, "Vec3", "s"),
    e("speedProfile.negativeLinearTimeToFullSpeed", C, T3, "Vec3", "s"),
    e("speedProfile.proximityAssist", Container, "SIFCSProximityAssistData", "SIFCSProximityAssistData", "sub_144800730"),
    e("speedProfile.proximityAssist.activationMappedRayRatioThreshold", C, NN, "Single", "ratio"),
    e("speedProfile.proximityAssist.activationTime", C, NN, "Single", "s"),
    e("speedProfile.proximityAssist.assignedSplineActivationTime", C, NN, "Single", "s"),
    e("speedProfile.proximityAssist.activationRotationSpeedThreshold", C, T3, "Vec3", "deg/s"),
    e("speedProfile.proximityAssist.activationSpeedThreshold", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.deactivationSpeedThreshold", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.assignedSplineMinSpeed", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.sphereTestMinSpeed", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.targetTestMinSpeed", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.targetTestSpeedThreshold", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.velocityTestMinSpeed", C, NN, "Single", "m/s"),
    e("speedProfile.proximityAssist.assignedSplineMinDistance", C, NN, "Single", "m"),
    e("speedProfile.proximityAssist.sphereTestMaxDistance", C, NN, "Single", "m"),
    e("speedProfile.proximityAssist.sphereTestMinDistance", C, NN, "Single", "m"),
    e("speedProfile.proximityAssist.targetTestMaxDistance", C, NN, "Single", "m"),
    e("speedProfile.proximityAssist.targetTestMinDistance", C, NN, "Single", "m"),
    e("speedProfile.proximityAssist.sphereTestNumberOfClosestRays", C, "Int(0..=2^31-1)", "Int32", "count"),
    e("speedProfile.proximityAssist.sphereTestDistanceSpeedMapping", C, CURVE, "BezierCurve", "as authored"),
    e("speedProfile.proximityAssist.sphereTestMappingRayCount", C, CURVE, "BezierCurve", "as authored"),
    e("speedProfile.proximityAssist.targetTestDistanceMapping", C, CURVE, "BezierCurve", "as authored"),
    e("speedProfile.proximityAssist.proximityAssistActiveMessage", X, "—", "Locale", "a localisation key (interface)"),
    // accelerationData (sub_1447fe990 for its scales)
    e("accelerationData", Container, "SIFCSAccelerationData", "SIFCSAccelerationData", "sub_1447ff5c0"),
    e("accelerationData.angularAccelerationLimiter", C, LIMITER, LIMITER_SRC, "—"),
    e("accelerationData.linearAccelerationLimiterDefault", C, LIMITER, LIMITER_SRC, "—"),
    e("accelerationData.angularThrustPowerAssignmentModifier", C, CURVE, "BezierCurve", "as authored"),
    e("accelerationData.linearThrustPowerAssignmentModifier", C, CURVE, "BezierCurve", "as authored"),
    e("accelerationData.positiveLinearScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("accelerationData.negativeLinearScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("accelerationData.positiveAngularScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    e("accelerationData.negativeAngularScale", C, T3, "Vec3", "multipliers (sub_1447fe990)"),
    // jerkProfile (sub_1447f8030)
    e("jerkProfile", Container, "SIFCSJerkProfile", "SIFCSJerkProfile", "sub_1447f8030"),
    e("jerkProfile.angAccelerationDecay", C, NN, "Single", "per second (inferred)"),
    e("jerkProfile.linAccelerationDecay", C, NN, "Single", "per second (inferred)"),
    e("jerkProfile.angJerkTime", C, T3, "Vec3", "s"),
    e("jerkProfile.linJerkTime", C, T3, "Vec3", "s"),
    // ifcsCoreParams (sub_1447f8030)
    e("ifcsCoreParams", Container, "SIFCSCoreParams", "SIFCSCoreParams", "sub_1447f8030"),
    e("ifcsCoreParams.bootWaitTime", C, NN, "Single", "s"),
    e("ifcsCoreParams.spoolUpTime", C, NN, "Single", "s"),
    e("ifcsCoreParams.stunThresholdGs", C, NN, "Single", "G"),
    // atmosphericFlightParams
    e("atmosphericFlightParams", Container, "AtmosphericFlightParams", "AtmosphericFlightParams", "a container"),
    e("atmosphericFlightParams.aerodynamicFXParams", Container, "AerodynamicFXParams", "AerodynamicFXParams", "visual effects"),
    e("atmosphericFlightParams.aerodynamicFXParams.aoaVapourTrailFXMaxGs", X, "—", "Single", "visual effects (F9)"),
    e("atmosphericFlightParams.aerodynamicFXParams.aoaVapourTrailFXStrength", X, "—", "Single", "visual effects (F9)"),
    e("atmosphericFlightParams.aerodynamicFXParams.machConeFXFalloff", X, "—", "Single", "visual effects (F9)"),
    e("atmosphericFlightParams.aerodynamicFXParams.machConeFXStart", X, "—", "Single", "visual effects (F9)"),
    e(AERO, Container, "AerodynamicsParams", "AerodynamicsParams", "sub_1447fc6a0; evaluated by sub_1447ebed0"),
    e(aero!(".baseDragCoefficient"), S1, F1, "Single", "coefficient (includes the area, §5.3)"),
    e(aero!(".baseLiftCoefficient"), S1, F1, "Single", "coefficient (includes the area, §5.3)"),
    e(aero!(".controlSurfaceMinLinSpeed"), S1, F1, "Single", "m/s"),
    e(aero!(".maxPitchLiftCoefficient"), U, NN, "Single", "m² (a coefficient that includes the area, §5.3)"),
    e(aero!(".maxYawLiftCoefficient"), U, NN, "Single", "m² (a coefficient that includes the area, §5.3)"),
    e(aero!(".maxPitchDragCoefficient"), U, NN, "Single", "m² (a coefficient that includes the area, §5.3)"),
    e(aero!(".maxYawDragCoefficient"), U, NN, "Single", "m² (a coefficient that includes the area, §5.3)"),
    e(aero!(".landingGearDragCoefficient"), U, NN, "Single", "m² (a coefficient that includes the area, §5.3)"),
    e(aero!(".liftInducedDragReductionFactor"), U, NN, "Single", "m (inferred from §5.3's law: k² is an area)"),
    e(aero!(".pitchLiftCoefficient"), U, CURVE, "BezierCurve", "x: normalised angle; y: fraction of the max"),
    e(aero!(".invertedPitchLiftCoefficient"), U, CURVE, "BezierCurve", "x: normalised angle; y: fraction of the max"),
    e(aero!(".yawLiftCoefficient"), U, CURVE, "BezierCurve", "x: normalised angle; y: fraction of the max"),
    e(aero!(".pitchDragCoefficient"), U, CURVE, "BezierCurve", "x: normalised angle; y: fraction of the max"),
    e(aero!(".yawDragCoefficient"), U, CURVE, "BezierCurve", "x: normalised angle; y: fraction of the max"),
    e(aero!(".stallSpeedModifier"), C, NN, "Single", "multiplier"),
    e(aero!(".maxInducedRollCoefficient"), C, NN, "Single", "coefficient"),
    e(aero!(".thrusterControlSurfaceMixRatioLerpTime"), C, NN, "Single", "s"),
    e(aero!(".angularThrustModifier"), C, T3, "Vec3", "as authored"),
    e(aero!(".linearThrustModifier"), C, T3, "Vec3", "as authored"),
    e(aero!(".stabilityTorqueDerivative"), C, T3, "Vec3", "as authored"),
    e(aero!(".dampingTorqueDerivative"), C, T3, "Vec3", "as authored"),
    e(aero!(".maxControlTorqueCoefficient"), C, T3, "Vec3", "as authored"),
    e(aero!(".torqueCoefficient"), C, CURVE, "BezierCurve", "as authored"),
    e(aero!(".yawInducedRollCoefficient"), C, CURVE, "BezierCurve", "as authored"),
    e(aero!(".turbulence"), Container, "STurbulenceParams", "STurbulenceParams", "a container"),
    e(aero!(".turbulence.groundTurbulenceEnabled"), C, FLAG, "Boolean", "—"),
    e(aero!(".turbulence.windTurbulenceEnabled"), C, FLAG, "Boolean", "—"),
    e(aero!(".turbulence.groundTurbulenceAltitudeMax"), C, NN, "Single", "m"),
    e(aero!(".turbulence.groundTurbulenceAltitudeMin"), C, NN, "Single", "m"),
    e(aero!(".turbulence.groundTurbulenceSpeedMax"), C, NN, "Single", "m/s"),
    e(aero!(".turbulence.groundTurbulenceSpeedMin"), C, NN, "Single", "m/s"),
    e(aero!(".turbulence.windTurbulenceSpeedMax"), C, NN, "Single", "m/s"),
    e(aero!(".turbulence.windTurbulenceSpeedMin"), C, NN, "Single", "m/s"),
    e(aero!(".turbulence.groundTurbulenceAmplitude"), C, NN, "Single", "as authored"),
    e(aero!(".turbulence.windTurbulenceAmplitude"), C, NN, "Single", "as authored"),
    e(aero!(".turbulence.windTurbulenceCloudDensityModifier"), C, NN, "Single", "as authored"),
    e(aero!(".surfaceAnimations"), Container, "SSurfaceAnimationParams", "SSurfaceAnimationParams", "presentation"),
    e(aero!(".surfaceAnimations.pitchAddRollVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e(aero!(".surfaceAnimations.pitchAddYawVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e(aero!(".surfaceAnimations.pitchMinusRollVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e(aero!(".surfaceAnimations.pitchMinusYawVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e(aero!(".surfaceAnimations.pitchVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e(aero!(".surfaceAnimations.rollVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e(aero!(".surfaceAnimations.yawVariable"), X, "—", "String", "an animation variable name (presentation)"),
    e("atmosphericFlightParams.commandControlParams", Container, "CommandControl", "CommandControl", "sub_1447f8030"),
    e("atmosphericFlightParams.commandControlParams.angularTrimLimits", C, P2, "Vec2", "deg"),
    e("atmosphericFlightParams.commandControlParams.angularTrimLimitsTransitionBuffer", C, NN, "Single", "deg"),
    e("atmosphericFlightParams.commandControlParams.gLimiterCurvePower", C, NN, "Single", "exponent"),
    e("atmosphericFlightParams.commandControlParams.maxAngularVelocityGoal", C, T3, "Vec3", "deg/s"),
    // authoredMotionLimits (sub_1447f8030)
    e("authoredMotionLimits", Container, "SIFCSAuthoredMotionLimits", "SIFCSAuthoredMotionLimits", "sub_1447f8030"),
    e("authoredMotionLimits.linearMaxAcceleration", S1, F1, "Single", "m/s²"),
    e("authoredMotionLimits.rotationMaxAcceleration", S1, F1, "Vec3", "deg/s²"),
    // damageHandling, formationModeParams, fuelUsageParams
    e("damageHandling", Container, "SIFCSDamageHandling", "SIFCSDamageHandling", "sub_1447ff5c0"),
    e("damageHandling.thrustThresholdAngNeg", C, T3, "Vec3", "as authored"),
    e("damageHandling.thrustThresholdAngPos", C, T3, "Vec3", "as authored"),
    e("damageHandling.thrustThresholdLinNeg", C, T3, "Vec3", "as authored"),
    e("damageHandling.thrustThresholdLinPos", C, T3, "Vec3", "as authored"),
    e("formationModeParams", Container, "SIFCSFormationModeParams", "SIFCSFormationModeParams", "sub_1447ff5c0"),
    e("formationModeParams.handoverTimeAngularControl", C, NN, "Single", "s"),
    e("formationModeParams.handoverTimeLinearControl", C, NN, "Single", "s"),
    e("formationModeParams.formationHudMessages", X, "—", "[Locale]", "localisation keys (interface)"),
    e("fuelUsageParams", Container, "SIFCSFuelUsageParams", "SIFCSFuelUsageParams", "sub_1447ff5c0"),
    e("fuelUsageParams.atmosphericCurveMultiplier", C, NN, "Single", "multiplier"),
    e("fuelUsageParams.noFuelThresholdRatio", C, NN, "Single", "ratio"),
    e("fuelUsageParams.atmosphericModifier", C, CURVE, "BezierCurve", "as authored"),
    e("fuelUsageParams.fuelCostPer10KNewton", Container, "SStandardResourceUnit", "*SBaseResourceUnit", "a polymorphic member"),
    e("fuelUsageParams.fuelCostPer10KNewton.standardResourceUnits", C, NN, "Single", "standard resource units per 10 kN"),
    e("fuelUsageParams.idleCost", Container, "SStandardResourceUnit", "*SBaseResourceUnit", "a polymorphic member"),
    e("fuelUsageParams.idleCost.standardResourceUnits", C, NN, "Single", "standard resource units (per second, inferred)"),
    // noFuelParams, noFuelParamsLegacy
    e("noFuelParams", Container, "SIFCSNoFuelParams", "SIFCSNoFuelParams", "sub_1447ff5c0"),
    e("noFuelParams.angularAccelerationModifier", C, NN, "Single", "multiplier"),
    e("noFuelParams.angularVelocityModifier", C, NN, "Single", "multiplier"),
    e("noFuelParams.linearAccelerationModifier", C, NN, "Single", "multiplier"),
    e("noFuelParamsLegacy", Container, "SIFCSNoFuelParamsLegacy", "SIFCSNoFuelParamsLegacy", "sub_1447ff5c0"),
    e("noFuelParamsLegacy.angularAccelerationModifier", C, NN, "Single", "multiplier"),
    e("noFuelParamsLegacy.angularVelocityModifier", C, NN, "Single", "multiplier"),
    e("noFuelParamsLegacy.linearAccelerationModifier", C, NN, "Single", "multiplier"),
    e("noFuelParamsLegacy.linearMaxSpeed", C, NN, "Single", "m/s"),
    // partDamageParams
    e("partDamageParams", Container, "SIFCSPartDamageParams", "SIFCSPartDamageParams", "sub_1447ff5c0"),
    e("partDamageParams.dragDecreaseCoefficient", C, NN, "Single", "as authored"),
    e("partDamageParams.liftDecreaseCoefficient", C, NN, "Single", "as authored"),
    e("partDamageParams.rollTorqueCoefficient", C, NN, "Single", "as authored"),
    e("partDamageParams.yawTorqueCoefficient", C, NN, "Single", "as authored"),
    e("partDamageParams.dragInfluenceMapping", C, CURVE, "BezierCurve", "as authored"),
    e("partDamageParams.liftInfluenceMapping", C, CURVE, "BezierCurve", "as authored"),
    // hudMessages
    e("hudMessages", Container, "SIFCSHudMessages", "SIFCSHudMessages", "interface"),
    e("hudMessages.coreBooting", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.coreOff", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.coreOnline", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.flightTestActive", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.gForceResistance", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.thrusterImbalance", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.thrustersOffline", X, "—", "Locale", "a localisation key (interface)"),
    e("hudMessages.coreOnlineTime", X, "—", "Single", "how long a HUD message shows (interface)"),
    e("hudMessages.gForceResistanceTime", X, "—", "Single", "how long a HUD message shows (interface)"),
    // turbulenceParams
    e("turbulenceParams", Container, "SIFCSTurbulenceParams", "SIFCSTurbulenceParams", "sub_1447ff5c0"),
    e("turbulenceParams.groundTurbulenceEnabled", C, FLAG, "Boolean", "—"),
    e("turbulenceParams.windSpeedTurbulenceEnabled", C, FLAG, "Boolean", "—"),
    e("turbulenceParams.cloudDensityMapping", C, CURVE, "BezierCurve", "as authored"),
    e("turbulenceParams.windSpeedMapping", C, CURVE, "BezierCurve", "as authored"),
    e("turbulenceParams.cloudDensityTurbulenceAmplitude", C, NN, "Single", "as authored"),
    e("turbulenceParams.windSpeedTurbulenceAmplitude", C, NN, "Single", "as authored"),
    e("turbulenceParams.groundTurbulenceMaxAngAcceleration", C, NN, "Single", "as authored"),
    e("turbulenceParams.groundTurbulenceAltitudeMax", C, NN, "Single", "m"),
    e("turbulenceParams.groundTurbulenceAltitudeMin", C, NN, "Single", "m"),
    e("turbulenceParams.groundTurbulenceSpeedMax", C, NN, "Single", "m/s"),
    e("turbulenceParams.groundTurbulenceSpeedMin", C, NN, "Single", "m/s"),
    e("turbulenceParams.windSpeedMax", C, NN, "Single", "m/s"),
    e("turbulenceParams.windSpeedMin", C, NN, "Single", "m/s"),
    e("turbulenceParams.groundTurbulenceNoise", Container, "SIFCSNoiseParams", "SIFCSNoiseParams", "a container"),
    e("turbulenceParams.groundTurbulenceNoise.frequencies", C, T3, "Vec3", "Hz (inferred)"),
    e("turbulenceParams.groundTurbulenceNoise.hurstIndex", C, NN, "Single", "dimensionless"),
    e("turbulenceParams.groundTurbulenceNoise.multiplier", C, NN, "Single", "dimensionless"),
    e("turbulenceParams.groundTurbulenceNoise.threshold", C, SG, "Single", "as authored"),
];

const fn concat_entries<const N: usize>(parts: &[&[Entry]]) -> [Entry; N] {
    let mut out = [e("", X, "", "", ""); N];
    let (mut i, mut k) = (0, 0);
    while i < parts.len() {
        let mut j = 0;
        while j < parts[i].len() {
            out[k] = parts[i][j];
            k += 1;
            j += 1;
        }
        i += 1;
    }
    assert!(k == N, "the inventory's parts and its length agree");
    out
}
const IFCS_LEN: usize = IFCS_OWN.len() + 2 * 25 + 4 * 4 + 2 * 3;
const IFCS_ALL: [Entry; IFCS_LEN] = concat_entries(&[
    IFCS_OWN,
    &AFTERBURNER,
    &AFTERBURNER_NEW,
    &CORE_OFF,
    &LIN_ACCEL,
    &LIN_SPEED,
    &POWER,
    &EFFICIENCY,
    &LEGACY_EFFICIENCY,
]);

/// The flight controller's `IFCSParams` (layout `sub_1447ff5c0` and the members cited per row).
pub const IFCS: RecordType = RecordType { root: "IFCSParams", entries: &IFCS_ALL };

/// Each of `IFCSParams.aeroSurfaces` (layout `sub_1447fc2b0`).
pub const AERO_SURFACE: RecordType = RecordType {
    root: "AeroSurface",
    entries: &[
        e("name", S1, F1, "String", "—"),
        e("size", S1, F1, "Vec2", "m"),
        e("offset", S1, F1, "Vec3", "m (pack frame)"),
        e("orientation", S1, F1, "Vec3", "deg, record order"),
        e("peakLift", S1, F1, "Single", "coefficient"),
        e("criticalAngle", S1, F1, "Single", "deg"),
        e("fullyStalledAngle", S1, F1, "Single", "deg"),
        e("transformParentPartName", S1, F1, "String", "—"),
        e("detachParentPartName", C, "Name", "String", "—"),
        e("flatPlateSurface", C, FLAG, "Boolean", "—"),
        e("flatPlateMultiplier", C, NN, "Single", "multiplier"),
        e("minLift", C, NN, "Single", "coefficient"),
        e("liftLevelFlight", C, NN, "Single", "coefficient"),
        e("negativeAoAMultiplier", C, NN, "Single", "multiplier"),
        e("torqueMultiplier", C, T3, "Vec3", "multipliers"),
    ],
};

/// Each fitted thruster's `SCItemThrusterParams` (layout `sub_1447fd840`).
pub const THRUSTER: RecordType = RecordType {
    root: "SCItemThrusterParams",
    entries: &[
        e("thrustCapacity", S1, F1, "Single", "N"),
        e("thrustCapacityNew", S1, F1, "Single", "N"),
        e("thrusterType", S1, F1, "enum EThrusterType", "group"),
        e("minHealthThrustMultiplier", C, NN, "Single", "multiplier"),
        e("noFuelThresholdRatio", C, NN, "Single", "ratio"),
        e("thrusterStrengthSmoothing", C, NN, "Single", "s (inferred)"),
        e("fuelBurnRatePer10KNewton", C, NN, "Single", "as authored (unit not established)"),
        e("fuelBurnRatePer10KNewtonRN", Container, "SStandardResourceUnit", "*SBaseResourceUnit", "the writer converts SMicroResourceUnit before checking this layout"),
        e("fuelBurnRatePer10KNewtonRN.standardResourceUnits", C, NN, "Single", "standard resource units per 10 kN"),
        e("onlyActiveInVTOL", C, FLAG, "Boolean", "—"),
        e("shipIntegrityLossModifierCurve", C, CURVE, "BezierCurve", "as authored"),
        e("gimbal", Container, "ThrusterGimbal", "ThrusterGimbal", "a container"),
        e("gimbal.isFlex", C, FLAG, "Boolean", "—"),
        e("gimbal.pitchAxis", Container, "ThrusterGimbalAxis", "ThrusterGimbalAxis", "a container"),
        e("gimbal.pitchAxis.angleMin", C, SG, "Single", "deg about the axis the field names (its frame not established)"),
        e("gimbal.pitchAxis.angleMax", C, SG, "Single", "deg about the axis the field names (its frame not established)"),
        e("gimbal.pitchAxis.speed", C, NN, "Single", "deg/s"),
        e("gimbal.pitchAxis.accel", C, NN, "Single", "deg/s²"),
        e("gimbal.pitchAxis.jointName", X, "—", "String", "a geometry joint name; the pack has no joints"),
        e("gimbal.pitchAxis.animation", X, "—", "String", "an animation name (presentation)"),
        e("gimbal.yawAxis", Container, "ThrusterGimbalAxis", "ThrusterGimbalAxis", "a container"),
        e("gimbal.yawAxis.angleMin", C, SG, "Single", "deg about the axis the field names (its frame not established)"),
        e("gimbal.yawAxis.angleMax", C, SG, "Single", "deg about the axis the field names (its frame not established)"),
        e("gimbal.yawAxis.speed", C, NN, "Single", "deg/s"),
        e("gimbal.yawAxis.accel", C, NN, "Single", "deg/s²"),
        e("gimbal.yawAxis.jointName", X, "—", "String", "a geometry joint name; the pack has no joints"),
        e("gimbal.yawAxis.animation", X, "—", "String", "an animation name (presentation)"),
        // Settled in PR 2 from the record schema (LIVE 4.10.201.48085): an array of ThrusterGimbalState, whose
        // members (`interactionState` ~SInteractionState, `gimbalParams` ThrusterGimbal) are not walked.
        e("gimbalInteractionStateOverrides", Z, "—", "[ThrusterGimbalState]", "empty (all three ships' thrusters); not walked"),
        e("thrusterAnimDriver", X, "—", "enum EThrusterAnimDriver", "presentation"),
        e("nozzleAnimation", X, "—", "String", "presentation"),
        e("automateBackwashSize", X, "—", "Boolean", "the exhaust's effect on the surroundings"),
        e("toggleThrusterBackwash", X, "—", "Boolean", "the exhaust's effect on the surroundings"),
        e("thrusterBackwashAfterburnerMultiplier", X, "—", "Single", "the exhaust's effect on the surroundings"),
        e("thrusterBackwashMaxDensity", X, "—", "Single", "the exhaust's effect on the surroundings"),
        e("thrusterBackwashMaxResistance", X, "—", "Single", "the exhaust's effect on the surroundings"),
        e("thrusterBackwashMaxSpeed", X, "—", "Single", "the exhaust's effect on the surroundings"),
        e("thrusterBackwashSize", X, "—", "Vec3", "the exhaust's effect on the surroundings"),
        e("signatureEmitterParams", Container, "SSCSignatureEmitterParams", "*SSCSignatureEmitterParams", "detection"),
        e("signatureEmitterParams.activeSignature", X, "—", "Single", "a detection signature, not motion"),
        e("signatureEmitterParams.fullDecayTime", X, "—", "Single", "a detection signature, not motion"),
    ],
};

/// `CapacitorAssignmentInputOutputDef`, referenced by the afterburner.
pub const CAPACITOR: RecordType = RecordType {
    root: "CapacitorAssignmentInputOutputDef",
    entries: &[e("inputOutputMapping", C, CURVE, "BezierCurve", "as authored")],
};

/// The four record types, in Appendix A's order.
pub const RECORD_TYPES: [RecordType; 4] = [IFCS, AERO_SURFACE, THRUSTER, CAPACITOR];

/// The prefix a record type's leaves carry in `FlightExt::visit` (`IFCSParams`, `AeroSurface[i]`, …).
pub fn visit_prefix(root: &str) -> &'static str {
    match root {
        "IFCSParams" => "IFCSParams",
        "AeroSurface" => "AeroSurface",
        "SCItemThrusterParams" => "SCItemThrusterParams",
        _ => "CapacitorAssignmentInputOutputDef",
    }
}

/// The record schema walk (WP-F5 §5.2's stopping rule) of one record type, compared with its inventory both ways:
/// starting at the root struct, every declared field must have a row whose source type is the declared one; X, Z and
/// leaf rows are terminal; a container row expands by the layout it names (the concrete type of a polymorphic member);
/// then every row must have been reached. `schema` gives a struct's declared fields (the session's
/// [`crate::Session::datacore_schema`], or a test's). Returns every disagreement, empty when they agree.
pub fn compare_schema(
    t: &RecordType,
    schema: &mut dyn FnMut(&str) -> anyhow::Result<Vec<crate::SchemaField>>,
) -> anyhow::Result<Vec<String>> {
    fn walk(
        t: &RecordType,
        layout: &str,
        prefix: &str,
        schema: &mut dyn FnMut(&str) -> anyhow::Result<Vec<crate::SchemaField>>,
        reached: &mut std::collections::BTreeSet<&'static str>,
        problems: &mut Vec<String>,
    ) -> anyhow::Result<()> {
        for f in schema(layout)? {
            let path = if prefix.is_empty() { f.name.clone() } else { format!("{prefix}.{}", f.name) };
            let Some(e) = t.entries.iter().find(|e| e.path == path) else {
                problems.push(format!("{}: {path} ({}) has no inventory row", t.root, f.ty));
                continue;
            };
            reached.insert(e.path);
            if e.source != f.ty {
                problems.push(format!("{}: {path} is declared {}, the inventory says {}", t.root, f.ty, e.source));
            }
            if e.class == Class::Container {
                walk(t, e.ty, &path, schema, reached, problems)?;
            }
        }
        Ok(())
    }
    let mut reached = std::collections::BTreeSet::new();
    let mut problems = Vec::new();
    walk(t, t.root, "", schema, &mut reached, &mut problems)?;
    for e in t.entries.iter().filter(|e| !reached.contains(e.path)) {
        problems.push(format!("{}: the row {} is not in the record schema", t.root, e.path));
    }
    Ok(problems)
}

/// One record's instance checked against its inventory (WP-F5 §5.2): every container a route record holds is the
/// layout its row names (a polymorphic member of another type fails; a null pointer is allowed), and every Z row's
/// constraint holds (the zero reference; an empty array). Returns every violation.
pub fn check_instance(t: &RecordType, record: &serde_json::Value) -> Vec<String> {
    let mut problems = Vec::new();
    for e in t.entries {
        // Rows below a null pointer are absent with it (its own row allows the null).
        let mut v = Some(record);
        let mut below_null = false;
        for key in e.path.split('.') {
            below_null |= v.is_some_and(|v| v.is_null());
            v = v.and_then(|v| v.get(key));
        }
        if below_null {
            continue;
        }
        let at = |what: String| format!("{}: {} {what}", t.root, e.path);
        match (e.class, v) {
            (Class::Container, Some(serde_json::Value::Null)) if e.source.starts_with('*') => {}
            (Class::Container, Some(o)) => {
                let ty = o.get("__type").and_then(|t| t.as_str()).unwrap_or("?");
                if ty != e.ty {
                    problems.push(at(format!("holds a {ty}, not the {} its row expands", e.ty)));
                }
            }
            (Class::Z, Some(serde_json::Value::String(g))) => {
                if !g.chars().all(|c| c == '0' || c == '-') {
                    problems.push(at(format!("is {g}, not the zero reference")));
                }
            }
            (Class::Z, Some(serde_json::Value::Array(a))) => {
                if !a.is_empty() {
                    problems.push(at(format!("holds {} elements, not none", a.len())));
                }
            }
            (Class::Z, other) => problems.push(at(format!("is {other:?}, not a reference or an array"))),
            (_, None) => problems.push(at("is missing".into())),
            _ => {}
        }
    }
    problems
}

#[cfg(test)]
#[path = "flight_inventory_tests.rs"]
mod tests;
