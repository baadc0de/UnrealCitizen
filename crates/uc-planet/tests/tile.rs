//! Tile geometry and fixed-detail fields on the small corpus body.
use uc_planet::{Node, Planet, PostAddr, TILE_SIDE, step};

const CELLS: u32 = 64;

fn index(i: u32, j: u32) -> usize {
    (j as usize + 1) * TILE_SIDE + i as usize + 1
}

#[test]
fn tile_heights_match_posts() {
    let planet = Planet::test_body();
    let level = planet.k() - 6;
    let (ci, cj) = (47, 134);
    let tile = planet.tile(Node::new(0, 0, level, ci, cj)).unwrap();
    assert_eq!(tile.positions_mm.len(), TILE_SIDE * TILE_SIDE);
    assert_eq!(tile.heights_mm.len(), TILE_SIDE * TILE_SIDE);
    assert_eq!(tile.surface.len(), TILE_SIDE * TILE_SIDE);
    let mut range = [i32::MAX, i32::MIN];
    for j in 0..=CELLS {
        for i in 0..=CELLS {
            let a = PostAddr::new(0, 0, planet.k(), ci * CELLS + i, cj * CELLS + j);
            let h = planet.post(a, planet.k()).height_mm;
            assert_eq!(tile.heights_mm[index(i, j)], h);
            range = [range[0].min(h), range[1].max(h)];
            let d = a.direction();
            let p = tile.positions_mm[index(i, j)];
            for axis in 0..3 {
                let world = tile.center_mm[axis]
                    + (0..3)
                        .map(|k| tile.axes[k][axis] * f64::from(p[k]))
                        .sum::<f64>();
                assert!((world - d[axis] * f64::from(10_000_000 + h)).abs() < 0.1);
            }
        }
    }
    assert_eq!(tile.height_range_mm, range);
    assert!(
        tile.positions_mm[index(32, 32)]
            .iter()
            .all(|x| x.abs() < 0.1)
    );
    assert!(planet.tile(Node::new(1, 0, level, ci, cj)).is_none());
    assert!(planet.tile(Node::new(0, 0, level + 1, ci, cj)).is_none());
}

#[test]
fn border_uses_the_posts_across_the_face_edge() {
    let planet = Planet::test_body();
    let tile = planet.tile(Node::new(0, 0, 5, 31, 20)).unwrap();
    for j in 0..=CELLS {
        let edge = PostAddr::new(0, 0, 11, 1 << 11, 20 * CELLS + j);
        let next = step(edge, 1, 0);
        assert_ne!(next.parts().1, edge.parts().1);
        assert_eq!(
            tile.heights_mm[index(CELLS, j) + 1],
            planet.post(next, 11).height_mm
        );
    }
}

#[test]
fn skirts_cover_the_mountain_edge_at_both_neighbour_details() {
    let planet = Planet::test_body();
    let tile = planet.tile(Node::new(0, 0, 4, 15, 9)).unwrap();
    let edge = |j| i64::from(tile.heights_mm[index(CELLS, j)]);
    // +X's positive U edge is +Y's positive V edge, in increasing order.
    let across = |level, i| PostAddr::new(0, 2, level, i, 1 << level);
    let neighbour = planet.tile_heights(Node::new(0, 2, 3, 4, 7)).unwrap();
    let coarse = |j| i64::from(neighbour.heights_mm[index(32 + j, CELLS)]);
    let mut gap = 0;
    for j in 0..=CELLS {
        let c = j / 2;
        let height = if j % 2 == 0 {
            2 * coarse(c)
        } else {
            coarse(c) + coarse(c + 1)
        };
        let difference = 2 * edge(j) - height;
        assert!(difference <= 2 * i64::from(tile.skirt_mm));
        assert!(-difference <= 2 * i64::from(neighbour.skirt_mm));
        gap = gap.max(difference.abs());
    }
    for j in 0..=2 * CELLS {
        let c = j / 2;
        let height = if j % 2 == 0 {
            2 * edge(c)
        } else {
            edge(c) + edge(c + 1)
        };
        let finer = planet.post(across(11, 9 * 128 + j), 11).height_mm;
        gap = gap.max((2 * i64::from(finer) - height).abs());
    }
    assert!(gap > 2_000);
    assert!(2 * i64::from(tile.skirt_mm) >= gap + 40);
}

#[test]
fn surface_fields_are_identical_through_three_levels() {
    let planet = Planet::test_body();
    let [a, b, c] = [(2, 0, 0), (3, 1, 0), (4, 3, 1)]
        .map(|(level, i, j)| planet.tile(Node::new(0, 0, level, i, j)).unwrap());
    let mut has_wall = false;
    for j in 0..=16 {
        for i in 0..=16 {
            let field = c.surface[index(i * 4, j * 4)];
            assert_eq!(field, a.surface[index(48 + i, 16 + j)]);
            assert_eq!(field, b.surface[index(32 + i * 2, 32 + j * 2)]);
            has_wall |= field.wall_q16 > 0 && field.slope_q16 > 0;
        }
    }
    assert!(has_wall);
}
