//! `pad-set`'s expected pad set and structural check on a synthetic hierarchy and pack (WP-F10 §6 step 7, §8): the
//! walk order and mount ids, attached and fixed pads, the authored pose composed through a child mount, and the check
//! refusing a missing, duplicated or unauthored pad and a pose shifted, yawed, rolled or scaled.
use super::*;
use std::collections::BTreeMap;
use uc_pack::{Body, Pack, Pose, Section};

/// An in-memory archive: manifests and SOC chunk texts by socpak.
#[derive(Default)]
struct Mem {
    manifests: BTreeMap<String, String>,
    socs: BTreeMap<String, Vec<(String, Vec<String>)>>,
}
impl Mem {
    fn manifest(mut self, socpak: &str, xml: &str) -> Self {
        self.manifests.insert(socpak.to_ascii_lowercase(), xml.into());
        self
    }
    fn soc(mut self, socpak: &str, xml: &str) -> Self {
        self.socs.entry(socpak.to_ascii_lowercase()).or_default().push(("x.soc".into(), vec![xml.into()]));
        self
    }
}
impl Tree for Mem {
    fn manifest_text(&self, socpak: &str) -> Result<String> {
        self.manifests.get(&socpak.to_ascii_lowercase()).cloned().with_context(|| format!("no manifest {socpak}"))
    }
    fn socs(&self, socpak: &str) -> Result<Vec<(String, Vec<String>)>> {
        Ok(self.socs.get(&socpak.to_ascii_lowercase()).cloned().unwrap_or_default())
    }
}
fn node(name: &str, path: &str, children: Vec<MountNode>) -> MountNode {
    MountNode { name: name.into(), path: path.into(), children }
}

