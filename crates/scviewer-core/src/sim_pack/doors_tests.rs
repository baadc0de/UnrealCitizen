//! WP-F8 §10 PR 1's writer fixtures for the door rules (synthetic catalogs and rigs, no archive): the door predicate's
//! two branches and the joint stage, the effective speed and the binary32 composed rate, the signed endpoints, timing over
//! several rigs, complete outcomes over scope components, what one aperture row can represent (rounds 38–41), and the
//! door ticks against the runtime's frame advance.
use super::*;

const UP: [f64; 4] = [0., 0., 0., 1.];
const TURNED: [f64; 4] = [0., 0., 1., 0.];

fn channel(own_last: u32, own_fps: u32, first: [f64; 4], last: [f64; 4]) -> Channel {
    Channel {
        source_path: "door.cga".into(),
        rotation: Some((first, last)),
        position: None,
        own_last,
        own_fps,
        anchor: None,
        name: String::new(),
        keyed: true,
        valid: true,
    }
}
fn frag(fragment: &str, tags: &[&str], scopes: &[&str], speed: f32, key: &str, clip: &str) -> Frag {
    Frag {
        fragment: fragment.into(),
        key: key.into(),
        weight: 1.,
        tags: vec![],
        frag_tags: tags.iter().map(|s| s.to_string()).collect(),
        scopes: scopes.iter().map(|s| s.to_string()).collect(),
        contexts: vec![],
        speed,
        animations: vec![clip.into()],
        joints: vec![],
        manual: false,
    }
}
/// A clip of `last` frames at `fps` keying `bones` from UP to TURNED (`last_value` overrides the end value), of the
/// vehicle `ship` or of one of its items.
fn clip(name: &str, owner: &str, fps: u32, last: u32, frags: Vec<Frag>, bones: &[(&str, u32)]) -> Clip {
    Clip {
        entry: 0,
        name: name.into(),
        owner: owner.into(),
        items: if owner == "ship" { vec![] } else { vec![owner.into()] },
        receiver_ports: vec![],
        fps,
        last_frame: last,
        frags,
        channels: bones.iter().map(|(b, own)| (bucket(b), vec![Channel { name: b.to_string(), ..channel(*own, fps, UP, TURNED) }])).collect(),
        cyclic: false,
    }
}
fn rig(id: &str, owner: &str, nodes: &[&str], door: Option<DoorRecord>) -> Rig {
    Rig {
        id: id.into(),
        owner: owner.into(),
        loadout_port: None,
        mesh: format!("{owner}.glb"),
        context: "Self".into(),
        nodes: nodes.iter().map(|s| s.to_string()).collect(),
        animate: vec![true; nodes.len()],
        door,
        origin_mm: [0; 3],
        bind: vec![Default::default(); nodes.len()],
    }
}
fn record(transition: Option<&str>, speed: Option<f32>) -> DoorRecord {
    DoorRecord { speed, transition_tag: transition.map(str::to_owned), open_tag: None, close_tag: None, is_opened: Some(false), is_locked: Some(false) }
}

#[test]
fn a_clip_at_one_port_does_not_bind_an_identical_rig_at_another_port() {
    let mut left = rig("left", "door", &["leaf"], None);
    left.loadout_port = Some("bay/left".into());
    let mut right = left.clone();
    right.loadout_port = Some("bay/right".into());
    let name = "item_left__open";
    let mut open = clip(name, "door", 30, 30, vec![], &[("leaf", 30)]);
    open.receiver_ports = vec!["bay/left".into()];
    let mut cat = Catalog { clips: vec![open] };
    assert!(cat.binds(0, &left));
    assert_eq!(cat.binding(0, &left).len(), 1);
    assert!(!cat.binds(0, &right));
    assert!(cat.binding(0, &right).is_empty());
    cat.clips[0].receiver_ports.push("bay/right".into());
    assert!(cat.binds(0, &right));
}
#[test]
fn a_rig_plays_its_own_clips_else_the_vehicles_and_never_another_items() {
    // Three parts with the same node names, as a docking connector, a locker and a hatch without a clip of its own.
    let pair = |owner: &str| {
        ["Open", "Close"].map(|tag| clip(&format!("{owner}_{tag}"), owner, 30, 30, vec![frag("F", &[tag], &["S"], 1., &format!("{owner}{tag}"), &format!("{owner}_{tag}"))], &[("leaf", 30)]))
    };
    let rigs = [rig("connector", "Data/Objects/Connector.cga", &["leaf"], None), rig("locker", "locker", &["leaf"], None), rig("hatch", "hatch", &["leaf"], None)];
    let played = |cat: &Catalog, rig: usize| -> Vec<String> {
        cat.options("F", "Open", &rigs[rig], 1.).iter().flat_map(|o| o.clips.keys().map(|c| cat.clips[*c].name.clone())).collect()
    };
    let items = [pair("objects\\connector.cga"), pair("locker")].concat();
    let cat = Catalog { clips: items.clone() };
    assert_eq!(played(&cat, 0), ["objects\\connector.cga_Open"]);
    assert_eq!(played(&cat, 1), ["locker_Open"]);
    assert!(played(&cat, 2).is_empty());
    assert_eq!(collect_doors(&cat, &rigs).iter().map(|d| d.rig).collect::<Vec<_>>(), [0, 1], "the hatch is no door");
    // The vehicle's own clips are for every part; a part with its own keeps those.
    let cat = Catalog { clips: [items, pair("ship").to_vec()].concat() };
    assert_eq!(played(&cat, 1), ["locker_Open"]);
    assert_eq!(played(&cat, 2), ["ship_Open"]);
    assert_eq!(collect_doors(&cat, &rigs).len(), 3);
    // One that the vehicle orders but only two parts bring is for those.
    let mut shared = pair("ship");
    for clip in &mut shared {
        clip.items = vec!["objects\\connector.cga".into(), "hatch".into()];
    }
    let cat = Catalog { clips: shared.to_vec() };
    assert_eq!([0, 1, 2].map(|rig| played(&cat, rig).len()), [1, 0, 1]);
}
#[test]
fn a_clip_is_the_vehicles_or_the_items_that_its_sidecar_names() {
    let of = |field: &str, value: J| {
        let clip = Catalog::clip(&serde_json::json!({ "name": "c" }), &serde_json::json!({ "fps": 30, "frame_count": 1, field: value }), "ship").unwrap();
        (clip.owner, clip.items)
    };
    assert_eq!(of("owner_entity", J::Null), ("ship".into(), vec![]));
    assert_eq!(of("owner_entity", "Ship".into()), ("Ship".into(), vec![]));
    assert_eq!(of("owner_entity", "locker".into()), ("locker".into(), vec!["locker".into()]));
    assert_eq!(of("receiver_entities", serde_json::json!(["pilot", "copilot"])), ("ship".into(), vec!["pilot".into(), "copilot".into()]));
}
fn unit(fragment: &str, rigs: Vec<usize>, bones: &[&str]) -> Unit {
    let set: BTreeSet<String> = bones.iter().map(|s| s.to_string()).collect();
    Unit { id: "door".into(), fragment: fragment.into(), bones: rigs.iter().map(|r| (*r, set.clone())).collect(), rigs }
}
fn run(clips: Vec<Clip>, rigs: &[Rig], u: &Unit) -> Result<Option<Door>> {
    let cat = Catalog { clips };
    let interactions = collect_doors(&cat, rigs);
    analyse(&cat, rigs, &interactions, u)
}
fn err(r: Result<Option<Door>>) -> String {
    format!("{:#}", r.expect_err("refused"))
}
/// A two-clip generic door (no record): `Open` and `Close` clips of one fragment on the bone `leaf`.
fn generic(open_rate: f32, close_rate: f32, frames: u32) -> Vec<Clip> {
    vec![
        clip("open", "door", 30, frames, vec![frag("F", &["Open"], &["S"], open_rate, "o", "open")], &[("leaf", frames)]),
        clip("close", "door", 30, frames, vec![frag("F", &["Close"], &["S"], close_rate, "c", "close")], &[("leaf", frames)]),
    ]
}

