//! Makes the library of terrain pieces (`uc_planet::cut` has its format), or one sheet of it.
use std::{env, error::Error, path::Path};

use uc_planet::cut::{self, Source};

const USAGE: &str = "usage: pieces <folder> [--threads n] [--only <index>]";

fn main() -> Result<(), Box<dyn Error>> {
    let mut sources = cut::sources();
    let mut threads = 8;
    let mut args = env::args_os().skip(1);
    let folder = args.next().ok_or(USAGE)?;
    while let Some(option) = args.next() {
        let value = args.next().ok_or(USAGE)?;
        let value: usize = value.to_str().ok_or(USAGE)?.parse()?;
        match option.to_str() {
            Some("--threads") => threads = value,
            Some("--only") => sources = vec![*sources.get(value).ok_or("there is no such sheet")?],
            _ => return Err(USAGE.into()),
        }
    }
    let sheets = cut::make(&sources, threads, |k, sheet| {
        let Source { landscape, seed } = sources[k];
        println!("{} {seed} {}", landscape.name(), sheet.digest());
    });
    cut::write(Path::new(&folder), &sheets)?;
    println!(
        "library of {} sheets {}",
        sheets.len(),
        cut::digest(&sheets)
    );
    Ok(())
}
