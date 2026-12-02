//! The `interior` section's writer (WP-F8 §3.2), **in progress**: this module holds the parts PR 1 has implemented so far
//! — the grids — converted once (row F8-1, `crate::actor_data::convert`):
//! - a vehicle's grid: `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`; read by the client's grid code,
//!   `StarCitizen.exe 4.10.201.48085 sub_142785270`, `sub_142987550`): its gravity (record `(x, y, z)` → pack `(y, x, z)`,
//!   µm/s²) and `inheritGravity`, over the whole frame;
//! - an environment's grid: the container's own physics grid, **exactly as the world pack's extractor returns it**
//!   (`crate::world_pack::container_grid`, finding r10-5), a sphere refused (spherical grids are bodies').
//!
//! The aperture rows (the runtime's door classification, clip timings, playable ends, locks and origins), lifts, sensors,
//! door links, ladders and seats are not extracted yet: see WP-F8's design review, the PR 1 implementation row.
use crate::Session;
use crate::actor_data::convert;
use anyhow::{Context, Result, bail};
use serde_json::Value as J;
use uc_pack::interior::{Grid, GridBox};

/// A vehicle's grid from its `EntityClassDefinition` record.
pub fn vehicle_grid(record: &J) -> Result<Grid> {
    let name = record["__record_name"].as_str().unwrap_or("?").to_owned();
    let vehicle = record["Components"]
        .as_array()
        .and_then(|c| c.iter().find(|c| c["__type"] == "VehicleComponentParams"))
        .with_context(|| format!("{name}: no VehicleComponentParams"))?;
    let ctx = format!("{name}.VehicleComponentParams.physicsGrid");
    let grid = vehicle.get("physicsGrid").filter(|g| !g.is_null()).with_context(|| format!("{ctx}: missing"))?;
    let g = |axis: &str| -> Result<i64> {
        let v = grid["gravity"][axis].as_f64().with_context(|| format!("{ctx}.gravity.{axis} is not a number"))?;
        convert::exact(v, 6, &format!("{ctx}.gravity.{axis}"))
    };
    let inherit = grid["inheritGravity"].as_bool().with_context(|| format!("{ctx}.inheritGravity is not a boolean"))?;
    Ok(Grid { gravity_um_s2: [g("y")?, g("x")?, g("z")?], inherit, extent: None })
}

/// An environment's grid as the world pack's extractor returns it: whole frame or box, a sphere refused; `None` without one.
pub fn environment_grid(session: &Session, socpak: &str) -> Result<Option<Grid>> {
    let Some(g) = crate::world_pack::container_grid(session, socpak)? else { return Ok(None) };
    from_world_grid(&g, socpak).map(Some)
}

/// The `interior` grid of a world-pack grid: the same values, unconverted; a sphere refused by name.
pub fn from_world_grid(g: &uc_pack::world::Grid, what: &str) -> Result<Grid> {
    let extent = match g.extent {
        uc_pack::world::Extent::WholeFrame => None,
        uc_pack::world::Extent::Box { min_um, max_um } => Some(GridBox { min_um, max_um }),
        uc_pack::world::Extent::Sphere { radius_um } => {
            bail!("{what}: its grid is a sphere (radius {radius_um} µm); an environment's interior grid is a whole frame or a box")
        }
    };
    Ok(Grid { gravity_um_s2: g.gravity_um_s2, inherit: g.inherit_gravity, extent })
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn a_vehicle_grid_is_converted_once_into_the_pack_basis() {
        // The C2's record: (0, 0, −9.8100004196167) m/s², not inheriting.
        let r = json!({ "__record_name": "EntityClassDefinition.Ship", "Components": [{ "__type": "VehicleComponentParams",
            "physicsGrid": { "gravity": { "x": 0.5, "y": -1.25, "z": -9.8100004196167 }, "inheritGravity": false } }] });
        let g = vehicle_grid(&r).unwrap();
        assert_eq!(g.gravity_um_s2, [-1_250_000, 500_000, -9_810_000]);
        assert!(!g.inherit && g.extent.is_none());
        let none = json!({ "__record_name": "x", "Components": [{ "__type": "VehicleComponentParams" }] });
        assert!(format!("{:#}", vehicle_grid(&none).unwrap_err()).contains("physicsGrid: missing"));
    }

    #[test]
    fn an_environment_grid_keeps_the_extractors_values_and_refuses_a_sphere() {
        use uc_pack::world::{Extent, Grid as W, Provenance};
        let w = |extent| W { id: "g".into(), gravity_um_s2: [0, 0, -9_810_000], inherit_gravity: false, extent, extent_provenance: Provenance::Sourced, note: 0 };
        let b = from_world_grid(&w(Extent::Box { min_um: [250, 0, 0], max_um: [3_000_750, 1_001_000, 5] }), "e").unwrap();
        assert_eq!(b.extent, Some(GridBox { min_um: [250, 0, 0], max_um: [3_000_750, 1_001_000, 5] }));
        assert_eq!(from_world_grid(&w(Extent::WholeFrame), "e").unwrap().extent, None);
        let e = from_world_grid(&w(Extent::Sphere { radius_um: 7 }), "env.socpak").unwrap_err().to_string();
        assert!(e.contains("env.socpak: its grid is a sphere"), "{e}");
    }
}