/// Root `env` with two children `a` (which has a child `c`) and `b`: walk order env, a, c, b.
fn tree() -> MountNode {
    node("env", "d/env.socpak", vec![node("a", "d/a.socpak", vec![node("c", "d/c.socpak", vec![])]), node("b", "d/b.socpak", vec![])])
}
/// The root's fixed pad at Cry (1, 2, 3) yawed 90° about Cry z; `a` placed at Cry (10, 0, 0) with a fixed pad at its
/// origin; `b` with an attached pad; `c` at `a`'s origin with a fixed pad 1 m up.
fn archive() -> Mem {
    archive_with(r#"<C name="d/a.socpak"><ChildObjectContainers><Child name="d/c.socpak" pos="0,0,0" rot="1,0,0,0"/></ChildObjectContainers></C>"#)
}
/// As [`archive`], but `a`'s manifest does not list `c` (its placement is not given).
fn unplaced_archive() -> Mem {
    archive_with(r#"<C name="d/a.socpak"/>"#)
}
fn archive_with(a_manifest: &str) -> Mem {
    let yaw = "0.70710678118654757,0,0,0.70710678118654757";
    Mem::default()
        .manifest(
            "d/env.socpak",
            r#"<C name="d/env.socpak"><ChildObjectContainers><Child name="Data/d/A.socpak" pos="10,0,0" rot="1,0,0,0"/><Child name="d/b.socpak" pos="0,5,0" rot="1,0,0,0"/></ChildObjectContainers></C>"#,
        )
        .manifest("d/a.socpak", a_manifest)
        .soc(
            "d/env.socpak",
            &format!(r#"<Entities><Entity Name="p" EntityClass="LandingArea" EntityCryGUID="g-root" Pos="1,2,3" Rotate="{yaw}"/><Entity Name="o" EntityClass="Other" EntityCryGUID="x"/></Entities>"#),
        )
        .soc("d/a.socpak", r#"<Entities><Entity Name="p" EntityClass="LandingArea" EntityCryGUID="g-a"/></Entities>"#)
        .soc(
            "d/b.socpak",
            r#"<Entities><Entity Name="p" EntityClass="LandingArea" EntityCryGUID="g-b" ParentEntityCryGUID="h" AttachmentTarget="bone" Pos="9,9,9"/></Entities>"#,
        )
        .soc("d/c.socpak", r#"<Entities><Entity Name="p" EntityClass="LandingArea" EntityCryGUID="g-c" Pos="0,0,1"/></Entities>"#)
}

/// A pack transform from metres (pack basis) and the pack basis columns (unit vectors, metres).
fn transform(origin_m: [f64; 3], axes: [[f64; 3]; 3]) -> Transform {
    Transform {
        origin: origin_m.map(|c| (c * 1e3).round() as i32),
        axes: axes.map(|a| a.map(|c| (c * 1e6).round() as i32)),
    }
}
const I: [[f64; 3]; 3] = [[1., 0., 0.], [0., 1., 0.], [0., 0., 1.]];
fn pose(id: &str, kind: PoseKind, t: Transform) -> Pose {
    Pose { id: id.into(), kind, initial: t, motion: None, dimensions_mm: None }
}
/// The pack the writer would write for `archive()`: Cry (x, y, z) is pack (y, x, z); Cry yaw +90° about z maps Cry x to
/// Cry y, i.e. pack y to pack x, so the pack basis columns are (pack x → −y… ) computed as K R K⁻¹.
fn good_pack() -> Pack {
    // K R K⁻¹ for R = +90° about Cry z: Cry x→y, y→−x. Pack e_x = Cry e_y → Cry −e_x = pack −e_y; pack e_y = Cry e_x →
    // Cry e_y = pack e_x; pack e_z → e_z.
    let yawed = [[0., -1., 0.], [1., 0., 0.], [0., 0., 1.]];
    let mut p: Pack = serde_json::from_str(
        &std::fs::read_to_string(std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../uc-pack/fixtures/platform.json")).unwrap(),
    )
    .unwrap();
    p.poses.retain(|p| p.kind != PoseKind::Pad);
    p.poses.push(pose("interior/2:c", PoseKind::Frame, transform([0., 10., 0.], I)));
    p.poses.push(pose("interior/0:env/g-root", PoseKind::Pad, transform([2., 1., 3.], yawed)));
    p.poses.push(pose("interior/1:a/g-a", PoseKind::Pad, transform([0., 10., 0.], I)));
    p.poses.push(pose("interior/2:c/g-c", PoseKind::Pad, transform([0., 10., 1.], I)));
    p.poses.push(pose("interior/3:b/g-b", PoseKind::Pad, transform([7., 7., 7.], I)));
    p
}
fn bundle(p: Pack) -> Bundle {
    Bundle { sections: vec![Section { id: "d/env.socpak".into(), body: Body::Environment(p) }] }
}

#[test]
fn the_expected_set_follows_the_writers_walk() {
    let pads = expected(&archive(), &tree()).unwrap();
    let ids: Vec<String> = pads.iter().map(AuthoredPad::id).collect();
    assert_eq!(ids, ["interior/0:env/g-root", "interior/1:a/g-a", "interior/2:c/g-c", "interior/3:b/g-b"]);
    assert_eq!(pads.iter().map(|p| p.attached).collect::<Vec<_>>(), [false, false, false, true]);
    // The root pad, exact: Cry (1, 2, 3) m → pack (2, 1, 3) m in micrometres; the yaw conjugated by K.
    let root = pads[0].in_environment().unwrap().unwrap();
    assert_eq!(root.t, [2_000_000, 1_000_000, 3_000_000]);
    assert_eq!(root.q, uc_rules::placement::orientation("0.70710678118654757,0,0,0.70710678118654757").unwrap());
    // `a` through its Child element (same container across spellings): Cry (10, 0, 0) → pack (0, 10, 0); `c` through
    // `a`'s.
    assert_eq!(pads[1].in_environment().unwrap().unwrap().t, [0, 10_000_000, 0]);
    assert_eq!(pads[2].in_environment().unwrap().unwrap().t, [0, 10_000_000, 1_000_000]);
    // The line carries the pad's own authored pose in its mount's frame (`local=`, what the Unreal witness composes with
    // the observed mount) and, where the hierarchy gives it, the mount's placement (`mount=`).
    assert_eq!(pads[2].line().unwrap(), "interior/2:c g-c 0 local=0,0,1000000;0,0,0,1073741824 mount=0,10000000,0;0,0,0,1073741824");
    let root = pads[0].line().unwrap();
    assert!(root.starts_with("interior/0:env g-root 0 local=2000000,1000000,3000000;") && root.ends_with(" mount=0,0,0;0,0,0,1073741824"), "{root}");
    // Attached: no pose.
    assert_eq!(pads[3].line().unwrap(), "interior/3:b g-b 1");
    // Without `c`'s placement: its own pose only.
    let pads = expected(&unplaced_archive(), &tree()).unwrap();
    assert!(pads[2].mount_pose.is_none() && pads[2].local.unwrap().t == [0, 0, 1_000_000]);
    assert_eq!(pads[2].line().unwrap(), "interior/2:c g-c 0 local=0,0,1000000;0,0,0,1073741824");
}

#[test]
fn a_pad_on_a_mount_without_a_placement_is_not_witnessed() {
    // The pack's own frame is no reference (it is what is checked): such a pad fails, wherever that frame is.
    let pads = expected(&unplaced_archive(), &tree()).unwrap();
    for frame in [[0., 10., 0.], [0., 10.1, 0.], [5., 5., 5.]] {
        let mut p = good_pack();
        p.poses.iter_mut().find(|p| p.id == "interior/2:c" && p.kind == PoseKind::Frame).unwrap().initial = transform(frame, I);
        let f = check(&pads, &bundle(p));
        assert!(f.len() == 1 && f[0].contains("interior/2:c/g-c: not witnessed"), "{f:?}");
    }
}

#[test]
fn a_pack_as_authored_passes() {
    let pads = expected(&archive(), &tree()).unwrap();
    assert_eq!(check(&pads, &bundle(good_pack())), Vec::<String>::new());
}

#[test]
fn a_missing_duplicated_or_unauthored_pad_fails() {
    let pads = expected(&archive(), &tree()).unwrap();
    let mut p = good_pack();
    p.poses.retain(|p| p.id != "interior/3:b/g-b");
    let f = check(&pads, &bundle(p));
    assert!(f.len() == 1 && f[0].contains("interior/3:b/g-b: 0 Pad poses"), "{f:?}");
    // A duplicate (which the decoder permits) of an attached pad.
    let mut p = good_pack();
    let dup = p.poses.iter().find(|p| p.id == "interior/3:b/g-b").unwrap().clone();
    p.poses.push(dup);
    let f = check(&pads, &bundle(p));
    assert!(f.len() == 1 && f[0].contains("2 Pad poses"), "{f:?}");
    let mut p = good_pack();
    p.poses.push(pose("interior/0:env/g-stray", PoseKind::Pad, transform([0.; 3], I)));
    let f = check(&pads, &bundle(p));
    assert!(f.len() == 1 && f[0].contains("no LandingArea"), "{f:?}");
    // An empty expected set is valid with no Pad pose.
    let mut p = good_pack();
    p.poses.retain(|p| p.kind != PoseKind::Pad);
    assert!(check(&[], &bundle(p)).is_empty());
}

#[test]
fn a_perturbed_fixed_pad_fails() {
    let pads = expected(&archive(), &tree()).unwrap();
    let perturbed = |change: &dyn Fn(&mut Transform)| {
        let mut p = good_pack();
        change(&mut p.poses.iter_mut().find(|p| p.id == "interior/0:env/g-root").unwrap().initial);
        check(&pads, &bundle(p))
    };
    // 5 cm in plane.
    let f = perturbed(&|t| t.origin[0] += 50);
    assert!(f.iter().any(|m| m.contains("position")), "{f:?}");
    // 0.5° of yaw (about pack z) and of roll (about pack x).
    let rot = |axis: usize, deg: f64| {
        move |t: &mut Transform| {
            let (s, c) = deg.to_radians().sin_cos();
            let (i, j) = match axis {
                2 => (0, 1),
                _ => (1, 2),
            };
            for a in &mut t.axes {
                let (u, v) = (f64::from(a[i]), f64::from(a[j]));
                a[i] = (c * u - s * v).round() as i32;
                a[j] = (s * u + c * v).round() as i32;
            }
        }
    };
    let f = perturbed(&rot(2, 0.5));
    assert!(f.iter().any(|m| m.contains("orientation")), "{f:?}");
    let f = perturbed(&rot(0, 0.5));
    assert!(f.iter().any(|m| m.contains("orientation")), "{f:?}");
    // One basis column doubled: same orientation, its endpoint 1 m off.
    let f = perturbed(&|t| t.axes[1] = t.axes[1].map(|c| c * 2));
    assert!(f.len() == 1 && f[0].contains("+y unit-axis endpoint"), "{f:?}");
    // Attached pads are structural only: any pose passes.
    let mut p = good_pack();
    p.poses.iter_mut().find(|p| p.id == "interior/3:b/g-b").unwrap().initial = transform([100.; 3], I);
    assert!(check(&pads, &bundle(p)).is_empty());
    // A pad on a child mount, through the mount's placement the hierarchy gives: shifted 5 cm, it fails.
    let mut p = good_pack();
    p.poses.iter_mut().find(|p| p.id == "interior/2:c/g-c").unwrap().initial.origin[1] += 50;
    let f = check(&pads, &bundle(p));
    assert!(f.iter().any(|m| m.contains("interior/2:c/g-c: position")), "{f:?}");
}
