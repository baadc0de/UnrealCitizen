//! The valley pack feeds the same contact code as a session.
#[path = "../../uc-rules/tests/support/sim.rs"]
mod sim;

use std::sync::Arc;
use uc_pack::{Body, Bundle, Layer, Section};
use uc_rules::{
    Code, Content, Kind, Op, Requirements,
    command::Walk,
    contact::{Shape, sweep},
    flight::Quat,
    hull::{self, Env, HullBox, Motion, Outcome, Pose},
    position::{PER_MM, from_mm},
};
use uc_valley::{Grid, Valley};

const KEY: &[u8] = include_bytes!("fixtures/key.json");
const KIT: &[u8] = include_bytes!("fixtures/kit_min/kit.json");
const FIXTURE: &[u8] = include_bytes!("fixtures/valley_min/env.ucpack");

#[test]
fn scoped_v2_kit() {
    let mut kit: serde_json::Value = serde_json::from_slice(KIT).unwrap();
    kit["version"] = 2.into();
    let bytes = serde_json::to_vec(&kit).unwrap();
    assert!(Valley::parse(KEY, &bytes).is_ok());
    kit.as_object_mut().unwrap().remove("key");
    assert!(Valley::parse(KEY, &serde_json::to_vec(&kit).unwrap()).is_err());
}

fn walker(mut bundle: Bundle, digest: uc_pack::Digest, feet_mm: [i64; 3]) -> sim::Sim {
    let actor = serde_json::from_str(include_str!("../../uc-pack/fixtures/actor.json")).unwrap();
    bundle
        .sections
        .push(Section::new("Player", Body::Actor(actor)));
    let content = Content::new(bundle, *digest.as_bytes(), &Requirements::rules()).unwrap();
    let mut sim = sim::Sim::on(Arc::new(content));
    assert_eq!(
        sim.step(&[sim::create(7, Kind::Walker, 1, feet_mm, [0; 3], [0; 4])]),
        [Code::Applied]
    );
    sim.run(5);
    assert!(sim.e(7).walker.as_ref().unwrap().grounded);
    sim
}

fn forward(sim: &mut sim::Sim, facing: u32) {
    let walk = Walk {
        pose_epoch: 1,
        move_ppm: [1_000_000, 0],
        facing,
        gait: 5,
        hold_ticks: 60,
        jump_seq: 0,
        crouch: 0,
        action: 0,
        action_ref: 0,
        action_end: 0,
        place_mm: [0; 3],
    };
    assert_eq!(sim.step(&[Op::Walk(sim.fence(7), walk)]), [Code::Applied]);
}

#[test]
fn fixture_contact() {
    let manifest: serde_json::Value =
        serde_json::from_slice(include_bytes!("fixtures/valley_min/valley.json")).unwrap();
    assert_eq!(manifest["kit"], blake3::hash(KIT).to_hex().as_str());
    assert_eq!(
        manifest["files"]["env.ucpack"],
        blake3::hash(FIXTURE).to_hex().as_str()
    );
    let (bundle, digest) = Bundle::decode(FIXTURE).unwrap();
    let (_, pack) = bundle.contact(uc_pack::Kind::Environment).unwrap();
    let [start, grass, end] = [
        [8_000, 8_000, 300],
        [8_000, 2_000, 300],
        [8_000, -7_000, 300],
    ];
    assert!(sweep(pack, Layer::Hull, Shape::Ray, start, grass, &[]).is_none());
    let hit = sweep(pack, Layer::Hull, Shape::Ray, start, end, &[]).unwrap();
    assert_eq!(hit.distance_mm, 12_650);

    let env = Env::of(pack);
    let ship = HullBox {
        centre: [0; 3],
        half: [100; 3],
        reach: 174,
    };
    let pose = |p: [i32; 3]| Pose {
        pos: from_mm(p.map(i64::from)),
        q: Quat::IDENTITY,
    };
    let fly = |p| {
        hull::contact(
            &env,
            &ship,
            Motion {
                start: pose(start),
                end: pose(p),
                vel: [0; 3],
                ang: [0; 3],
            },
        )
    };
    assert_eq!(fly(grass), Outcome::Free);
    let Outcome::Changed { pose, .. } = fly(end) else {
        panic!("ship passed through the trunk")
    };
    assert!(
        (-4_560 * PER_MM..=-4_500 * PER_MM).contains(&pose.pos[1]),
        "{pose:?}"
    );

    let mut sim = walker(bundle, digest, [8_000, 8_000, 0]);
    forward(&mut sim, 270_000_000);
    sim.run(59);
    let y = sim.e(7).pos[1] / PER_MM;
    assert!(
        (-2_000..4_500).contains(&y),
        "walker did not pass the grass: {y}"
    );
    for _ in 0..2 {
        forward(&mut sim, 270_000_000);
        sim.run(59);
    }
    let y = sim.e(7).pos[1] / PER_MM;
    assert!(
        (-4_500..=-4_200).contains(&y),
        "walker did not stop against the trunk: {y}"
    );
}

