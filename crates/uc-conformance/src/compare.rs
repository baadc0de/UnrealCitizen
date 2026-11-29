//! Strict, ordered comparison of canonical body fields, terminal receipts and ABI digests.
use crate::{BUILD, FLAGS, Tick};

pub fn compare(case: &str, expected: &[Tick], actual: &[Tick]) -> Result<(), String> {
    for index in 0..expected.len().max(actual.len()) {
        let pair = (expected.get(index), actual.get(index));
        let tick = pair.0.or(pair.1).unwrap().tick;
        let difference = |entity: Option<u64>, field: &str, detail: String| {
            let entity = entity.map_or_else(|| "all".to_owned(), |id| id.to_string());
            format!(
                "case={case} tick={tick} entity={entity} field={field} {detail} build={BUILD} flags={FLAGS:?}"
            )
        };
        let (Some(a), Some(b)) = pair else {
            return Err(difference(
                None,
                "tick",
                format!(
                    "expected_ticks={} actual_ticks={}",
                    expected.len(),
                    actual.len()
                ),
            ));
        };
        macro_rules! check {
            ($entity:expr, $field:expr, $a:expr, $b:expr) => {
                if $a != $b {
                    return Err(difference(
                        $entity,
                        $field,
                        format!("expected={} actual={}", $a, $b),
                    ));
                }
            };
        }
        check!(None, "tick", a.tick, b.tick);
        for (x, y) in a.bodies.iter().zip(&b.bodies) {
            let id = Some(x.entity);
            check!(id, "entity", x.entity, y.entity);
            check!(id, "x_mm", x.x_mm, y.x_mm);
            check!(id, "vx_mm_s", x.vx_mm_s, y.vx_mm_s);
            check!(id, "remainder", x.remainder, y.remainder);
            check!(id, "seat_owner", x.seat_owner, y.seat_owner);
        }
        let common = a.bodies.len().min(b.bodies.len());
        let unmatched = a.bodies.get(common).or(b.bodies.get(common));
        check!(
            unmatched.map(|b| b.entity),
            "bodies.len",
            a.bodies.len(),
            b.bodies.len()
        );
        for (i, (x, y)) in a.receipts.iter().zip(&b.receipts).enumerate() {
            let id = Some(x.entity);
            check!(id, &format!("receipts[{i}].entity"), x.entity, y.entity);
            check!(
                id,
                &format!("receipts[{i}].request_id"),
                x.request_id,
                y.request_id
            );
            check!(id, &format!("receipts[{i}].tick"), x.tick, y.tick);
            check!(id, &format!("receipts[{i}].code"), x.code, y.code);
        }
        let common = a.receipts.len().min(b.receipts.len());
        let unmatched = a.receipts.get(common).or(b.receipts.get(common));
        check!(
            unmatched.map(|r| r.entity),
            "receipts.len",
            a.receipts.len(),
            b.receipts.len()
        );
        check!(None, "state_hash", a.state_hash, b.state_hash);
        check!(None, "receipt_hash", a.receipt_hash, b.receipt_hash);
    }
    Ok(())
}