#[test]
fn door_ticks_are_the_exact_ceiling_of_the_binary32_rate() {
    // Frames 0–30 at 30 fps at the four signed rates (finding r33-7): ±1 is 60 ticks, ±0.5 is 120 (a key-count
    // reading gave 62 at 0.5).
    for (rate, ticks) in [(1., 60), (-1., 60), (0.5, 120), (-0.5, 120)] {
        assert_eq!(door_ticks(30, 30, rate), Some(ticks), "{rate}");
    }
    // Rig speed 1 + 2⁻²³ and fragment speed 1 − 2⁻²³ compose to exactly 1 in binary32 (finding r31-5): 60 ticks, where
    // the exact rational product 1 − 2⁻⁴⁶ would give 61.
    let (rig, frag) = (1f32 + f32::EPSILON, 1f32 - f32::EPSILON / 2.);
    assert_eq!(frag * rig, 1.0);
    assert_eq!(door_ticks(30, 30, frag * rig), Some(60));
    let exact = 1f64 - 2f64.powi(-46);
    assert_eq!((60. * 30. / (30. * exact)).ceil() as u64, 61);
}

/// The runtime's frame advance (`SCVehicle.cpp:643`): a binary32 `DeltaSeconds × Fps × Speed` added to a double
/// playhead each `float(1/60)` frame; the frame on which it reaches `LastFrame`.
fn runtime_door_frames(last: u32, fps: u32, rate: f32) -> u32 {
    let dt = 1f32 / 60.;
    let mut head = 0f64;
    let mut frames = 0;
    while head < f64::from(last) {
        head += f64::from(dt * fps as f32 * rate);
        frames += 1;
    }
    frames
}

#[test]
fn door_ticks_against_the_frame_advance_are_declared() {
    // `LastFrame` 12, 25 fps, composed rate 0.9f (finding r40-a6): F8's 33 ticks, the runtime's frame 32 (§12).
    assert_eq!(door_ticks(12, 25, 0.9), Some(33));
    assert_eq!(runtime_door_frames(12, 25, 0.9), 32);
}

#[test]
fn a_composed_rate_of_zero_is_refused_by_name() {
    let rigs = [rig("r", "door", &["leaf"], None)];
    let e = err(run(generic(0., 1., 30), &rigs, &unit("F", vec![0], &["leaf"])));
    assert!(e.contains("composed rate of 0"), "{e}");
}

#[test]
fn the_signed_endpoints_follow_the_playback() {
    // A single-procedural door (finding r32-2): at −1 its open endpoint is frame 0 and its closed endpoint frame 30; at
    // +1 the reverse. Its reversed close takes the same ticks.
    for (rate, open_last) in [(1f32, true), (-1., false), (0.5, true), (-0.5, false)] {
        let clips = vec![clip("t", "door", 30, 30, vec![frag("F", &["Open"], &["S"], rate, "t", "t")], &[("leaf", 30)])];
        let rigs = [rig("r", "door", &["leaf"], Some(record(Some("Open"), Some(1.))))];
        let d = run(clips, &rigs, &unit("F", vec![0], &["leaf"])).unwrap().expect("a door");
        assert_eq!(d.close_mode, CloseMode::Reversed);
        assert_eq!(d.bakes["r"], Bake { open: vec![(0, open_last)], closed: vec![(0, !open_last)] }, "{rate}");
        let t = if rate.abs() == 1. { 60 } else { 120 };
        assert_eq!((d.open_ticks, d.close_ticks, d.open_play_ticks, d.close_play_ticks), (t, t, t, t), "{rate}");
        assert_eq!(d.playable, uc_pack::interior::playable::BOTH);
    }
}

#[test]
fn the_door_predicates_two_branches_and_the_joint_stage() {
    // (a) A single-procedural record whose transition tag alone is on the fragment, no close tag anywhere: `door`.
    let only_transition = vec![clip("t", "door", 30, 30, vec![frag("F", &["Raise"], &["S"], 1., "t", "t")], &[("leaf", 30)])];
    let rigs = [rig("r", "door", &["leaf"], Some(record(Some("Raise"), None)))];
    assert!(run(only_transition.clone(), &rigs, &unit("F", vec![0], &["leaf"])).unwrap().is_some());
    // Without the record, the same clips are no door (no Open/Close pair).
    assert!(run(only_transition, &[rig("r", "door", &["leaf"], None)], &unit("F", vec![0], &["leaf"])).unwrap().is_none());
    // (b) A valid record that does not match the fragment, while the fragment carries Open and a same-fragment clip
    // Close: `door` by the generic branch.
    let rigs = [rig("r", "door", &["leaf"], Some(record(Some("Elsewhere"), None)))];
    assert!(run(generic(1., 1., 30), &rigs, &unit("F", vec![0], &["leaf"])).unwrap().is_some());
    // (c) The joint stage (finding r16-6): a procedural AttachmentJoint that exists on no bound rig makes no door.
    let mut clips = generic(1., 1., 30);
    clips[0].frags[0].joints = vec!["hinge".into()];
    assert!(run(clips.clone(), &[rig("r", "door", &["leaf"], None)], &unit("F", vec![0], &["leaf"])).unwrap().is_none());
    assert!(run(clips, &[rig("r", "door", &["leaf", "hinge"], None)], &unit("F", vec![0], &["leaf"])).unwrap().is_some());
    // (d) A clip binding two rigs, only one with the matching record, both with the joint: the data predicate holds
    // across the rigs, both qualify.
    let clips = vec![clip("t", "door", 30, 30, vec![frag("F", &["Raise"], &["S"], 1., "t", "t")], &[("leaf", 30)])];
    let rigs = [rig("a", "door", &["leaf"], Some(record(Some("Raise"), None))), rig("b", "door", &["leaf"], None)];
    let cat = Catalog { clips };
    let doors = collect_doors(&cat, &rigs);
    assert_eq!(doors.iter().map(|d| d.rig).collect::<Vec<_>>(), [0, 1]);
}

