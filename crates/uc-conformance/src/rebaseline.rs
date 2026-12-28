//! WP-F5 §5.2's re-baseline for the model tags (`REF` and `SUB` version 2, PR 2): every live ship encodes its model's
//! tag, so every witness holding a ship has a new state hash even where its motion is unchanged. The earlier runs are
//! frozen here per tick as their state hash (BLAKE3 of the whole registry encoding) and one digest of the rest of the
//! row (entities, admissions, receipts, events, watermark, lanes and the receipt and admission hashes):
//! - `corpus/baselines/f5-pr1-reference.json`, `f5-pr1-substitute.json`: the reviewed PR 1 run (`9bf94bb`);
//! - `corpus/baselines/pre-f5-reference.json`: the run before WP-F5 (`2c2105c`, WP-F4's cases at the registry encoding
//!   version 3 that WP-F3 introduced).
//!
//! A **tag-only** case is replayed now and, tick by tick, its registry encoding is decoded, every ship's tag is checked
//! to be the new one and set to the old one, and the re-encoded bytes must hash to the frozen state hash and parts; the
//! rest of the row must equal the frozen digest. So the only difference allowed is the tag, checked directly. Cases whose
//! motion changes in air are listed and must differ; PR 2's new cases have no earlier run.
//!
//! WP-F6 PR 2 (§12 "The frozen baselines"): registry encoding 4 adds each ship's quantum state. Every comparison first
//! projects the encoding to encoding 3 (`uc_rules::encoding::project_v3`, which asserts each ship's quantum state is the
//! created one), then normalises the tags. PR 1's merged run (`32220b7`) is frozen as
//! `corpus/baselines/f6-pr1-reference.json` and `f6-pr1-substitute.json`: every case outside [`NEW_IN_F6`] equals it
//! after the projection alone (no tag change). F6's own cases ([`NEW_IN_F6`]) are in the corpus and in no frozen file.
//!
//! WP-F8 PR 2 (§10 "The frozen corpus across encoding 5"): registry encoding 5 adds the walker kind and each ship's sparse
//! aperture and lift lists. `uc_rules::encoding::project_v4` asserts the F8 rows are the created ones (no walker, every
//! list empty) and writes encoding 4; `project_v3` composes it. F8 PR 1's merged run (`3bb27fe`) is frozen as
//! `corpus/baselines/f8-pr1-reference.json` and `f8-pr1-substitute.json`: every case outside [`NEW_IN_F8`] and
//! [`CHANGED_BY_F8`] equals it byte for byte after the projection, under both models.
use crate::{Case, Tick, hex};
use serde::{Deserialize, Serialize};
use std::collections::BTreeMap;

/// One frozen witness row.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Frozen {
    pub tick: u64,
    pub state_hash: String,
    /// BLAKE3 of the row's JSON with `state_hash` and `parts` emptied.
    pub rest: String,
}

/// The row's digest without its state and part hashes.
pub fn rest(row: &Tick) -> String {
    let mut r = row.clone();
    r.state_hash.clear();
    r.parts = Default::default();
    hex(*blake3::hash(serde_json::to_string(&r).expect("a row serializes").as_bytes()).as_bytes())
}

/// A witness file (`expected.json`'s shape) frozen per row.
pub fn freeze(witnesses: &BTreeMap<String, Vec<Tick>>) -> BTreeMap<String, Vec<Frozen>> {
    witnesses
        .iter()
        .map(|(name, rows)| {
            let frozen = rows
                .iter()
                .map(|r| Frozen { tick: r.tick, state_hash: r.state_hash.clone(), rest: rest(r) })
                .collect();
            (name.clone(), frozen)
        })
        .collect()
}

/// The frozen file's text: one case per line.
pub fn frozen_text(frozen: &BTreeMap<String, Vec<Frozen>>) -> String {
    let lines: Vec<String> = frozen
        .iter()
        .map(|(name, rows)| format!("{}: {}", serde_json::to_string(name).unwrap(), serde_json::to_string(rows).unwrap()))
        .collect();
    format!("{{\n{}\n}}\n", lines.join(",\n"))
}

/// The model tags before PR 2.
pub const REF_V1: u32 = 0x5245_4601;
pub const SUB_V1: u32 = 0x5355_4201;

