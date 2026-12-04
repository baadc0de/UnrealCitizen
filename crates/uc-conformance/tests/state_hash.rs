//! The state hash is BLAKE3 over the canonical encoding (`docs/04-persistent-universe.md` §3), whatever way the rules
//! compute it (holistic review CORE-6: `World::state_hash` writes the encoding into a scratch buffer it keeps, through
//! the writer `World::encode` uses). Every state of every corpus case, under both flight models: the published hash,
//! `World::state_hash` and BLAKE3 of `World::encode` are one value.
use uc_conformance::{Command, cases};

use uc_core::executor::TICK_NANOS;

fn check<M: uc_rules::FlightModel>() -> u64 {
    let mut states = 0;
    for case in cases() {
        let commands: Vec<_> = case.commands.iter().map(Command::to_abi).collect();
        ucsim::replay_log_on::<M>(
            case.pack_digest().unwrap(),
            &commands,
            case.ticks,
            case.restore_after,
            |tick| tick * TICK_NANOS,
            |w| {
                let encoded = w.world.encode();
                let hash = *blake3::hash(&encoded).as_bytes();
                assert_eq!(w.world.state_hash(), hash, "case {} tick {}: state_hash is BLAKE3 of encode", case.name, w.row.tick);
                assert_eq!(w.row.state_hash, hash, "case {} tick {}: the published hash", case.name, w.row.tick);
                states += 1;
            },
        )
        .unwrap_or_else(|code| panic!("case {}: replay refused with {code}", case.name));
    }
    states
}

#[test]
fn every_corpus_state_hashes_as_its_encoding() {
    let states = check::<uc_rules::Reference>();
    assert!(states > 1_000, "the corpus ran: {states} states");
    check::<uc_rules::Substitute>();
}