#[test]
fn the_effective_speed_falls_back_to_one() {
    // A record with an unknown speed, with 0 and with −1: each timed at speed 1 (finding r29-k6), never refused.
    for speed in [None, Some(0.), Some(-1.)] {
        let rigs = [rig("r", "door", &["leaf"], Some(DoorRecord { open_tag: Some("Open".into()), close_tag: Some("Close".into()), ..record(None, speed) }))];
        let d = run(generic(1., 1., 30), &rigs, &unit("F", vec![0], &["leaf"])).unwrap().unwrap();
        assert_eq!(d.open_ticks, 60, "{speed:?}");
    }
}

#[test]
fn timing_over_several_rigs_agrees_or_is_refused_in_rig_id_order() {
    let rec = |s: f32| DoorRecord { open_tag: Some("Open".into()), close_tag: Some("Close".into()), ..record(None, Some(s)) };
    // Speeds 1 and 2 (60 and 30 ticks): refused naming both rigs, the same message in both enumeration orders.
    let msg = |order: [usize; 2]| {
        let rigs = [rig("rig-a", "door", &["leaf"], Some(rec(1.))), rig("rig-b", "door", &["leaf"], Some(rec(2.)))];
        let rigs = [rigs[order[0]].clone(), rigs[order[1]].clone()];
        err(run(generic(1., 1., 30), &rigs, &unit("F", vec![0, 1], &["leaf"])))
    };
    let (a, b) = (msg([0, 1]), msg([1, 0]));
    assert!(a.contains("rig-a open 60/60") && a.contains("rig-b open 30/30"), "{a}");
    assert_eq!(a, b);
    // Speeds 0 and 1 agree after the fallback; 1 and 1 agree.
    for (s, t) in [(0., 1.), (1., 1.)] {
        let rigs = [rig("rig-a", "door", &["leaf"], Some(rec(s))), rig("rig-b", "door", &["leaf"], Some(rec(t)))];
        assert_eq!(run(generic(1., 1., 30), &rigs, &unit("F", vec![0, 1], &["leaf"])).unwrap().unwrap().qualifying.len(), 2);
    }
    // A second rig without the driven joint does not qualify: ignored at speed 2.
    let mut clips = generic(1., 1., 30);
    clips[0].frags[0].joints = vec!["leaf".into()];
    let rigs = [rig("rig-a", "door", &["leaf"], Some(rec(1.))), rig("rig-b", "door", &["other"], Some(rec(2.)))];
    let d = run(clips, &rigs, &unit("F", vec![0, 1], &["leaf"])).unwrap().unwrap();
    assert_eq!(d.qualifying, [0]);
    // Opposite locks and opposite authored starts: refused by name (findings r35-a7, r38-a3); equal accepted.
    for (field, a, b) in [("lock", false, true), ("start", false, true)] {
        let mk = |v: bool| {
            let mut r = rec(1.);
            if field == "lock" { r.is_locked = Some(v) } else { r.is_opened = Some(v) }
            r
        };
        let rigs = [rig("rig-a", "door", &["leaf"], Some(mk(a))), rig("rig-b", "door", &["leaf"], Some(mk(b)))];
        let e = err(run(generic(1., 1., 30), &rigs, &unit("F", vec![0, 1], &["leaf"])));
        assert!(e.contains("rig-a") && e.contains("rig-b"), "{e}");
    }
}

#[test]
fn an_option_plays_on_the_characters_it_names_and_not_at_all_without_a_scope() {
    let on = |contexts: &[&str]| {
        let mut f = frag("F", &["Open"], &["S"], 1., "k", "c");
        f.contexts = contexts.iter().map(|c| c.to_string()).collect();
        let catalog = Catalog { clips: vec![clip("c", "ship", 30, 30, vec![f], &[("leaf", 30)])] };
        let (hull, leg) = (rig("ship", "ship", &["leaf"], None), Rig { context: "GearLeft".into(), ..rig("leg", "leg", &["leaf"], None) });
        [&hull, &leg].map(|r| catalog.options("F", "Open", r, 1.).len())
    };
    assert_eq!(on(&[]), [1, 1], "no contexts: every rig");
    assert_eq!(on(&["Self"]), [1, 0]);
    assert_eq!(on(&["gearleft", "GearRight"]), [0, 1]);
    // An explicit empty `scopes`: the controller never chooses the option. A missing one says nothing.
    let entry = serde_json::json!({ "name": "c" });
    let side = |scopes: serde_json::Value| {
        let mut fragment = serde_json::json!({ "fragment": "F", "frag_tags": ["Open"], "contexts": ["Self"] });
        if !scopes.is_null() {
            fragment["scopes"] = scopes;
        }
        serde_json::json!({ "name": "c", "fps": 30, "frame_count": 30, "fragments": [fragment] })
    };
    let frags = |scopes| Catalog::clip(&entry, &side(scopes), "ship").unwrap().frags;
    assert_eq!(frags(serde_json::json!([])).len(), 0);
    assert_eq!(frags(serde_json::Value::Null)[0].contexts, ["Self"]);
    assert_eq!(frags(serde_json::json!(["S"])).len(), 1);
    // Nor one that waits for a state of the running game.
    let mut waiting = side(serde_json::json!(["S"]));
    waiting["fragments"][0]["when_tags"] = serde_json::json!(["AI"]);
    assert_eq!(Catalog::clip(&entry, &waiting, "ship").unwrap().frags.len(), 0);
}

/// A doorway rig with two leaves (`leaf_a`, `leaf_b`) and options for the open tag.
fn leaves(options: &[(&str, &[&str], u32, &str)]) -> Vec<Clip> {
    let mut clips: Vec<Clip> = options
        .iter()
        .map(|(key, scopes, frames, bone)| clip(key, "door", 30, *frames, vec![frag("F", &["Open"], scopes, 1., key, key)], &[(bone, *frames)]))
        .collect();
    // The close keys the leaves the open options key (implementation note i18: both endpoints key the same collision
    // channels).
    let keyed: BTreeSet<&str> = options.iter().map(|o| o.3).filter(|b| b.starts_with("leaf")).collect();
    let bones: Vec<(&str, u32)> = keyed.into_iter().map(|b| (b, 30)).collect();
    clips.push(clip("shut", "door", 30, 30, vec![frag("F", &["Close"], &["A", "B"], 1., "shut", "shut")], &bones));
    clips
}

