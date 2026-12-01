//! A body's world-schema-2 atmosphere fields from their archive inputs (WP-F5 §4.2–4.3), archive-free: the state
//! template's pressure and temperature (DataCore `f32`s), the ALE's `AtmoHeight` text (a decimal), and
//! `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation`, selected from the pivot's own override when
//! it sets the field, else from the pivot's entity class. `scviewer-core::world_pack` reads the archive and calls these;
//! `uc-conformance`'s world witness runs them on synthetic inputs on Windows and Linux (code review r6).
use anyhow::{Context, Result, bail, ensure};
use serde_json::Value;
use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw};

use crate::{Element, attr, child};

/// The component type whose `Atmosphere.PressureLinearFalloffInterpolation` WP-F5 §4.2 reads: matched by the
/// component's declared `__type`, never by an asset name.
pub const PROCEDURAL_PARAMS: &str = "ProceduralEntityParams";
const FALLOFF: &str = "PressureLinearFalloffInterpolation";

/// A DataCore `f32` as JSON gives it (the exact `f64` of the float): its raw bits; any other number is refused.
pub fn datacore_f32(v: &Value, what: &str) -> Result<Raw> {
    let x = v.as_f64().with_context(|| format!("{what}: not a number"))?;
    let f = x as f32;
    ensure!(f.is_finite() && f64::from(f) == x, "{what}: {x} is not a DataCore f32");
    Ok(Raw::F32 { bits: f.to_bits() })
}

/// Which input the falloff came from (WP-F5 §4.3).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FalloffSource {
    /// The pivot's own component override.
    Override,
    /// The pivot's entity class (its `EntityClassGUID`'s record).
    Class,
}
impl FalloffSource {
    pub fn name(self) -> &'static str {
        match self {
            FalloffSource::Override => "override",
            FalloffSource::Class => "class",
        }
    }
}

/// The selected falloff: its raw `F32`, its source, and the source described for the provenance note.
#[derive(Clone, Debug, PartialEq)]
pub struct Falloff {
    pub raw: Raw,
    pub source: FalloffSource,
    pub described: String,
}

/// The pivot's `PressureLinearFalloffInterpolation`: its own `ProceduralEntityParams` override when that sets the
/// field (the attribute text, an `f32`), else its entity class's, the record `record` returns for the pivot's
/// `EntityClassGUID` (exactly one `ProceduralEntityParams` component, a DataCore `f32`). `what` names the pivot.
pub fn pressure_falloff(pivot: &Element, what: &str, record: &dyn Fn(&str) -> Result<Value>) -> Result<Falloff> {
    let components: Vec<&Element> = pivot
        .children_named("PropertiesDataCore")
        .flat_map(|p| p.children.iter())
        .filter(|c| c.attr("__type") == Some(PROCEDURAL_PARAMS))
        .collect();
    ensure!(components.len() <= 1, "{what}: several {PROCEDURAL_PARAMS} components");
    if let Some(c) = components.first()
        && let Some(atmosphere) = child(c, "Atmosphere")
        && let Some(text) = atmosphere.attr(FALLOFF)
    {
        let v: f32 = text.trim().parse().with_context(|| format!("{what}: {FALLOFF} {text:?} is not a float"))?;
        ensure!(v.is_finite(), "{what}: {FALLOFF} is not finite");
        return Ok(Falloff {
            raw: Raw::F32 { bits: v.to_bits() },
            source: FalloffSource::Override,
            described: format!("{what} PropertiesDataCore/{} ({PROCEDURAL_PARAMS}) Atmosphere@{FALLOFF}: the pivot's override", c.tag),
        });
    }
    let class = attr(pivot, "EntityClassGUID")?;
    let record = record(class)?;
    let name = record["__record_name"].as_str().unwrap_or_default().to_owned();
    let found: Vec<&Value> = record["Components"]
        .as_array()
        .with_context(|| format!("{name} ({class}): no Components"))?
        .iter()
        .filter(|c| c["__type"] == PROCEDURAL_PARAMS)
        .collect();
    let [params] = found.as_slice() else { bail!("{name} ({class}): not exactly one {PROCEDURAL_PARAMS} component") };
    let raw = datacore_f32(&params["Atmosphere"][FALLOFF], FALLOFF).with_context(|| format!("{name} ({class})"))?;
    Ok(Falloff {
        raw,
        source: FalloffSource::Class,
        described: format!(
            "{name} ({class}) Components[{PROCEDURAL_PARAMS}].Atmosphere.{FALLOFF}: the pivot's entity class ({what} sets no override)"
        ),
    })
}

/// The provenance notes of the four fields, added by the caller to its note table.
#[derive(Clone, Copy, Debug)]
pub struct AtmosphereNotes {
    pub pressure: u16,
    pub temperature: u16,
    pub falloff: u16,
    pub height: u16,
}

/// The four schema-2 atmosphere fields of a body, all Sourced.
#[derive(Clone, Debug, PartialEq)]
pub struct AtmosphereFields {
    /// `state.pressure` (`F32`), atmospheres (101,325 Pa).
    pub surface_pressure: Interpreted,
    /// `state.temperature` (`F32`), kelvin.
    pub base_temperature: Interpreted,
    /// The selected falloff (`F32`), a fraction.
    pub pressure_linear_falloff: Interpreted,
    /// The ALE's `AtmoHeight` (a decimal), kilometres.
    pub atmosphere_height: Interpreted,
}

/// The fields from the state template record (`state.pressure`, `state.temperature`), the `AtmoHeight` text and the
/// selected falloff, with their models (WP-F5 §4.3).
pub fn atmosphere_fields(state: &Value, height: &str, falloff: Raw, notes: AtmosphereNotes) -> Result<AtmosphereFields> {
    let sourced = |field, raw, model, note| Interpreted::new(field, raw, model, Provenance::Sourced, note);
    Ok(AtmosphereFields {
        surface_pressure: sourced(
            Field::SurfacePressure,
            datacore_f32(&state["state"]["pressure"], "pressure")?,
            Model::Atmospheres,
            notes.pressure,
        )?,
        base_temperature: sourced(
            Field::BaseTemperature,
            datacore_f32(&state["state"]["temperature"], "temperature")?,
            Model::Kelvin,
            notes.temperature,
        )?,
        pressure_linear_falloff: sourced(Field::PressureLinearFalloff, falloff, Model::Fraction, notes.falloff)?,
        atmosphere_height: sourced(Field::AtmosphereHeight, Raw::parse_decimal(height)?, Model::Kilometres, notes.height)?,
    })
}
