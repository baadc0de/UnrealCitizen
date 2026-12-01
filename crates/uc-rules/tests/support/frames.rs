//! Content frames for the integration tests, built the production way (WP-F3 review r3): a synthetic `world` section
//! whose frames the rules derive (`Content::new` → `bundle_frames`). World frame k is content frame k + 1; the first
//! is the system frame, a child of the root. Caller-given frames exist only in uc-rules' own unit tests.
use uc_pack::world::{Frame, FrameKind, Link, Provenance, Segment, World};
use uc_pack::{Body, Section};

/// One frame: its parent's index in the list (`None` only for the first), translation (µm) and bound environment.
pub struct F {
    pub parent: Option<u32>,
    pub translation_um: [i64; 3],
    pub environment: Option<&'static str>,
}
/// A world section of these frames, identity-oriented, each kind Declared.
pub fn world(frames: &[F]) -> Section {
    let w = World {
        frames: frames
            .iter()
            .enumerate()
            .map(|(i, f)| Frame {
                path: vec![Segment::container(format!("frame{i}"))],
                guid: String::new(),
                parent: f.parent,
                translation_um: f.translation_um,
                orientation: [0, 0, 0, 1 << 30],
                kind: if i == 0 { FrameKind::System } else { FrameKind::Station },
                kind_provenance: Provenance::Declared,
                environment: f.environment.map(str::to_owned),
                link: Link { factors: vec![Provenance::Declared], note: 0 },
                grid: None,
            })
            .collect(),
        collapsed: vec![],
        bodies: vec![],
        landing_areas: vec![],
        destinations: vec![],
        notes: vec!["a synthetic test frame".into()],
    };
    Section { id: "world".into(), body: Body::World(w) }
}