#[test]
fn complete_outcomes_over_scope_components() {
    let rigs = [rig("r", "door", &["leaf_a", "leaf_b", "light"], None)];
    let u = unit("F", vec![0], &["leaf_a", "leaf_b"]);
    // A disjoint-scope pair (A 30 ticks, B 60 ticks): one outcome, 60 ticks, both leaves open.
    let d = run(leaves(&[("a", &["A"], 15, "leaf_a"), ("b", &["B"], 30, "leaf_b")]), &rigs, &u).unwrap().unwrap();
    assert_eq!((d.open_ticks, d.open_play_ticks), (60, 60));
    assert_eq!(d.bakes["r"].open.len(), 2);
    // A competing pair (one scope, 30 and 60 ticks): two outcomes, refused naming each with its tick, in both catalog
    // orders with the same message.
    let e1 = err(run(leaves(&[("a", &["S"], 15, "leaf_a"), ("b", &["S"], 30, "leaf_a")]), &rigs, &u));
    let e2 = err(run(leaves(&[("b", &["S"], 30, "leaf_a"), ("a", &["S"], 15, "leaf_a")]), &rigs, &u));
    assert!(e1.contains("disagree on their ticks") || e1.contains("different endpoints"), "{e1}");
    assert_eq!(e1.replace("[b@1], [a@1]", "[a@1], [b@1]"), e2.replace("[b@1], [a@1]", "[a@1], [b@1]"));
    // The disjoint pair plus a third option with no scopes, which competes with both: two outcomes, refused.
    let e = err(run(leaves(&[("a", &["A"], 15, "leaf_a"), ("b", &["B"], 30, "leaf_b"), ("c", &[], 30, "leaf_b")]), &rigs, &u));
    assert!(e.contains("complete outcomes"), "{e}");
    // Two disjoint-scope options driving a common channel of the leaves' bones: refused, naming both.
    let e = err(run(leaves(&[("a", &["A"], 15, "leaf_a"), ("b", &["B"], 30, "leaf_a")]), &rigs, &u));
    assert!(e.contains("[a@1]") && e.contains("[b@1]") && e.contains("leaf_a"), "{e}");
    // A clip driving only a bone that poses none of the aperture's objects, longer than both leaves: the completion
    // tick stays 60, the playback tick is its length.
    let d = run(leaves(&[("a", &["A"], 15, "leaf_a"), ("b", &["B"], 30, "leaf_b"), ("l", &["L"], 45, "light")]), &rigs, &u).unwrap().unwrap();
    assert_eq!((d.open_ticks, d.open_play_ticks), (60, 90));
    // Two competing options that agree on endpoint and completion tick: one value.
    let d = run(leaves(&[("a", &["S"], 30, "leaf_a"), ("b", &["S"], 30, "leaf_a")]), &rigs, &u).unwrap().unwrap();
    assert_eq!(d.open_ticks, 60);
}

#[test]
fn many_scopes_are_factored_and_a_component_beyond_sixteen_is_refused() {
    let mut options: Vec<(String, Vec<String>, u32, String)> = vec![];
    for k in 0..32 {
        for alt in 0..2 {
            options.push((format!("o{k}_{alt}"), vec![format!("S{k}")], 30, format!("bone{k}")));
        }
    }
    let mut nodes: Vec<String> = (0..32).map(|k| format!("bone{k}")).collect();
    nodes.push("extra".into());
    let node_refs: Vec<&str> = nodes.iter().map(String::as_str).collect();
    let rigs = [rig("r", "door", &node_refs, None)];
    let u = unit("F", vec![0], &node_refs);
    let build = |options: &[(String, Vec<String>, u32, String)]| {
        let mut clips: Vec<Clip> = options
            .iter()
            .map(|(key, scopes, frames, bone)| {
                let s: Vec<&str> = scopes.iter().map(String::as_str).collect();
                clip(key, "door", 30, *frames, vec![frag("F", &["Open"], &s, 1., key, key)], &[(bone.as_str(), *frames)])
            })
            .collect();
        let keyed: BTreeSet<&str> = options.iter().map(|o| o.3.as_str()).collect();
        let bones: Vec<(&str, u32)> = keyed.into_iter().map(|b| (b, 30)).collect();
        clips.push(clip("shut", "door", 30, 30, vec![frag("F", &["Close"], &["T"], 1., "shut", "shut")], &bones));
        clips
    };
    let start = std::time::Instant::now();
    let d = run(build(&options), &rigs, &u).unwrap().unwrap();
    assert_eq!(d.open_ticks, 60);
    assert!(start.elapsed().as_secs() < 5, "linear in the options, not 2³² outcomes");
    // A pair that disagrees only on its ticks is accepted: another component's 60 ticks dominate either draw (the
    // largest of the longest equals the largest of the shortest).
    let mut slow = options.clone();
    slow[7].2 = 15;
    assert_eq!(run(build(&slow), &rigs, &u).unwrap().unwrap().open_ticks, 60);
    // One pair disagreeing on its endpoint: refused, naming that component's options.
    let mut bad = options.clone();
    bad[7].3 = "extra".into();
    let e = err(run(build(&bad), &rigs, &u));
    assert!(e.contains("o3_1"), "{e}");
    // A 17-option component: refused by name.
    let mut wide: Vec<(String, Vec<String>, u32, String)> = (0..17).map(|k| (format!("w{k}"), vec!["W".into()], 30, "bone0".to_owned())).collect();
    wide.truncate(17);
    let e = err(run(build(&wide), &rigs, &u));
    assert!(e.contains("17 options exceeds the 16"), "{e}");
}

#[test]
fn one_clip_at_two_rates_in_one_outcome_is_refused() {
    // Two disjoint-scope options starting the same non-posing clip at 60 and 30 ticks beside a posing leaf (finding
    // r38-a2): refused in both orders; at equal rates one playback, accepted.
    let mk = |r1: f32, r2: f32| {
        let mut light = clip("light", "door", 30, 30, vec![], &[("light", 30)]);
        light.frags = vec![frag("F", &["Open"], &["A"], r1, "a", "light"), frag("F", &["Open"], &["B"], r2, "b", "light")];
        vec![
            light,
            clip("leaf", "door", 30, 10, vec![frag("F", &["Open"], &["A"], 1., "a", "leaf")], &[("leaf", 10)]),
            clip("shut", "door", 30, 10, vec![frag("F", &["Close"], &["C"], 1., "c", "shut")], &[("leaf", 10)]),
        ]
    };
    let rigs = [rig("r", "door", &["leaf", "light"], None)];
    let u = unit("F", vec![0], &["leaf"]);
    let e = err(run(mk(1., 2.), &rigs, &u));
    assert!(e.contains("clip light is started by options") && e.contains("finding r38-a2"), "{e}");
    let d = run(mk(1., 1.), &rigs, &u).unwrap().unwrap();
    assert_eq!(d.open_play_ticks, 60);
}

