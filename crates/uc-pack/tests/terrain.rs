//! The `terrain` section (WP-F3 §3, PR 2): round trip, the dimension and id contracts, interpreted values.
use uc_pack::terrain::{Projection, Terrain};
use uc_pack::world::{Field, Interpreted, Model, Provenance, Raw, Segment, SegmentKind, path_id};
use uc_pack::{Body, Bundle, Kind, Section};

fn seg(name: &str, occurrence: u32) -> Segment {
    Segment { kind: SegmentKind::Container, name: name.into(), occurrence }
}
fn terrain(body: Vec<Segment>) -> Terrain {
    let raw = |s: &str| Raw::parse_decimal(s).unwrap();
    Terrain {
        body,
        width: 4,
        height: 2,
        samples: vec![0, 1, 16_384, 65_535, 30_245, 21_969, 30_997, 7],
        negative_offset: Interpreted::new(Field::TerrainOffset, raw("0.25"), Model::Fraction, Provenance::Declared, 0)
            .unwrap(),
        scale_h: Interpreted::new(Field::TerrainScale, raw("4096"), Model::Metres, Provenance::Declared, 0).unwrap(),
        projection: Projection::N7ContainingTexel,
        projection_provenance: Provenance::Declared,
        projection_note: 1,
        notes: vec!["ALE tSphere".into(), "N7's projection, inferred".into()],
    }
}
fn hurston() -> Vec<Segment> {
    vec![seg("stantonsystem", 0), seg("OOC_Stanton", 0), seg("OOC_Stanton_1_Hurston", 0)]
}
fn section(t: Terrain) -> Bundle {
    Bundle::single(path_id(&t.body), Body::Terrain(t))
}
fn refused(t: Terrain, why: &str) {
    let e = section(t).encode().expect_err(why);
    println!("{why}: {e:#}");
}

#[test]
fn round_trips_with_its_kind_and_summary() {
    let b = section(terrain(hurston()));
    let (decoded, _) = Bundle::decode(&b.encode().unwrap()).unwrap();
    assert_eq!(decoded, b);
    assert_eq!(decoded.sections[0].body.kind(), Kind::Terrain);
    assert_eq!(Kind::Terrain.code(), 5);
    let Body::Terrain(t) = &decoded.sections[0].body else { unreachable!() };
    assert_eq!((t.negative_offset.si, t.scale_h.si), (250_000, 4_096_000_000));
    let summary = decoded.summary().unwrap();
    assert!(summary.starts_with("section=terrain schema=1 id=c13:stantonsystem@0;"), "{summary}");
    assert!(summary.contains(" size=4x2 samples=0..65535 negative_offset_ppm=250000 scale_h_um=4096000000"), "{summary}");
}

#[test]
fn the_id_is_the_body_paths_canonical_form() {
    // A name holding `/`, `:`, `@` and `;`, at occurrence 2, round-trips as its own id.
    let odd = vec![seg("sys", 0), seg("a/b:c@d;e", 2)];
    let b = section(terrain(odd.clone()));
    assert_eq!(b.sections[0].id, "c3:sys@0;c9:a/b:c@d;e@2;");
    assert_eq!(Bundle::decode(&b.encode().unwrap()).unwrap().0, b);
    // The formerly colliding pair encode to distinct ids, and each round-trips.
    let p = vec![seg("a", 1), seg("xy@16:abcdef", 2)];
    let q = vec![seg("a", 11), seg("xy", 1), seg("abcdef", 2)];
    assert_ne!(path_id(&p), path_id(&q));
    for path in [p, q] {
        let b = section(terrain(path));
        assert_eq!(Bundle::decode(&b.encode().unwrap()).unwrap().0, b);
    }
    // An id that is not the canonical form is refused on encode.
    let mut b = section(terrain(hurston()));
    b.sections[0].id = "Hurston".into();
    assert!(b.encode().is_err());
    // Two terrain sections for one body cannot share a bundle (one id per body).
    let two = Bundle {
        sections: vec![
            Section { id: path_id(&hurston()), body: Body::Terrain(terrain(hurston())) },
            Section { id: path_id(&hurston()), body: Body::Terrain(terrain(hurston())) },
        ],
    };
    assert!(two.encode().is_err());
}

#[test]
fn structural_refusals() {
    let mut t = terrain(hurston());
    t.samples.pop();
    refused(t, "dimensions that disagree with the sample count");
    let mut t = terrain(hurston());
    t.width = 0;
    t.samples.clear();
    refused(t, "a zero width");
    let mut t = terrain(hurston());
    t.width = (1 << 16) + 1;
    refused(t, "a side beyond 2^16");
    let mut t = terrain(vec![]);
    t.body.clear();
    let e = Bundle::single("", Body::Terrain(t)).encode();
    assert!(e.is_err(), "an empty body path");
    let mut t = terrain(hurston());
    t.projection_provenance = Provenance::Sourced;
    refused(t, "a sourced projection");
    let mut t = terrain(hurston());
    t.projection_note = 2;
    refused(t, "a projection note out of range");
    let mut t = terrain(hurston());
    t.negative_offset.model = Model::Metres;
    refused(t, "a wrong model for the offset");
    let mut t = terrain(hurston());
    t.negative_offset.si += 1;
    refused(t, "an offset si that disagrees with its raw value");
    let mut t = terrain(hurston());
    t.scale_h = Interpreted::new(Field::TerrainScale, Raw::parse_decimal("4096").unwrap(), Model::Metres, Provenance::Declared, 0)
        .unwrap();
    t.scale_h.raw = Some(Raw::parse_decimal("-1").unwrap());
    t.scale_h.si = -1_000_000;
    refused(t, "a negative scale");
    let mut t = terrain(hurston());
    t.notes.truncate(1);
    refused(t, "notes missing");
}
