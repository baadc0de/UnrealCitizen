//! Cube topology and the direction shared by every holder of an edge post.
use std::collections::HashSet;
use uc_planet::lattice::{PostAddr, owner, step};

const STEPS: [(i32, i32); 4] = [(-1, 0), (1, 0), (0, -1), (0, 1)];

#[test]
fn edges_have_one_direction() {
    let k = 14;
    let n = 1 << k;
    for face in 0..6 {
        for t in 0..=n {
            for (i, j) in [(0, t), (n, t), (t, 0), (t, n)] {
                let a = PostAddr::new(1, face, k, i, j);
                assert_eq!(
                    a.direction().map(f64::to_bits),
                    owner(a).direction().map(f64::to_bits),
                    "{a:?}"
                );
            }
        }
    }
}

#[test]
fn owners_and_steps() {
    let mut owners = HashSet::new();
    let mut corners = HashSet::new();
    for face in 0..6 {
        for j in 0..=16 {
            for i in 0..=16 {
                let a = PostAddr::new(255, face, 4, i, j);
                let owned = owner(a);
                assert_eq!(owner(owned), owned);
                owners.insert(owned);
                let neighbours = STEPS.map(|(di, dj)| step(a, di, dj));
                for b in neighbours {
                    assert_ne!(owner(b), owned);
                    assert_eq!(b.parts().0, 255);
                    assert!(
                        STEPS
                            .iter()
                            .any(|&(di, dj)| owner(step(b, di, dj)) == owned)
                    );
                }
                if (i == 0 || i == 16) && (j == 0 || j == 16) {
                    corners.insert(owned);
                    assert_eq!(HashSet::from(neighbours.map(owner)).len(), 3);
                }
            }
        }
    }
    assert_eq!(owners.len(), 1538);
    assert_eq!(corners.len(), 8);

    let k = 18;
    let n = 1 << k;
    for face in 0..6 {
        for t in [0, 1, n / 3, n / 2, n - 1, n] {
            for (i, j) in [(0, t), (n, t), (t, 0), (t, n), (n / 2, t)] {
                let a = PostAddr::new(2, face, k, i, j);
                let p = a.place(100_000);
                for (di, dj) in STEPS {
                    let q = step(a, di, dj).place(100_000);
                    let squared: i64 = (0..3).map(|axis| (p[axis] - q[axis]).pow(2)).sum();
                    let metres = libm::sqrt(squared as f64) / 1024.0;
                    assert!((0.2..=1.5).contains(&metres), "{a:?} {di} {dj} {metres}");
                }
            }
        }
    }
}