#[test]
fn a_reversible_doors_tracks_end_together() {
    // A single-procedural door whose 90-frame clip has a leaf track ending at frame 60 (finding r38-a1): refused, the
    // clip and the track named; the same clip as a shared Open/Close clip at −1 / +1 (finding r41-a2) likewise; with both
    // tracks to frame 90, accepted.
    let unequal = |frags: Vec<Frag>| clip("t", "door", 30, 90, frags, &[("leaf", 60), ("frame", 90)]);
    let rigs = [rig("r", "door", &["leaf", "frame"], Some(record(Some("Open"), Some(1.))))];
    let u = unit("F", vec![0], &["leaf"]);
    let e = err(run(vec![unequal(vec![frag("F", &["Open"], &["S"], 1., "t", "t")])], &rigs, &u));
    assert!(e.contains("clip t's track leaf ends at frame 60"), "{e}");
    let shared = || vec![frag("F", &["Open"], &["S"], -1., "o", "t"), frag("F", &["Close"], &["S"], 1., "c", "t")];
    let generic_rig = [rig("r", "door", &["leaf", "frame"], None)];
    let e = err(run(vec![unequal(shared())], &generic_rig, &u));
    assert!(e.contains("track leaf ends at frame 60"), "{e}");
    let mut equal = unequal(shared());
    equal.channels.get_mut(&bucket("leaf")).unwrap()[0].own_last = 90;
    let d = run(vec![equal], &generic_rig, &u).unwrap().unwrap();
    assert_eq!(d.close_mode, CloseMode::ReversibleShared);
}

#[test]
fn a_shared_clip_in_all_four_sign_pairs() {
    // One clip with both tags (finding r40-a2): opposite signs reversible, equal signs inert (playable bit 1 clear).
    let rigs = [rig("r", "door", &["leaf"], None)];
    let u = unit("F", vec![0], &["leaf"]);
    for (open, close, mode) in [(1f32, -1f32, CloseMode::ReversibleShared), (-1., 1., CloseMode::ReversibleShared), (1., 1., CloseMode::InertShared), (-1., -1., CloseMode::InertShared)] {
        let c = clip("t", "door", 30, 30, vec![frag("F", &["Open"], &["S"], open, "o", "t"), frag("F", &["Close"], &["S"], close, "c", "t")], &[("leaf", 30)]);
        let d = run(vec![c], &rigs, &u).unwrap().unwrap();
        assert_eq!(d.close_mode, mode, "{open}/{close}");
        let bit = d.playable & uc_pack::interior::playable::CLOSE != 0;
        assert_eq!(bit, mode == CloseMode::ReversibleShared, "{open}/{close}");
        // The closed endpoint is the open playback's start in every case.
        assert_eq!(d.bakes["r"].closed, vec![(0, open <= 0.)]);
    }
}

#[test]
fn one_effective_playback_per_reversible_call() {
    // A single-procedural door with two competing transition clips that agree on endpoints and ticks (finding r39-a2):
    // refused in both catalog orders; one clip accepted.
    let rigs = [rig("r", "door", &["leaf"], Some(record(Some("Open"), Some(1.))))];
    let u = unit("F", vec![0], &["leaf"]);
    let t = |name: &str| clip(name, "door", 30, 30, vec![frag("F", &["Open"], &["S"], 1., name, name)], &[("leaf", 30)]);
    let e1 = err(run(vec![t("x"), t("y")], &rigs, &u));
    let e2 = err(run(vec![t("y"), t("x")], &rigs, &u));
    assert!(e1.contains("one effective playback"), "{e1}");
    assert!(e2.contains("one effective playback"), "{e2}");
    assert!(run(vec![t("x")], &rigs, &u).unwrap().is_some());
}

#[test]
fn independent_strokes_on_a_shared_rig() {
    // Two door units of one rig, distinct bones and fragments (finding r40-a5, r41-a1): one scope refused; disjoint
    // scopes accepted; a common driven channel refused; on a vehicle with a lift any sharing is refused (r36-k5).
    let mk = |sa: &str, sb: &str, latch: bool| {
        let mut a = clip("a", "door", 30, 30, vec![frag("A", &["Open"], &[sa], 1., "a", "a"), frag("A", &["Close"], &[sa], -1., "ac", "a")], &[("leaf_a", 30)]);
        let mut b = clip("b", "door", 30, 30, vec![frag("B", &["Open"], &[sb], 1., "b", "b"), frag("B", &["Close"], &[sb], -1., "bc", "b")], &[("leaf_b", 30)]);
        if latch {
            a.channels.insert(bucket("latch"), vec![channel(30, 30, UP, TURNED)]);
            b.channels.insert(bucket("latch"), vec![channel(30, 30, UP, TURNED)]);
        }
        Catalog { clips: vec![a, b] }
    };
    let rigs = [rig("r", "door", &["leaf_a", "leaf_b", "latch"], None)];
    let (ua, ub) = (Unit { id: "A".into(), ..unit("A", vec![0], &["leaf_a"]) }, Unit { id: "B".into(), ..unit("B", vec![0], &["leaf_b"]) });
    let check = |cat: &Catalog, lift: bool| -> Result<Vec<String>> {
        let ints = collect_doors(cat, &rigs);
        let (da, db) = (analyse(cat, &rigs, &ints, &ua)?.unwrap(), analyse(cat, &rigs, &ints, &ub)?.unwrap());
        shared_rigs(cat, &rigs, &[(&ua, &da), (&ub, &db)], lift)
    };
    assert!(format!("{:#}", check(&mk("S", "S", false), false).unwrap_err()).contains("conflicting scopes"));
    assert_eq!(check(&mk("SA", "SB", false), false).unwrap().len(), 1);
    assert!(format!("{:#}", check(&mk("SA", "SB", true), false).unwrap_err()).contains("both drive channel latch"));
    assert!(format!("{:#}", check(&mk("SA", "SB", false), true).unwrap_err()).contains("vehicle with a lift"));
}

