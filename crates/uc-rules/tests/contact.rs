//! Face, edge, state and landing contact against a synthetic local frame.
use uc_rules::contact::*;
fn fixture() -> Pack {
    serde_json::from_str(include_str!("../../uc-pack/fixtures/platform.json")).unwrap()
}
#[test]
fn hull_sweep_uses_vehicle_extent_and_station_frame() {
    let room = fixture();
    let ship: Pack =
        serde_json::from_str(include_str!("../../uc-pack/fixtures/vehicle.json")).unwrap();
    let pose = uc_pack::Transform {
        origin: [400, 0, 140],
        axes: [[0, 1_000_000, 0], [-1_000_000, 0, 0], [0, 0, 1_000_000]],
    };
    let hit = sweep_hull(&ship, &room, &pose, [400, 0, -60], &[])
        .unwrap()
        .unwrap();
    assert_eq!((hit.object, hit.distance_mm), (0, 100));
}
#[test]
fn sweeps_and_gear_support() {
    let pack = fixture();
    for shape in [
        Shape::Box { half: [10, 20, 30] },
        Shape::Capsule {
            radius: 10,
            half_segment: 20,
        },
    ] {
        let hit = sweep(
            &pack,
            Layer::Deck,
            shape,
            [100, 0, 100],
            [100, 0, -100],
            &[],
        )
        .unwrap();
        assert_eq!(
            (hit.object, hit.distance_mm, hit.normal_ppm),
            (0, 70, [0, 0, 1_000_000])
        );
        assert!(
            sweep(
                &pack,
                Layer::Deck,
                shape,
                [2000, 0, 100],
                [2000, 0, -100],
                &[]
            )
            .is_none()
        );
    }
    assert_eq!(
        support(&pack, pack.supports[0].point, 100)
            .unwrap()
            .distance_mm,
        80
    );
}
#[test]
fn grid_is_membership_and_hull_is_ignored_only_inside() {
    let mut pack = fixture();
    let mut shell = pack.objects[0].clone();
    shell.layer = Layer::Hull;
    shell.triangles = vec![[[-50, -50, 50], [50, -50, 50], [0, 50, 50]]];
    pack.objects.push(shell.clone());
    let a = [-100, -100, -100];
    let b = [100, -100, -100];
    let c = [0, 100, -100];
    let d = [0, 0, 200];
    shell.layer = Layer::Grid;
    shell.triangles = vec![[a, b, c], [a, b, d], [b, c, d], [c, a, d]];
    pack.objects.push(shell);
    assert!(in_grid(&pack, [10, 0, 80], 0));
    assert!(!in_grid(&pack, [10, 0, 280], 0));
    assert!(in_grid(&pack, [0, 0, 230], 40));
    let hit = walk(&pack, [10, 0, 80], [10, 0, -50], 1, 1, &[]).unwrap();
    assert_eq!(hit.object, 0);
    assert_eq!(hull_box(&pack).unwrap(), ([0, 0, 50], [50, 50, 0]));
}
#[test]
fn vertical_wall_through_pad_origin_is_not_a_support_surface() {
    let hit = support(&fixture(), [0, 0, 1000], 2000).unwrap();
    assert_eq!((hit.object, hit.distance_mm), (0, 1000));
}
#[test]
fn door_moves_out_of_the_passage() {
    let pack = fixture();
    let shape = Shape::Capsule {
        radius: 10,
        half_segment: 20,
    };
    assert_eq!(
        sweep(
            &pack,
            Layer::Deck,
            shape,
            [-100, 0, 200],
            [100, 0, 200],
            &[]
        )
        .unwrap()
        .distance_mm,
        90
    );
    assert!(
        sweep(
            &pack,
            Layer::Deck,
            shape,
            [-100, 0, 200],
            [100, 0, 200],
            &[true]
        )
        .is_none()
    );
    assert!(
        sweep(
            &pack,
            Layer::Deck,
            shape,
            [-100, 1000, 200],
            [100, 1000, 200],
            &[true]
        )
        .is_some()
    );
}