/// Cases whose motion changes in air (§5.2): their own expected results, reviewed as new behaviour. `body-spin`'s ship
/// flies 10 m above the city (866 m up, in the body's air). `grid-crossing` is not among them: its legs run at the grid's
/// 2,000 km edge, beyond the 1,080 km atmosphere, so it is tag-only (the acceptance run from 1,050 km is
/// `acceptance::round_trip`, not this case).
pub const CHANGED_IN_AIR: [&str; 1] = ["body-spin"];
/// PR 2's new cases: no earlier run.
pub const NEW_IN_PR2: [&str; 3] = ["aero-cruise", "free-fall", "terminal"];
/// WP-F6 PR 2's cases: no earlier run. Every `quantum-*` case of the corpus.
pub const NEW_IN_F6: [&str; 10] = [
    "quantum-abort",
    "quantum-batch",
    "quantum-calibration",
    "quantum-dropped",
    "quantum-leg",
    "quantum-long",
    "quantum-refusals",
    "quantum-same-frame",
    "quantum-short",
    "quantum-states",
];
/// WP-F8 PR 2's cases: no earlier run (the `walk-*` cases, `walk_cases.rs`).
pub const NEW_IN_F8: [&str; 15] = [
    "walk-door",
    "walk-flat",
    "walk-frame-switch",
    "walk-frame-switch-rolled",
    "walk-ground-contact",
    "walk-jump",
    "walk-jump-carriage",
    "walk-jump-rising",
    "walk-lift",
    "walk-place",
    "walk-sensor",
    "walk-slope",
    "walk-slope-45",
    "walk-stairs",
    "walk-wall",
];
/// Earlier cases WP-F8 PR 2 changes on purpose, each with its reason: none (the fixtures' `interior` sections and digests
/// are PR 1's, and their vehicle grids carry no gravity).
pub const CHANGED_BY_F8: [&str; 0] = [];
/// WP-P5's distance-based lift profile changes the ground-contact leg, jumps from the moving carriage and the full ride.
pub const CHANGED_BY_P5: [&str; 4] = ["walk-ground-contact", "walk-jump-carriage", "walk-jump-rising", "walk-lift"];
/// Cases PR 1 changed (§8 PR 1: the rotating link's new bound) or added: not compared with the run before WP-F5.
pub const CHANGED_OR_ADDED_IN_PR1: [&str; 6] = ["body-spin", "crossing", "grid-crossing", "hover-body", "hover-grid", "rotating"];

/// The case replayed under model `M`, with each tick's row and its registry encoding.
pub fn replay_encoded<M: uc_rules::FlightModel>(case: &Case) -> Vec<(Tick, Vec<u8>)> {
    let rows = crate::replay_model::<M>(case).expect("the case replays");
    let commands: Vec<_> = case.commands.iter().map(crate::Command::to_abi).collect();
    let mut encodings = Vec::new();
    ucsim::replay_log_on::<M>(
        case.pack_digest().unwrap(),
        &commands,
        case.ticks,
        case.restore_after,
        |tick| tick * uc_core::executor::TICK_NANOS,
        |w| encodings.push(w.world.encode()),
    )
    .expect("the case replays");
    rows.into_iter().zip(encodings).collect()
}

/// Compare a case's run with WP-F8 PR 1's frozen run through the encoding-4 projection (WP-F8 §10): the first difference,
/// or the number of ticks compared.
#[cfg(test)]
pub fn projected_v4(now: &[(Tick, Vec<u8>)], then: &[Frozen]) -> Result<usize, String> {
    if now.len() != then.len() {
        return Err(format!("{} ticks now, {} then", now.len(), then.len()));
    }
    for ((row, bytes), old) in now.iter().zip(then) {
        let projected = uc_rules::encoding::project_v4(bytes).map_err(|e| format!("tick {}: {e}", row.tick))?;
        let state = hex(*blake3::hash(&projected).as_bytes());
        if row.tick != old.tick || state != old.state_hash {
            return Err(format!("tick {}: the projected encoding differs", row.tick));
        }
        let mut r = row.clone();
        r.parts = uc_rules::encoding::part_hashes(&projected).expect("its own encoding").map(hex);
        r.state_hash = state;
        if rest(&r) != old.rest {
            return Err(format!("tick {}: the row (entities, receipts, admissions, events, lanes) differs", row.tick));
        }
    }
    Ok(now.len())
}