#[test]
fn playback_ticks_are_bounded_at_the_writer() {
    // A 60-tick leaf beside a non-posing clip of 7,200 ticks accepted (open_play_ticks 7,200), of 7,201 refused
    // (finding r35-a8, implementation note i8).
    let mk = |light_frames: u32| {
        vec![
            clip("leaf", "door", 30, 30, vec![frag("F", &["Open"], &["A"], 1., "a", "leaf")], &[("leaf", 30)]),
            clip("light", "door", 60, light_frames, vec![frag("F", &["Open"], &["B"], 1., "b", "light")], &[("light", light_frames)]),
            clip("shut", "door", 30, 30, vec![frag("F", &["Close"], &["C"], 1., "c", "shut")], &[("leaf", 30)]),
        ]
    };
    let rigs = [rig("r", "door", &["leaf", "light"], None)];
    let u = unit("F", vec![0], &["leaf"]);
    assert_eq!(run(mk(7_200), &rigs, &u).unwrap().unwrap().open_play_ticks, 7_200);
    assert!(err(run(mk(7_201), &rigs, &u)).contains("open_play_ticks 7201 ticks exceed"));
}

#[test]
fn tags_in_either_array_and_the_authored_lock() {
    // A record-less door whose Open and Close are in the fragments' `tags` only (finding r34-k10): a door, as
    // `CollectDoors`' `HasTag` reads both arrays.
    let mut clips = generic(1., 1., 30);
    for c in &mut clips {
        let f = &mut c.frags[0];
        f.tags = std::mem::take(&mut f.frag_tags);
    }
    let rigs = [rig("r", "door", &["leaf"], None)];
    let d = run(clips, &rigs, &unit("F", vec![0], &["leaf"])).unwrap().expect("a door by its tags");
    assert!(!d.locked && !d.has_record, "no record: unlocked");
    // The record's lock (the exporter resolves an instance override over the class) becomes the row's.
    let locked = DoorRecord { open_tag: Some("Open".into()), close_tag: Some("Close".into()), is_locked: Some(true), ..record(None, Some(1.)) };
    let d = run(generic(1., 1., 30), &[rig("r", "door", &["leaf"], Some(locked))], &unit("F", vec![0], &["leaf"])).unwrap().unwrap();
    assert!(d.locked && d.has_record);
}

#[test]
fn complete_outcome_timing_is_compared_on_the_global_maxima() {
    // Review round 1 (Terra), finding 3: a component whose alternatives take 30 and 60 ticks beside an independent
    // 100-tick component: every complete outcome takes 100 ticks, whichever component comes first.
    let rigs = [rig("r", "door", &["leaf_a", "leaf_b"], None)];
    let u = unit("F", vec![0], &["leaf_a", "leaf_b"]);
    for (first, second, dominating) in [("a", "b", "c"), ("y", "z", "c")] {
        let clips = leaves(&[(first, &["S"], 15, "leaf_a"), (second, &["S"], 30, "leaf_a"), (dominating, &["T"], 50, "leaf_b")]);
        let d = run(clips, &rigs, &u).unwrap().unwrap();
        assert_eq!((d.open_ticks, d.open_play_ticks), (100, 100), "{first}{second} beside {dominating}");
    }
    // 30 or 90 ticks beside 60: the outcomes take 60 or 90 ticks, refused in both orders.
    for (first, second, other) in [("a", "b", "c"), ("y", "z", "c")] {
        let clips = leaves(&[(first, &["S"], 15, "leaf_a"), (second, &["S"], 45, "leaf_a"), (other, &["T"], 30, "leaf_b")]);
        let e = err(run(clips, &rigs, &u));
        assert!(e.contains("disagree on their ticks"), "{e}");
    }
}

#[test]
fn extreme_rates_and_zero_length_clips_do_not_panic() {
    // Review round 1 (Terra), finding 5. A finite rate of 2¹²⁷ at 512 fps: the denominator 512 × 2²³ × 2¹⁰⁴ is beyond
    // u128, and the exact duration one tick (zero for a zero-length clip).
    let huge = 2f32.powi(127);
    assert_eq!(door_ticks(30, 512, huge), Some(1));
    assert_eq!(door_ticks(30, 30, -huge), Some(1));
    assert_eq!(door_ticks(0, 512, huge), Some(0));
    // The least subnormal rate: a zero-length clip takes 0 ticks; one frame takes more than u64 holds.
    let tiny = f32::from_bits(1);
    assert_eq!(door_ticks(0, 30, tiny), Some(0));
    assert_eq!(door_ticks(1, 30, tiny), None);
    // 2⁻²⁴: 60 × 2²⁴ ÷ 30 exactly.
    assert_eq!(door_ticks(1, 30, 2f32.powi(-24)), Some(2 << 24));
    // Non-finite and zero rates have no duration.
    for r in [f32::INFINITY, f32::NEG_INFINITY, f32::NAN, 0.] {
        assert_eq!(door_ticks(30, 30, r), None, "{r}");
    }
    // Through the door rules: 2¹²⁷ plays in one tick; a zero-length clip in 0.
    let rigs = [rig("r", "door", &["leaf"], None)];
    let u = unit("F", vec![0], &["leaf"]);
    let d = run(generic(huge, 1., 30), &rigs, &u).unwrap().unwrap();
    assert_eq!((d.open_ticks, d.close_ticks), (1, 60));
    let d = run(generic(1., 1., 0), &rigs, &u).unwrap().unwrap();
    assert_eq!((d.open_ticks, d.open_play_ticks, d.close_ticks), (0, 0, 0));
    // A binary32 product that overflows (f32::MAX × rig speed 2), and 0 × ∞ (NaN): refused by name.
    let rec = |s: f32| DoorRecord { open_tag: Some("Open".into()), close_tag: Some("Close".into()), ..record(None, Some(s)) };
    let e = err(run(generic(f32::MAX, 1., 30), &[rig("r", "door", &["leaf"], Some(rec(2.)))], &u));
    assert!(e.contains("clip open has a composed rate of inf"), "{e}");
    let e = err(run(generic(0., 0., 30), &[rig("r", "door", &["leaf"], Some(rec(f32::INFINITY)))], &u));
    assert!(e.contains("clip open has a composed rate of NaN"), "{e}");
}

#[test]
fn a_reversible_shared_clips_open_call_is_one_effective_playback() {
    // Review round 2 (Kimi), finding 1: clips X and Y are competing open options (equal endpoints and ticks) and one close
    // option plays both backwards. The shared clips close by reversal, so the open call, drawn afresh and resumed by pose
    // like the close, must be one effective playback too (finding r39-a2): refused, naming the open call.
    let shared = |name: &str| {
        clip(name, "door", 30, 30, vec![frag("F", &["Open"], &["S"], 1., &format!("o{name}"), name), frag("F", &["Close"], &["S"], -1., "c", name)], &[("leaf", 30)])
    };
    let rigs = [rig("r", "door", &["leaf"], None)];
    let e = err(run(vec![shared("x"), shared("y")], &rigs, &unit("F", vec![0], &["leaf"])));
    assert!(e.contains("the open call") && e.contains("one effective playback"), "{e}");
    // One clip: accepted, reversible.
    let d = run(vec![shared("x")], &rigs, &unit("F", vec![0], &["leaf"])).unwrap().unwrap();
    assert_eq!(d.close_mode, CloseMode::ReversibleShared);
}

