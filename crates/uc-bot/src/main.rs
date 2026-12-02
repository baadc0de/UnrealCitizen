//! Headless fixed-clock replay gate for the two approved targets.
use std::{env, process::ExitCode};
use uc_conformance::{
    BUILD, FLAGS, cases, compare, expected, expected_substitute, identities, perturbed, replay, replay_substitute,
};

fn run() -> Result<(), String> {
    let args: Vec<_> = env::args().skip(1).collect();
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
                "usage: uc-bot [--perturbed | --quantum-route RECORD [BUNDLE [PLACEMENT]] | --pack FILE | --landing VEHICLE ENVIRONMENT | --contact-gate VEHICLE ENVIRONMENT | --session-pack PACK DIGEST | --contact-compare VEHICLE ENVIRONMENT RULES UNREAL]".into(),
            );
        }
    };
    let mut golden = expected();
    eprintln!("build={BUILD} flags={FLAGS:?}");
    println!("{}", identities());
    println!("{}", uc_conformance::world::witness());
    println!("{}", uc_conformance::terrain::witness());
    println!("{}", uc_conformance::environment::witness());
    println!("{}", uc_conformance::environment::aero_witness());
    for line in uc_conformance::environment::published() {
        println!("{line}");
    }
    for line in uc_conformance::quantum::witness() {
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
            // WP-F6 §12: each quantum event with the tick's final state of its entity (frame, membership, the full signed
            // position in s-units).
            for e in row.events.iter().filter(|e| e.code >= 64) {
                let at = row.entities.iter().find(|x| x.entity == e.entity);
                let (frame, membership, pos) = at.map_or((0, 0, [0i128; 3]), |x| {
                    (x.frame, x.membership.0, std::array::from_fn(|i| i128::from(x.pos_mm[i]) * 3_600_000 + i128::from(x.s_um3600[i])))
                });
                println!("quantum {} {} {} {} frame={frame} membership={membership} pos={pos:?}", case.name, row.tick, e.code, e.entity.0);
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
