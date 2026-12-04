//! Strict, ordered comparison of canonical entity fields, admissions, terminal receipts and digests. The first
//! difference is reported with its case, tick, entity and field, and the build that produced it.
use crate::{BUILD, FLAGS, Tick};
use std::fmt::Debug;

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
                format!("expected_ticks={} actual_ticks={}", expected.len(), actual.len()),
            ));
        };
        fn check<T: PartialEq + Debug>(
            diff: &dyn Fn(Option<u64>, &str, String) -> String,
            entity: Option<u64>,
            field: &str,
            a: T,
            b: T,
        ) -> Result<(), String> {
            if a == b {
                Ok(())
            } else {
                Err(diff(entity, field, format!("expected={a:?} actual={b:?}")))
            }
        }
        let d = &difference;
        check(d, None, "tick", a.tick, b.tick)?;
        for (x, y) in a.entities.iter().zip(&b.entities) {
            let id = Some(x.entity.0);
            check(d, id, "entity", x.entity, y.entity)?;
            check(d, id, "generation", x.generation, y.generation)?;
            check(d, id, "kind", x.kind, y.kind)?;
            check(d, id, "frame", x.frame, y.frame)?;
            check(d, id, "membership", x.membership, y.membership)?;
            // Velocity before position: a changed increment shows first as its cause.
            check(d, id, "vel_mm_s", x.vel_mm_s, y.vel_mm_s)?;
            check(d, id, "pos_mm", x.pos_mm, y.pos_mm)?;
            check(d, id, "sub_mm", x.sub_mm, y.sub_mm)?;
            check(d, id, "seat_holder", x.seat_holder, y.seat_holder)?;
            check(d, id, "seat_holder_generation", x.seat_holder_generation, y.seat_holder_generation)?;
        }
        let common = a.entities.len().min(b.entities.len());
        let unmatched = a.entities.get(common).or(b.entities.get(common));
        check(d, unmatched.map(|e| e.entity.0), "entities.len", a.entities.len(), b.entities.len())?;
        for (i, (x, y)) in a.admissions.iter().zip(&b.admissions).enumerate() {
            check(d, Some(x.lane.0), &format!("admissions[{i}]"), x, y)?;
        }
        check(d, None, "admissions.len", a.admissions.len(), b.admissions.len())?;
        for (i, (x, y)) in a.receipts.iter().zip(&b.receipts).enumerate() {
            let id = Some(x.lane.0);
            check(d, id, &format!("receipts[{i}].lane"), x.lane, y.lane)?;
            check(d, id, &format!("receipts[{i}].request"), x.request, y.request)?;
            check(d, id, &format!("receipts[{i}].tick"), x.tick, y.tick)?;
            check(d, id, &format!("receipts[{i}].generation"), x.generation, y.generation)?;
            check(d, id, &format!("receipts[{i}].result"), x.result, y.result)?;
            check(d, id, &format!("receipts[{i}].code"), x.code, y.code)?;
        }
        let common = a.receipts.len().min(b.receipts.len());
        let unmatched = a.receipts.get(common).or(b.receipts.get(common));
        check(d, unmatched.map(|r| r.lane.0), "receipts.len", a.receipts.len(), b.receipts.len())?;
        for (i, (x, y)) in a.events.iter().zip(&b.events).enumerate() {
            check(d, Some(x.entity.0), &format!("events[{i}]"), x, y)?;
        }
        check(d, None, "events.len", a.events.len(), b.events.len())?;
        check(d, None, "watermark", a.watermark, b.watermark)?;
        check(d, None, "lanes_hash", &a.lanes_hash, &b.lanes_hash)?;
        for (i, name) in uc_rules::encoding::PARTS.iter().enumerate() {
            check(d, None, &format!("registry.{name}"), &a.parts[i], &b.parts[i])?;
        }
        check(d, None, "state_hash", &a.state_hash, &b.state_hash)?;
        check(d, None, "receipt_hash", &a.receipt_hash, &b.receipt_hash)?;
        check(d, None, "admission_hash", &a.admission_hash, &b.admission_hash)?;
    }
    Ok(())
}