#[test]
#[ignore = "generates and admits the full valley in the nightly run"]
fn full_valley() {
    let mut kit: serde_json::Value = serde_json::from_slice(KIT).unwrap();
    for i in 3..80 {
        let source = if i % 5 == 0 { 1 } else { 2 };
        let mut mesh = kit["meshes"][source].clone();
        mesh["id"] = format!("fixture/mesh_{i:02}").into();
        kit["meshes"].as_array_mut().unwrap().push(mesh);
        let path = if source == 1 {
            &mut kit["rocks"][0]
        } else {
            &mut kit["species"][1]
        };
        let mut variant = path["variants"][0].clone();
        variant["mesh"] = i.into();
        variant["scale_ppm"] = serde_json::json!([900000, 1100000]);
        variant["turn_max_mdeg"] = serde_json::json!([0, 0, 359999]);
        variant["slope_align_ppm"] = 200000.into();
        if source == 1 {
            let mut rock = path.clone();
            rock["variants"][0] = variant;
            kit["rocks"].as_array_mut().unwrap().push(rock);
        } else {
            path["variants"].as_array_mut().unwrap().push(variant);
        }
    }
    let bytes = serde_json::to_vec(&kit).unwrap();
    let valley = Valley::parse(KEY, &bytes).unwrap();
    let output = valley.bake("valley_load").unwrap();

    let single = valley.bake_tile(Grid::Core, 5, 5).unwrap();
    let manifest: serde_json::Value = serde_json::from_slice(&output.files["valley.json"]).unwrap();
    assert_eq!(manifest["far"]["step_mm"], 32_000);
    assert_eq!(manifest["far"]["posts"], 257);
    for (grid, posts) in [("core", 513), ("ring", 257), ("far", 257)] {
        let name = format!("cover_{grid}.bin");
        let bytes = &output.files[name.as_str()];
        assert_eq!(bytes.len(), posts * posts * 2);
        assert!(bytes.iter().any(|&v| v > 0));
        assert_eq!(
            manifest["files"][&name],
            blake3::hash(bytes).to_hex().as_str()
        );
    }
    assert_eq!(
        manifest["files"]["height_far.bin"],
        blake3::hash(&output.files["height_far.bin"])
            .to_hex()
            .as_str()
    );
    assert!(
        manifest["tiles"]
            .as_array()
            .unwrap()
            .iter()
            .all(|tile| tile["grid"] != "far")
    );
    assert_eq!(
        manifest["files"]["env.ucpack"],
        blake3::hash(&output.pack).to_hex().as_str()
    );
    for (name, data) in output
        .files
        .iter()
        .filter(|(name, _)| name.starts_with("ground_"))
    {
        assert!(
            data.chunks_exact(4)
                .all(|p| p.iter().copied().map(u16::from).sum::<u16>() == 255),
            "{name}"
        );
    }
    let tile = &manifest["tiles"][45];
    assert_eq!(
        (&tile["grid"], &tile["ix"], &tile["iy"]),
        (&"core".into(), &5.into(), &5.into())
    );
    let first = tile["first"].as_u64().unwrap() as usize * 32;
    let len = tile["count"].as_u64().unwrap() as usize * 32;
    assert!(len > 0);
    assert_eq!(
        single.instances_bytes(),
        output.files["instances.bin"][first..first + len]
    );
    let mut contacts = output.files["contact.bin"].as_slice();
    for _ in 0..45 {
        let n = u32::from_le_bytes(contacts[..4].try_into().unwrap()) as usize;
        contacts = &contacts[4 + n * 40..];
    }
    let tile_contact = single.contact_bytes();
    assert_eq!(tile_contact, contacts[..tile_contact.len()]);

    let (bundle, digest) = Bundle::decode(&output.pack).unwrap();
    let (_, pack) = bundle.contact(uc_pack::Kind::Environment).unwrap();
    let (ordinal, instance) = output.files["instances.bin"][first..first + len]
        .chunks_exact(32)
        .enumerate()
        .find(|(_, record)| u16::from_le_bytes(record[2..4].try_into().unwrap()) == 1)
        .expect("the generated tile contains a blocking plant");
    let coord = |offset| i32::from_le_bytes(instance[offset..offset + 4].try_into().unwrap());
    let (x, y, z) = (coord(4), coord(8), coord(12) + 300);
    let hit = sweep(
        pack,
        Layer::Hull,
        Shape::Ray,
        [x - 550, y, z],
        [x + 550, y, z],
        &[],
    )
    .expect("the emitted plant has pack contact");
    assert_eq!(pack.objects[hit.object].id, format!("core/5/5/{ordinal}"));

    let mut sim = walker(bundle, digest, [0, 0, 0]);
    for _ in 0..600 {
        forward(&mut sim, 0);
    }
    assert!(sim.e(7).pos[0] > 30_000 * PER_MM);
}
