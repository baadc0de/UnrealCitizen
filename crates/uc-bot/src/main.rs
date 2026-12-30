//! Headless fixed-clock replay gate for the two approved targets.
use std::{env, process::ExitCode};
use uc_conformance::{
    BUILD, FLAGS, cases, compare, expected, expected_substitute, identities, perturbed, replay, replay_substitute,
};

fn run() -> Result<(), String> {
    let args: Vec<_> = env::args().skip(1).collect();
    if args == ["--planet-witness"] {
        println!("{}", uc_planet::witness());
        return Ok(());
    }
    if let [flag, path] = args.as_slice()
        && flag == "--pack"
    {
        println!("{}", uc_conformance::contact::file(path)?);
        return Ok(());
    }
    if let [flag, ship, station] = args.as_slice()
        && flag == "--landing"
    {
        println!("{}", uc_conformance::contact::pair(ship, station)?);
        return Ok(());
    }
    // WP-N6b Contact gate: the script with the rules' outcomes (JSON), and its comparison with Unreal's outcomes.
    if let [flag, ship, station] = args.as_slice()
        && flag == "--contact-gate"
    {
        println!("{}", uc_conformance::gate::rules(ship, station)?);
        return Ok(());
    }
    if let [flag, packs @ ..] = args.as_slice()
        && flag == "--section-digests"
        && !packs.is_empty()
    {
        for pack in packs {
            println!("{}", uc_conformance::gate::section_digests(pack)?);
        }
        return Ok(());
    }
    // WP-F6 §12 "The real route": the prepared scenario record (its placement names the ship and its pad); exits
    // non-zero on any failed assertion.
    if let [flag, record, rest @ ..] = args.as_slice()
        && flag == "--quantum-route"
        && rest.len() <= 2
    {
        let placement = rest.get(1).map(|p| p.parse::<usize>().map_err(|e| format!("placement: {e}"))).transpose()?;
        let (lines, pass) = uc_conformance::quantum::route(record, rest.first().map(String::as_str), placement)?;
        println!("{lines}");
        return if pass { Ok(()) } else { Err("quantum route: a failed assertion".into()) };
    }
    // WP-F8 §9.3 (Astra r4 of PR #107, finding 11): the 10-minute C2 walk on a prepared scenario's recorded bundle, a
    // state hash every 600 ticks, compared across targets by `check_determinism.ps1 -WalkC2`.
    if let [flag, record, rest @ ..] = args.as_slice()
        && flag == "--walk-c2"
        && rest.len() <= 1
    {
        for line in uc_conformance::walk::c2(record, rest.first().map(String::as_str))? {
            println!("{line}");
        }
        return Ok(());
    }
    // WP-F7 §16 PR 1: a prepared scenario's content resources and §3.3's figures, compared across targets by
    // `check_determinism.ps1 -Landing`.
    if let [flag, record, rest @ ..] = args.as_slice()
        && flag == "--content-resources"
        && rest.len() <= 1
    {
        for line in uc_conformance::landing::route(record, rest.first().map(String::as_str))? {
            println!("{line}");
        }
        return Ok(());
    }
    // WP-F8 §8 (finding r12-3): a placement's resting transform on a pad, for the contact gate's pose witness.
    if let [flag, vehicle, environment, pad] = args.as_slice()
        && flag == "--resting"
    {
        println!("{}", uc_conformance::contact::resting(vehicle, environment, pad)?);
        return Ok(());
    }
    if let [flag, pack, digest] = args.as_slice()
        && flag == "--session-pack"
    {
        println!("{}", uc_conformance::gate::session(pack, digest)?);
        return Ok(());
    }
    if let [flag, ship, station, rules, unreal] = args.as_slice()
        && flag == "--contact-compare"
    {
        let (report, pass) = uc_conformance::gate::compare_files(ship, station, rules, unreal)?;
        println!("{report}");
        return if pass {
            Ok(())
        } else {
            Err("contact gate: disagreements".into())
        };
    }
    let cases = match args.as_slice() {
        [] => cases(),
        [arg] if arg == "--perturbed" => vec![perturbed()],
        _ => {
            return Err(
                "usage: uc-bot [--planet-witness | --perturbed | --quantum-route RECORD [BUNDLE [PLACEMENT]] | --walk-c2 RECORD [BUNDLE] | --content-resources RECORD [BUNDLE] | --pack FILE | --landing VEHICLE ENVIRONMENT | --contact-gate VEHICLE ENVIRONMENT | --session-pack PACK DIGEST | --resting VEHICLE ENVIRONMENT PAD | --contact-compare VEHICLE ENVIRONMENT RULES UNREAL]".into(),
            );
        }
    };
    let mut golden = expected();
    eprintln!("build={BUILD} flags={FLAGS:?}");
    println!("{}", identities());
    println!("{}", uc_conformance::world::witness());
    println!("{}", uc_conformance::terrain::witness());
    println!("{}", uc_valley::witness().map_err(|error| format!("{error:#}"))?);
    println!("{}", uc_planet::witness());
    println!("{}", uc_planet::sky::witness());
    println!("{}", uc_conformance::environment::witness());
    println!("{}", uc_conformance::environment::aero_witness());
    for line in uc_conformance::environment::published() {
        println!("{line}");
    }
    for line in uc_conformance::quantum::witness() {
        println!("{line}");
    }
    for line in uc_conformance::walk::witness() {
        println!("{line}");
    }
    for line in uc_conformance::landing::witness() {
        println!("{line}");
    }
    let mut total = 0;
    for case in &cases {
        let rows = replay(case)?;
        let baseline = golden
            .remove(&case.name)
            .ok_or_else(|| format!("missing or duplicate case {}", case.name))?;
        compare(&case.name, &baseline, &rows)?;
        for row in &rows {
            println!(
                "{} {} {} {} {}",
                case.name, row.tick, row.state_hash, row.receipt_hash, row.admission_hash
            );
            // WP-F6 §12: each quantum event with its incarnation's state at the end of the tick, joined by entity and
            // generation (an incarnation destroyed in the tick says so).
            for line in uc_conformance::quantum_event_lines(&case.name, row) {
                println!("{line}");
            }
        }
        total += rows.len();
    }
    if args.is_empty() && !golden.is_empty() {
        return Err(format!("unplayed cases: {:?}", golden.keys()));
    }
    let mut count = cases.len();
    if args.is_empty() {
        // The same log under the substitute flight model (WP-F4 §5): the seam replays equally on both targets. These
        // lines are compared across targets (check_determinism.ps1); the game's library runs the reference model only,
        // so they are not in the PASS count, which counts what every runner replays.
        let mut golden = expected_substitute();
        for case in &cases {
            let rows = replay_substitute(case)?;
            let name = format!("substitute/{}", case.name);
            let baseline = golden.remove(&case.name).ok_or_else(|| format!("missing case {name}"))?;
            compare(&name, &baseline, &rows)?;
            for row in &rows {
                println!("{name} {} {} {} {}", row.tick, row.state_hash, row.receipt_hash, row.admission_hash);
            }
        }
        println!("{}", uc_conformance::contact::fixture()?);
        for (name, rows) in uc_conformance::arbitration::verify()? {
            count += 1;
            total += rows.len();
            for (tick, state, receipts) in rows {
                println!("{name} {tick} {state} {receipts}");
            }
        }
        // WP-F9 §9: the incarnation cases on the privately stepped strict fixture, compared across targets.
        for (name, rows) in uc_conformance::incarnation::verify()? {
            count += 1;
            total += rows.len();
            for (tick, state, receipts) in rows {
                println!("{name} {tick} {state} {receipts}");
            }
        }
    }
    println!("PASS {count} cases {total} ticks");
    Ok(())
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}