#[test]
fn reversed_doors_on_a_shared_rig_are_checked_on_the_clips_they_play() {
    // Review round 2 (Kimi), finding 3: two single-procedural apertures of one rig, independent transitions (scopes SA,
    // SB; leaves a and b); their Close-tag clips, which a reversed door never plays (`ClipDrivesDoor`,
    // `SCVehicle.cpp:312`), share a scope and a channel. Accepted.
    let mut clips = vec![];
    for (f, leaf, scope) in [("A", "leaf_a", "SA"), ("B", "leaf_b", "SB")] {
        let lower = f.to_lowercase();
        clips.push(clip(&lower, "door", 30, 30, vec![frag(f, &["Open"], &[scope], 1., &lower, &lower)], &[(leaf, 30)]));
        let close = format!("{lower}c");
        clips.push(clip(&close, "door", 30, 30, vec![frag(f, &["Close"], &["S"], 1., &close, &close)], &[("latch", 30)]));
    }
    let cat = Catalog { clips };
    let rigs = [rig("r", "door", &["leaf_a", "leaf_b", "latch"], Some(record(Some("Open"), Some(1.))))];
    let (ua, ub) = (Unit { id: "A".into(), ..unit("A", vec![0], &["leaf_a"]) }, Unit { id: "B".into(), ..unit("B", vec![0], &["leaf_b"]) });
    let ints = collect_doors(&cat, &rigs);
    let (da, db) = (analyse(&cat, &rigs, &ints, &ua).unwrap().unwrap(), analyse(&cat, &rigs, &ints, &ub).unwrap().unwrap());
    assert_eq!((da.close_mode, db.close_mode), (CloseMode::Reversed, CloseMode::Reversed));
    let r = shared_rigs(&cat, &rigs, &[(&ua, &da), (&ub, &db)], false);
    assert!(r.is_ok(), "{:#}", r.unwrap_err());
}

/// A clip read as the importer reads it: one fragment entry (`option_weight` as given), `leaf` rotated from rest to
/// `TURNED` (sidecar `[w, x, y, z]`), and the sidecar's `start_rotation` when given.
fn read_clip(name: &str, scope: &str, weight: f64, start: Option<[f64; 4]>) -> Clip {
    let fragments = serde_json::json!([{ "fragment": "F", "frag_tags": ["Open"], "scopes": [scope], "guid": name,
        "animations": [{ "name": name }], "option_weight": weight }]);
    let mut side = serde_json::json!({ "fps": 30, "frame_count": 30, "fragments": fragments, "owner_entity": "door",
        "bones": { bucket("leaf"): { "source_node_name": "leaf", "source_skeleton_path": "door.cga", "has_position": false, "has_rotation": true,
            "rotation": [[1., 0., 0., 0.], [0.8, 0., 0., 0.6]] } } });
    if let Some(s) = start {
        side["start_rotation"] = serde_json::json!(s);
    }
    Catalog::clip(&serde_json::json!({ "name": name }), &side, "root").expect("a readable clip")
}

#[test]
fn an_option_weight_is_tested_as_the_runtimes_binary32() {
    // Review round 2 (Kimi), finding 4: `FSCClipFragment::OptionWeight` is a float (`SCAnimImporter.cpp:102`), so a
    // weight of 1e-50 is 0 and its option is not played.
    let rigs = [rig("r", "door", &["leaf"], None)];
    let cat = Catalog { clips: vec![read_clip("t", "S", 1e-50, None)] };
    assert!(cat.options("F", "Open", &rigs[0], 1.).is_empty());
    let cat = Catalog { clips: vec![read_clip("t", "S", 1e-30, None)] };
    assert_eq!(cat.options("F", "Open", &rigs[0], 1.).len(), 1);
}

#[test]
fn competing_endpoints_are_compared_after_the_anchor() {
    // Review round 2 (Terra), finding 3: two competing open options with equal raw keys and ticks whose sources carry
    // different `start_rotation` anchors reach different poses (`bind × start⁻¹ × q`, `SCAnimImporter.cpp:313`): refused.
    let rigs = [rig("r", "door", &["leaf"], None)];
    let u = unit("F", vec![0], &["leaf"]);
    let shut = || clip("shut", "door", 30, 30, vec![frag("F", &["Close"], &["S"], 1., "c", "shut")], &[("leaf", 30)]);
    let e = err(run(vec![read_clip("x", "S", 1., Some([0.6, 0., 0., 0.8])), read_clip("y", "S", 1., Some([0., 0., 0., 1.])), shut()], &rigs, &u));
    assert!(e.contains("different endpoints"), "{e}");
    // Equal anchors: one endpoint.
    let d = run(vec![read_clip("x", "S", 1., Some([0.6, 0., 0., 0.8])), read_clip("y", "S", 1., Some([0.6, 0., 0., 0.8])), shut()], &rigs, &u);
    assert!(d.unwrap().is_some());
}

// ---- Review round 3 (Astra, Kimi) ----

/// The runtime's bone hash (`FSCClipSampling::BoneHash`: standard CRC32 of the case-sensitive UTF-8 name), as the
/// sidecar bucket key `0x%X`; written here independently of the writer's.
fn bucket(name: &str) -> String {
    let mut crc = !0u32;
    for b in name.bytes() {
        crc ^= u32::from(b);
        for _ in 0..8 {
            crc = (crc >> 1) ^ if crc & 1 == 1 { 0xedb8_8320 } else { 0 };
        }
    }
    format!("0x{:X}", !crc)
}

#[test]
fn competing_close_options_of_a_shared_clip_at_opposite_signs_are_refused() {
    // Astra finding 3: clip t opens at +1; two competing close options (one scope) play it at −1 and at +1. The runtime
    // draws either: the door closes by reversal or not at all. Refused in both option-key orders.
    let rigs = [rig("r", "door", &["leaf"], None)];
    let u = unit("F", vec![0], &["leaf"]);
    for (neg, pos) in [("a", "b"), ("b", "a")] {
        let c = clip(
            "t",
            "door",
            30,
            30,
            vec![frag("F", &["Open"], &["S"], 1., "o", "t"), frag("F", &["Close"], &["S"], -1., neg, "t"), frag("F", &["Close"], &["S"], 1., pos, "t")],
            &[("leaf", 30)],
        );
        let e = err(run(vec![c], &rigs, &u));
        assert!(e.contains("forward in some options and backward in others"), "{neg}/{pos}: {e}");
    }
}

