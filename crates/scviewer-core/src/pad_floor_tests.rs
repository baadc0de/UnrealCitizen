//! The floor under a pad and the floor witness's verdict on synthetic SOC data (WP-F10 §6 step 1, owner decision
//! 2026-12-01): a level floor (drop 0), a recessed tile whose origin lies off the pad but whose bounds cover it (drop
//! 50 mm), a decal-like entity above the plane ignored, a deeper structure reported but not named, the pad-extent
//! fallback, no floor; and the verdict: the authored recess passes, a 3 cm discrepancy, another component or another
//! instance fails, as do a pad without a floor and a missing, doubled or stray trace.
use super::*;
use crate::pad_set::{MountNode, expected};

/// One socpak `d/env.socpak`: its SOC's CryXML text, its brushes and the geometry bounds.
#[derive(Default)]
struct Mem {
    xml: String,
    brushes: Vec<Brush>,
    bounds: BTreeMap<String, ([f64; 3], [f64; 3])>,
}
impl Tree for Mem {
    fn manifest_text(&self, _: &str) -> Result<String> {
        Ok(r#"<C name="d/env.socpak"/>"#.into())
    }
    fn socs(&self, _: &str) -> Result<Vec<(String, Vec<String>)>> {
        Ok(vec![("env.soc".into(), vec![self.xml.clone()])])
    }
}
impl Floors for Mem {
    fn brushes(&self, _: &str) -> Result<Vec<Brush>> {
        Ok(self.brushes.clone())
    }
    fn bounds(&self, geometry: &str) -> Result<std::result::Result<([f64; 3], [f64; 3]), String>> {
        Ok(self.bounds.get(geometry).copied().ok_or_else(|| format!("{geometry}: no mesh")))
    }
}
fn root() -> MountNode {
    MountNode { name: "env".into(), path: "d/env.socpak".into(), children: vec![] }
}
const PAD: &str = r#"<Entity Name="pad" EntityClass="LandingArea" EntityCryGUID="g-pad" Pos="0,0,0" Rotate="1,0,0,0"><PropertiesDataCore><LandingArea><dimensions x="10" y="12" z="5"/></LandingArea></PropertiesDataCore></Entity>"#;
/// A level brush in the Cry frame at `t`.
fn brush(id: &str, geometry: &str, t: [f64; 3]) -> Brush {
    Brush { id: id.into(), geometry: geometry.into(), cry: [[1., 0., 0.], [0., 1., 0.], [0., 0., 1.], t] }
}
/// A 4 × 2 m tile (Cry x ∈ [−4, 0], y ∈ [−1, 1]) whose top is at its origin: its origin 3 m along Cry x from the
/// pad's, its bounds still under the pad origin.
const TILE: &str = "objects/deck/tile_a.cgf";
const TILE_BOUNDS: ([f64; 3], [f64; 3]) = ([-4., -1., -1.6], [0., 1., 0.]);
fn mem(brushes: Vec<Brush>, entities: &str) -> Mem {
    let mut m = Mem { xml: format!("<Entities>{PAD}{entities}</Entities>"), brushes, ..Default::default() };
    m.bounds.insert(TILE.into(), TILE_BOUNDS);
    m.bounds.insert("objects/deck/structure.cgf".into(), ([-50., -50., -2.], [50., 50., 0.]));
    m.bounds.insert("objects/decal/logo.cgf".into(), ([-3., -3., 0.], [3., 3., 0.]));
    m
}
fn floors_of(m: &Mem) -> (Vec<AuthoredPad>, PadFloor) {
    let pads = expected(m, &root()).unwrap();
    let mut f = under_pads(m, m, &root(), &pads).unwrap();
    assert_eq!(f.len(), 1);
    (pads, f.remove(0))
}

#[test]
fn a_level_floor_has_drop_zero() {
    let (_, f) = floors_of(&mem(vec![brush("env.soc#0", TILE, [3., 0., 0.])], ""));
    assert_eq!(f.pad, "interior/0:env/g-pad");
    assert_eq!(f.drop_mm, Some(0.0));
    assert_eq!(f.floors.len(), 1);
    let tile = &f.floors[0];
    assert!(tile.named && tile.rule == Rule::Bounds && tile.id == "interior/0:env/env.soc#0", "{tile:?}");
    // Cry (3, 0, 0) m is pack (0, 3, 0) m.
    assert_eq!(tile.origin_um.map(|c| c.round() as i64), [0, 3_000_000, 0]);
    assert_eq!(f.token(), "floor_drop_mm=0.000");
    assert_eq!(
        f.lines(),
        ["floor interior/0:env/g-pad drop_mm=0.000 named=1 rule=bounds origin_um=0,3000000,0 geometry=objects/deck/tile_a.cgf id=interior/0:env/env.soc#0"]
    );
}

#[test]
fn a_recessed_tile_is_the_floor_with_drop_50_mm() {
    // The tile 5 cm down, a structure 0.5 m down under it (reported, not named), a decal-like entity 3.125 cm above
    // the plane (ignored), a tile beside the pad (its bounds miss the origin) and one 2 m down (beyond the search depth).
    let decal = r#"<Entity Name="logo" EntityCryGUID="g-logo" Pos="0,0,0.03125" Rotate="1,0,0,0"><PropertiesDataCore><EntityGeometryResource><Geometry><Geometry path="objects/decal/logo.cgf"/></Geometry></EntityGeometryResource></PropertiesDataCore></Entity>"#;
    let (_, f) = floors_of(&mem(
        vec![
            brush("env.soc#0", TILE, [3., 0., -0.05]),
            brush("env.soc#1", "objects/deck/structure.cgf", [0., 0., -0.5]),
            brush("env.soc#2", TILE, [3., 5., 0.]),
            brush("env.soc#3", TILE, [3., 0., -2.]),
        ],
        decal,
    ));
    assert!((f.drop_mm.unwrap() - 50.0).abs() < 1e-6, "{f:?}");
    let ids: Vec<(&str, bool)> = f.floors.iter().map(|x| (x.id.as_str(), x.named)).collect();
    assert_eq!(ids, [("interior/0:env/env.soc#0", true), ("interior/0:env/env.soc#1", false)]);
    assert!((f.floors[1].drop_mm - 500.0).abs() < 1e-6);
    assert_eq!(f.token(), "floor_drop_mm=50.000");
}

#[test]
fn a_decal_like_entity_above_the_plane_is_ignored() {
    // Only the decal, 3.125 cm above the plane, its bounds over the pad: no floor.
    let decal = r#"<Entity Name="logo" EntityCryGUID="g-logo" Pos="0,0,0.03125" Rotate="1,0,0,0"><PropertiesDataCore><EntityGeometryResource><Geometry><Geometry path="objects/decal/logo.cgf"/></Geometry></EntityGeometryResource></PropertiesDataCore></Entity>"#;
    let (_, f) = floors_of(&mem(vec![], decal));
    assert!(f.drop_mm.is_none() && f.floors.is_empty(), "{f:?}");
    // The same entity at the plane is a floor (entities count as placements, identified by their GUID).
    let (_, f) = floors_of(&mem(vec![], &decal.replace("0,0,0.03125", "0,0,0")));
    assert_eq!(f.drop_mm, Some(0.0));
    assert_eq!(f.floors[0].id, "interior/0:env/g-logo");
}

#[test]
fn no_floor_is_none() {
    let (_, f) = floors_of(&mem(vec![brush("env.soc#0", TILE, [3., 5., 0.]), brush("env.soc#1", TILE, [3., 0., -2.])], ""));
    assert!(f.drop_mm.is_none() && f.floors.is_empty(), "{f:?}");
    assert_eq!(f.token(), "floor_drop_mm=none");
}

#[test]
fn without_bounds_the_pad_extent_decides() {
    // No mesh bounds: the origin within the pad's dimensions (Cry 10 × 12 m about its origin) qualifies, one outside
    // does not.
    let (_, f) = floors_of(&mem(vec![brush("env.soc#0", "objects/deck/unknown.cgf", [4.9, 5.9, -0.05]), brush("env.soc#1", "objects/deck/unknown.cgf", [5.1, 0., 0.])], ""));
    assert_eq!(f.floors.len(), 1, "{f:?}");
    assert!(matches!(&f.floors[0].rule, Rule::PadExtent(why) if why.contains("no mesh")), "{f:?}");
    assert!(f.lines()[0].contains(" rule=pad-extent [objects/deck/unknown.cgf: no mesh] "), "{:?}", f.lines());
}

#[test]
fn geometry_names_match_the_importers_mesh_asset_tags() {
    assert!(same_geometry("Data/Objects/Deck/tile_a_LOD0.glb", "objects/deck/tile_a.cgf"));
    assert!(same_geometry("Data/Objects/Deck/tile_a_LOD2.glb", "Data\\objects\\deck\\TILE_A.cgf"));
    assert!(!same_geometry("Data/Objects/Deck/tile_b_LOD0.glb", "objects/deck/tile_a.cgf"));
    assert!(!same_geometry("Data/Objects/Other/tile_a_LOD0.glb", "objects/deck/tile_a.cgf"));
    assert!(!same_geometry("SCGameCollision", "objects/deck/tile_a.cgf"));
}

/// The recessed tile's floor, and a trace that hit `below_cm` below the plane on a component with `tags` whose hit
/// instance's origin is `placement_mm`.
fn recess() -> (Vec<AuthoredPad>, PadFloor) {
    floors_of(&mem(vec![brush("env.soc#0", TILE, [3., 0., -0.05]), brush("env.soc#1", "objects/deck/structure.cgf", [0., 0., -0.5])], ""))
}
fn trace(below_cm: f64, tags: &[&str], placement_mm: Option<[f64; 3]>) -> Trace {
    Trace {
        id: "interior/0:env/g-pad".into(),
        hit: true,
        below_plane_cm: below_cm,
        component: "Instanced_71".into(),
        tags: tags.iter().map(|t| t.to_string()).collect(),
        placement_mm,
    }
}
const TILE_TAGS: &[&str] = &["Data/Objects/deck/tile_a_LOD0.glb", "SCGameCollision"];
const TILE_ORIGIN_MM: [f64; 3] = [0., 3000., -50.];

#[test]
fn the_authored_recess_passes() {
    let (pads, f) = recess();
    let (lines, failures) = witness(&pads, &[f], &[trace(5.0, TILE_TAGS, Some(TILE_ORIGIN_MM))]);
    assert!(failures.is_empty(), "{failures:?}");
    assert_eq!(lines.len(), 1);
    assert!(
        lines[0].contains("expected_drop_mm=50.000 discrepancy_mm=+0.000 component=Instanced_71 placement=interior/0:env/env.soc#0 placement_offset_mm=0.000 pass=true"),
        "{lines:?}"
    );
    // Within the 2 cm tolerance either way, and the instance origin within 2 cm.
    let (_, failures) = witness(&pads, &[recess().1], &[trace(5.0 + 1.9, TILE_TAGS, Some([0., 3015., -50.]))]);
    assert!(failures.is_empty(), "{failures:?}");
}

#[test]
fn a_3_cm_discrepancy_against_the_expected_drop_fails() {
    let (pads, f) = recess();
    // The floor hit 8 cm below the plane where the authored floor is 5 cm below it.
    let (lines, failures) = witness(&pads, &[f.clone()], &[trace(8.0, TILE_TAGS, Some(TILE_ORIGIN_MM))]);
    assert!(failures.len() == 1 && failures[0].contains("+30.000 mm, limit 20 mm"), "{failures:?}");
    assert!(lines[0].ends_with("pass=false"), "{lines:?}");
    // At the pad plane (the old criterion's pass) where the authored floor is 5 cm below: 5 cm off, fails.
    let (_, failures) = witness(&pads, &[f.clone()], &[trace(0.0, TILE_TAGS, Some(TILE_ORIGIN_MM))]);
    assert!(failures.len() == 1 && failures[0].contains("-50.000 mm"), "{failures:?}");
    // A level floor hit 3 cm below the plane fails as before.
    let (pads, level) = floors_of(&mem(vec![brush("env.soc#0", TILE, [3., 0., 0.])], ""));
    let (_, failures) = witness(&pads, &[level], &[trace(3.0, TILE_TAGS, Some([0., 3000., 0.]))]);
    assert!(failures.len() == 1 && failures[0].contains("+30.000 mm"), "{failures:?}");
}

#[test]
fn the_hit_must_be_the_named_placement() {
    let (pads, f) = recess();
    // Right height, another geometry (the structure is a candidate but not named; a third mesh is neither).
    for tags in [&["Data/Objects/deck/structure_LOD0.glb"][..], &["Data/Objects/deck/other_LOD0.glb", "SCGameCollision"][..]] {
        let (_, failures) = witness(&pads, &[f.clone()], &[trace(5.0, tags, Some(TILE_ORIGIN_MM))]);
        assert!(failures.len() == 1 && failures[0].contains("none of the named floor placements"), "{tags:?} {failures:?}");
    }
    // The tile's geometry, but another instance (5 cm from the named placement's origin), or no instance origin.
    let (_, failures) = witness(&pads, &[f.clone()], &[trace(5.0, TILE_TAGS, Some([0., 3050., -50.]))]);
    assert!(failures.len() == 1 && failures[0].contains("50.000 mm from the named placement"), "{failures:?}");
    let (_, failures) = witness(&pads, &[f], &[trace(5.0, TILE_TAGS, None)]);
    assert!(failures.len() == 1 && failures[0].contains("no placement origin"), "{failures:?}");
}

#[test]
fn no_floor_a_missed_or_a_stray_trace_fails() {
    let (pads, none) = floors_of(&mem(vec![], ""));
    let (_, failures) = witness(&pads, &[none], &[trace(0.0, TILE_TAGS, Some(TILE_ORIGIN_MM))]);
    assert!(failures.len() == 1 && failures[0].contains("no authored floor found"), "{failures:?}");
    let (pads, f) = recess();
    let (_, failures) = witness(&pads, &[f.clone()], &[]);
    assert!(failures.len() == 1 && failures[0].contains("0 floor traces"), "{failures:?}");
    let t = trace(5.0, TILE_TAGS, Some(TILE_ORIGIN_MM));
    let (_, failures) = witness(&pads, &[f.clone()], &[t.clone(), t.clone()]);
    assert!(failures.len() == 1 && failures[0].contains("2 floor traces"), "{failures:?}");
    let mut miss = t.clone();
    miss.hit = false;
    let (_, failures) = witness(&pads, &[f.clone()], &[miss]);
    assert!(failures.iter().any(|m| m.contains("hit nothing")), "{failures:?}");
    let mut stray = t.clone();
    stray.id = "interior/0:env/g-other".into();
    let (_, failures) = witness(&pads, &[f], &[t, stray]);
    assert!(failures.len() == 1 && failures[0].contains("g-other: traced, but no expected fixed pad"), "{failures:?}");
}

#[test]
fn the_unreal_outcomes_parse() {
    let json = serde_json::json!({"pad_floor": [{"id": "interior/0:env/g-pad", "hit": true, "below_plane_cm": 5.0, "component": "Instanced_71",
        "tags": ["Data/Objects/deck/tile_a_LOD0.glb", "SCGameCollision"], "placement_mm": [0.0, 3000.0, -50.0]}]});
    let t = traces(&json).unwrap();
    assert_eq!(t.len(), 1);
    assert_eq!(t[0].placement_mm, Some(TILE_ORIGIN_MM));
    assert_eq!(t[0].tags.len(), 2);
    let (pads, f) = recess();
    assert!(witness(&pads, &[f], &t).1.is_empty());
}

/// Review r2: a placement coordinate that is not a finite number is refused, never matched as a NaN distance.
#[test]
fn a_malformed_placement_coordinate_is_refused() {
    for bad in [serde_json::json!([0.0, "x", -50.0]), serde_json::json!([0.0, 3000.0]), serde_json::json!("0,0,0")] {
        let json = serde_json::json!({"pad_floor": [{"id": "interior/0:env/g-pad", "hit": true, "below_plane_cm": 5.0,
            "component": "Instanced_71", "tags": ["Data/Objects/deck/tile_a_LOD0.glb"], "placement_mm": bad}]});
        assert!(traces(&json).is_err(), "{bad}");
    }
    // A trace built in code with a NaN origin fails the witness rather than passing it.
    let (pads, f) = recess();
    let json = serde_json::json!({"pad_floor": [{"id": "interior/0:env/g-pad", "hit": true, "below_plane_cm": 5.0,
        "component": "Instanced_71", "tags": ["Data/Objects/deck/tile_a_LOD0.glb"], "placement_mm": [0.0, 3000.0, -50.0]}]});
    let mut t = traces(&json).unwrap();
    t[0].placement_mm = Some([f64::NAN, 3000.0, -50.0]);
    assert!(!witness(&pads, &[f], &t).1.is_empty());
}