/// Compare a tag-only case's run with a frozen run: returns the first difference, or the number of ships checked. The
/// encoding is projected to encoding 3 first (WP-F6 §12; every ship's quantum state must be the created one). With
/// `new_tag == old_tag` it is the projection alone (PR 1's frozen run).
#[cfg(test)]
pub fn tag_only(now: &[(Tick, Vec<u8>)], then: &[Frozen], new_tag: u32, old_tag: u32) -> Result<usize, String> {
    if now.len() != then.len() {
        return Err(format!("{} ticks now, {} then", now.len(), then.len()));
    }
    let mut ships = 0;
    for ((row, bytes), old) in now.iter().zip(then) {
        let mut d = uc_rules::encoding::decode(bytes).map_err(|e| format!("tick {}: {e:?}", row.tick))?;
        for (id, e) in d.entities.iter_mut() {
            if let Some(ship) = e.ship.as_mut() {
                if ship.model.tag != new_tag {
                    return Err(format!("tick {}: ship {} has tag {:#x}, not {new_tag:#x}", row.tick, id.0, ship.model.tag));
                }
                ship.model.tag = old_tag;
                ships += 1;
            }
        }
        let normalised = uc_rules::encoding::project_v3(&uc_rules::encoding::encode(&d.registry, d.entities.iter()))
            .map_err(|e| format!("tick {}: {e}", row.tick))?;
        let state = hex(*blake3::hash(&normalised).as_bytes());
        if row.tick != old.tick || state != old.state_hash {
            let parts = uc_rules::encoding::part_hashes(&normalised).expect("its own encoding").map(hex);
            return Err(format!("tick {}: the tag-normalised encoding differs (its parts now {parts:?})", row.tick));
        }
        if rest(row) != old.rest {
            return Err(format!("tick {}: the row (entities, receipts, admissions, events, lanes) differs", row.tick));
        }
    }
    Ok(ships)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cases;

    fn frozen(text: &str) -> BTreeMap<String, Vec<Frozen>> {
        serde_json::from_str(text).expect("a frozen baseline")
    }

    /// Regenerate a frozen baseline from an earlier run's witness file (for review; the committed ones were made from
    /// `git show 9bf94bb:crates/uc-conformance/corpus/expected.json` and its substitute, and from `2c2105c`'s):
    /// `UC_FREEZE_FROM=<expected.json> UC_FREEZE_TO=<baseline.json> cargo test -p uc-conformance --lib freeze -- --ignored`.
    #[test]
    #[ignore = "a tool: regenerates a frozen baseline from an earlier witness file"]
    fn freeze_a_witness_file() {
        let from = std::env::var("UC_FREEZE_FROM").expect("UC_FREEZE_FROM");
        let to = std::env::var("UC_FREEZE_TO").expect("UC_FREEZE_TO");
        let witnesses: BTreeMap<String, Vec<Tick>> = serde_json::from_str(&std::fs::read_to_string(from).unwrap()).unwrap();
        std::fs::write(to, frozen_text(&freeze(&witnesses))).unwrap();
    }

    /// WP-F5 §5.2 (review r6–r8): every case of the corpus is classified, each tag-only case equals the reviewed PR 1
    /// run (and the vacuum fixtures unchanged since WP-F4 equal the run before WP-F5 too) byte for byte once the tags
    /// are normalised, under both models; the cases whose motion changes in air do differ.
    #[test]
    fn tag_only_cases_differ_from_the_earlier_runs_only_by_the_model_tag() {
        let pr1_ref = frozen(include_str!("../corpus/baselines/f5-pr1-reference.json"));
        let pr1_sub = frozen(include_str!("../corpus/baselines/f5-pr1-substitute.json"));
        let f6_ref = frozen(include_str!("../corpus/baselines/f6-pr1-reference.json"));
        let f6_sub = frozen(include_str!("../corpus/baselines/f6-pr1-substitute.json"));
        let pre_f5 = frozen(include_str!("../corpus/baselines/pre-f5-reference.json"));
        let mut report = vec![];
        for case in cases() {
            let name = case.name.as_str();
            // WP-F8 PR 2's cases postdate every run this gate compares (the F8 gate below checks them).
            if NEW_IN_F8.contains(&name) {
                continue;
            }
            if NEW_IN_F6.contains(&name) {
                for f in [&pr1_ref, &pr1_sub, &pre_f5, &f6_ref, &f6_sub] {
                    assert!(!f.contains_key(name), "{name} is new in WP-F6 and in no frozen file");
                }
                report.push(format!("{name}: new in WP-F6"));
                continue;
            }
            // WP-F6 PR 2: every other case equals PR 1's run byte for byte after the projection (the tags are PR 1's own).
            assert!(f6_ref.contains_key(name) && f6_sub.contains_key(name), "{name} is compared with PR 1's run");
            let now_ref = replay_encoded::<uc_rules::Reference>(&case);
            let now_sub = replay_encoded::<uc_rules::Substitute>(&case);
            tag_only(&now_ref, &f6_ref[name], uc_rules::flight::reference::TAG, uc_rules::flight::reference::TAG)
                .unwrap_or_else(|e| panic!("{name} under the reference model against WP-F6 PR 1: {e}"));
            tag_only(&now_sub, &f6_sub[name], uc_rules::flight::substitute::TAG, uc_rules::flight::substitute::TAG)
                .unwrap_or_else(|e| panic!("{name} under the substitute against WP-F6 PR 1: {e}"));
            if NEW_IN_PR2.contains(&name) {
                assert!(!pr1_ref.contains_key(name), "{name} is new in PR 2");
                report.push(format!("{name}: equal to WP-F6 PR 1 (new in WP-F5 PR 2)"));
                continue;
            }
            let vs_pr1_ref = tag_only(&now_ref, &pr1_ref[name], uc_rules::flight::reference::TAG, REF_V1);
            let vs_pr1_sub = tag_only(&now_sub, &pr1_sub[name], uc_rules::flight::substitute::TAG, SUB_V1);
            if CHANGED_IN_AIR.contains(&name) {
                assert!(vs_pr1_ref.is_err() && vs_pr1_sub.is_err(), "{name} flies through air and changes");
                report.push(format!("{name}: changed in air ({} / {})", vs_pr1_ref.unwrap_err(), vs_pr1_sub.unwrap_err()));
                continue;
            }
            let ships = vs_pr1_ref.unwrap_or_else(|e| panic!("{name} under the reference model against PR 1: {e}"));
            vs_pr1_sub.unwrap_or_else(|e| panic!("{name} under the substitute against PR 1: {e}"));
            let mut line = format!("{name}: tag only against PR 1 ({ships} ship rows)");
            if !CHANGED_OR_ADDED_IN_PR1.contains(&name) {
                tag_only(&now_ref, &pre_f5[name], uc_rules::flight::reference::TAG, REF_V1)
                    .unwrap_or_else(|e| panic!("{name} against the run before WP-F5: {e}"));
                line += " and before WP-F5";
            }
            report.push(line);
        }
        // Every WP-F6 case is in the corpus.
        for name in NEW_IN_F6 {
            assert!(cases().iter().any(|c| c.name == name), "{name} is in the corpus");
        }
        // Every frozen case is still in the corpus (PR 1's too).
        for name in f6_ref.keys() {
            assert!(cases().iter().any(|c| &c.name == name), "{name} left the corpus");
        }
        for name in pr1_ref.keys() {
            assert!(cases().iter().any(|c| &c.name == name), "{name} left the corpus");
        }
        println!("{}", report.join("\n"));
    }

    /// WP-F8 §10 "The frozen corpus across encoding 5": every case is classified; each case outside `NEW_IN_F8` and
    /// `CHANGED_BY_F8` equals F8 PR 1's merged run byte for byte after the encoding-4 projection, under both models; each
    /// `CHANGED_BY_F8` case does differ; the `NEW_IN_F8` cases are in the corpus and in no frozen file.
    #[test]
    fn earlier_cases_equal_f8_pr1_through_the_encoding_4_projection() {
        let f8_ref = frozen(include_str!("../corpus/baselines/f8-pr1-reference.json"));
        let f8_sub = frozen(include_str!("../corpus/baselines/f8-pr1-substitute.json"));
        let mut compared = 0;
        for case in cases() {
            let name = case.name.as_str();
            if NEW_IN_F8.contains(&name) {
                assert!(!f8_ref.contains_key(name) && !f8_sub.contains_key(name), "{name} is new in WP-F8 PR 2");
                continue;
            }
            assert!(f8_ref.contains_key(name) && f8_sub.contains_key(name), "{name} is compared with F8 PR 1's run");
            let now_ref = projected_v4(&replay_encoded::<uc_rules::Reference>(&case), &f8_ref[name]);
            let now_sub = projected_v4(&replay_encoded::<uc_rules::Substitute>(&case), &f8_sub[name]);
            if CHANGED_BY_F8.contains(&name) {
                assert!(now_ref.is_err() && now_sub.is_err(), "{name} is listed as changed by WP-F8 and must differ");
                continue;
            }
            now_ref.unwrap_or_else(|e| panic!("{name} under the reference model against F8 PR 1: {e}"));
            now_sub.unwrap_or_else(|e| panic!("{name} under the substitute against F8 PR 1: {e}"));
            compared += 1;
        }
        for name in NEW_IN_F8 {
            assert!(cases().iter().any(|c| c.name == name), "{name} is in the corpus");
        }
        for name in f8_ref.keys() {
            assert!(cases().iter().any(|c| &c.name == name), "{name} left the corpus");
        }
        assert!(compared > 0);
    }
}