#[test]
fn a_channel_binds_through_the_receivers_hash_bucket() {
    // Kimi finding 2: the runtime picks the sidecar bucket by the receiving node's hash (`DeriveBinding`,
    // `SCAnimImporter.cpp:176`), whatever the channel's own node name (CHR/SKIN and LOD names differ).
    let rotation = |name: &str, source: &str| {
        serde_json::json!({ "source_node_name": name, "source_skeleton_path": source, "has_position": false, "has_rotation": true,
            "rotation": [[1., 0., 0., 0.], [0.8, 0., 0., 0.6]] })
    };
    let read = |variants: Vec<serde_json::Value>| {
        let fragments = serde_json::json!([{ "fragment": "F", "frag_tags": ["Open"], "scopes": ["S"], "animations": [{ "name": "t" }] }]);
        let side = serde_json::json!({ "fps": 30, "frame_count": 30, "fragments": fragments, "owner_entity": "door",
            "bones": { bucket("leaf"): variants } });
        Catalog { clips: vec![Catalog::clip(&serde_json::json!({ "name": "t" }), &side, "root").unwrap()] }
    };
    let r = Rig { mesh: "door_left.glb".into(), ..rig("r", "door", &["leaf"], None) };
    let cat = read(vec![rotation("leaf_LOD0", "door_left.cga")]);
    assert!(cat.binds(0, &r));
    assert_eq!(cat.binding(0, &r).iter().map(|t| t.bone.as_str()).collect::<Vec<_>>(), ["leaf"]);
    // In one bucket, the exactly named variant scores 1,000 above path tokens (`ProvenanceScore`).
    let cat = read(vec![rotation("leaf_LOD0", "door_left.cga"), rotation("LEAF", "other.cga")]);
    assert_eq!(cat.binding(0, &r)[0].channel.source_path, "other.cga");
}

// ---- Review round 4 (Astra, Kimi) ----

#[test]
fn bindings_the_importer_discards_bind_nothing() {
    // Astra finding 5, Kimi finding 3: `DeriveBinding` (`SCAnimImporter.cpp:217`) skips a node whose selected variant has
    // neither a rotation nor a position channel, and discards the whole binding when a channel fails its source timing
    // (`:270`, `:291`: a 30-frame clip cannot hold a 31-frame animation). Such a clip binds nothing, so it is no door.
    let rot = |name: &str, source: &str| {
        serde_json::json!({ "source_node_name": name, "source_skeleton_path": source, "has_position": false, "has_rotation": true,
            "rotation": [[1., 0., 0., 0.], [0.8, 0., 0., 0.6]] })
    };
    let bare = |name: &str, source: &str| {
        serde_json::json!({ "source_node_name": name, "source_skeleton_path": source, "has_position": false, "has_rotation": false,
            "rotation": [[1., 0., 0., 0.], [0.8, 0., 0., 0.6]] })
    };
    let read = |name: &str, tag: &str, bones: serde_json::Value, sources: Option<serde_json::Value>| {
        let fragments = serde_json::json!([{ "fragment": "F", "frag_tags": [tag], "scopes": ["S"], "guid": name, "animations": [{ "name": name }] }]);
        let mut side = serde_json::json!({ "fps": 30, "frame_count": 30, "fragments": fragments, "owner_entity": "door", "bones": bones });
        if let Some(s) = sources {
            side["sources"] = s;
        }
        Catalog::clip(&serde_json::json!({ "name": name }), &side, "root").unwrap()
    };
    let r = Rig { mesh: "door_left.glb".into(), ..rig("r", "door", &["leaf", "light"], None) };
    let shut = || read("shut", "Close", serde_json::json!({ bucket("leaf"): rot("leaf", "door_left.cga") }), None);
    // A channel-less variant only: no track, no binding.
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): bare("leaf", "door_left.cga") }), None)] };
    assert!(!cat.binds(0, &r));
    assert!(cat.binding(0, &r).is_empty());
    // The selected variant (the exact name, 1,000) is channel-less: the node takes nothing, though another variant keys it.
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): [rot("leaf_LOD0", "door_left.cga"), bare("leaf", "x.cga")] }), None)] };
    assert!(!cat.binds(0, &r));
    // A 30-frame clip naming a 31-frame source at the same rate: the binding is discarded, its valid tracks with it.
    let long = serde_json::json!([{ "fps": 30, "frame_count": 31 }]);
    let mut leaf = rot("leaf", "door_left.cga");
    leaf["source"] = 0.into();
    let mut light = rot("light", "door_left.cga");
    light["source"] = 1.into();
    let two = serde_json::json!([{ "fps": 30, "frame_count": 30 }, { "fps": 30, "frame_count": 31 }]);
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): leaf.clone() }), Some(long))] };
    assert!(!cat.binds(0, &r));
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): leaf.clone(), bucket("light"): light }), Some(two))] };
    assert!(!cat.binds(0, &r));
    assert!(cat.binding(0, &r).is_empty());
    // A channel naming no listed source, and a source list that is not a list: discarded.
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): rot("leaf", "door_left.cga") }), Some(serde_json::json!([])))] };
    assert!(!cat.binds(0, &r));
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): rot("leaf", "door_left.cga") }), Some(serde_json::json!({})))] };
    assert!(!cat.binds(0, &r));
    // A source as long as its clip binds.
    let cat = Catalog { clips: vec![read("t", "Open", serde_json::json!({ bucket("leaf"): leaf }), Some(serde_json::json!([{ "fps": 30, "frame_count": 30 }])))] };
    assert!(cat.binds(0, &r));
    // A rig another clip still binds (its valid Close) is a rig, but the Open/Close fragment whose Open binds nothing is no
    // door interaction: `other`.
    for open in [
        read("t", "Open", serde_json::json!({ bucket("leaf"): bare("leaf", "door_left.cga") }), None),
        read("t", "Open", serde_json::json!({ bucket("leaf"): { "source": 0, "source_node_name": "leaf", "source_skeleton_path": "door_left.cga",
            "has_rotation": true, "rotation": [[1., 0., 0., 0.], [0.8, 0., 0., 0.6]] } }), Some(serde_json::json!([{ "fps": 30, "frame_count": 31 }]))),
    ] {
        let cat = Catalog { clips: vec![open, shut()] };
        assert!(cat.binds(1, &r));
        assert!(collect_doors(&cat, std::slice::from_ref(&r)).is_empty());
        assert!(analyse(&cat, std::slice::from_ref(&r), &collect_doors(&cat, std::slice::from_ref(&r)), &unit("F", vec![0], &["leaf"])).unwrap().is_none());
    }
}
