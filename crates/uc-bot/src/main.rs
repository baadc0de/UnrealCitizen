//! Headless fixed-clock replay gate for the two approved targets.
use std::{env, process::ExitCode};
use uc_conformance::{BUILD, FLAGS, cases, compare, expected, identities, perturbed, replay};

fn run() -> Result<(), String> {
    let args: Vec<_> = env::args().skip(1).collect();
    let cases = match args.as_slice() {
        [] => cases(),
        [arg] if arg == "--perturbed" => vec![perturbed()],
        _ => return Err("usage: uc-bot [--perturbed]".into()),
    };
    let mut golden = expected();
    eprintln!("build={BUILD} flags={FLAGS:?}");
    println!("{}", identities());
    let mut total = 0;
    for case in &cases {
        let rows = replay(case)?;
        let baseline = golden
            .remove(&case.name)
            .ok_or_else(|| format!("missing or duplicate case {}", case.name))?;
        compare(&case.name, &baseline, &rows)?;
        for row in &rows {
            println!(
                "{} {} {} {}",
                case.name, row.tick, row.state_hash, row.receipt_hash
            );
        }
        total += rows.len();
    }
    if args.is_empty() && !golden.is_empty() {
        return Err(format!("unplayed cases: {:?}", golden.keys()));
    }
    let mut count = cases.len();
    if args.is_empty() {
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
