//! The corpus case reader's contract, shared by both runners (WP-F5 code review r11): `corpus/case-parsing.json` lists
//! case texts with the Rust runner's verdict (serde's reading of [`Case`] and [`Command`], then [`replay`]), and the
//! Unreal runner (`UnrealCitizen.Sim.CaseParsing`) must reach the same verdict on each. The inputs cover the schema's
//! edges: missing, null, repeated, unknown and miscased keys; wrong JSON types; number spellings and ranges; id texts;
//! the payload's length; the restore boundary and the log's order. The file is generated here from the templates
//! below and checked in (`UC_REBASELINE=1` rewrites it).
use super::*;

/// A command the toy admits (the `coast` case's create), as JSON text with `{field}` slots replaced per input.
const COMMAND: &str = r#"{"admit_after":0,"kind":16,"lane":"1","generation":"0","frame":0,"frame_epoch":"0","seq":"1","request":"1","target_tick":1,"payload":["2","0","0","0","0","7","18446744073709551615","0","0","0","0","0"]}"#;

fn case(fields: &str) -> String {
    format!("{{{fields}}}")
}
/// The probe case with `extra` fields before the defaults, or the defaults replaced.
fn probe(extra: &str) -> String {
    case(&format!(r#"{extra}"name":"probe","ticks":4,"commands":[{COMMAND}]"#))
}
fn command(edit: &str, with: &str) -> String {
    let c = COMMAND.replacen(edit, with, 1);
    assert_ne!(c, COMMAND, "{edit} edits the command");
    case(&format!(r#""name":"probe","ticks":4,"commands":[{c}]"#))
}

fn inputs() -> Vec<(&'static str, String)> {
    let world = hex(ucsim::toy::world_digest());
    let mixed: String = world.chars().enumerate().map(|(i, c)| if i % 2 == 0 { c.to_ascii_uppercase() } else { c }).collect();
    vec![
        ("the probe", probe("")),
        ("the world toy's pack", probe(&format!(r#""pack":"{world}","#))),
        ("a mixed-case pack", probe(&format!(r#""pack":"{mixed}","#))),
        ("a null pack", probe(r#""pack":null,"#)),
        ("a null pack, then the world's", probe(&format!(r#""pack":null,"pack":"{world}","#))),
        ("the world's pack twice", probe(&format!(r#""pack":"{world}","pack":"{world}","#))),
        ("a key spelled Pack", probe(&format!(r#""Pack":"{world}","#))),
        ("a numeric pack", probe(r#""pack":2e63,"#)),
        ("an empty pack", probe(r#""pack":"","#)),
        ("an unknown key", probe(r#""extra":1,"#)),
        ("name twice", probe(r#""name":"other","#)),
        ("ticks twice", probe(r#""ticks":4,"#)),
        ("commands twice", probe(r#""commands":[],"#)),
        ("no name", case(&format!(r#""ticks":4,"commands":[{COMMAND}]"#))),
        ("a null name", case(&format!(r#""name":null,"ticks":4,"commands":[{COMMAND}]"#))),
        ("a numeric name", case(&format!(r#""name":5,"ticks":4,"commands":[{COMMAND}]"#))),
        ("no ticks", case(&format!(r#""name":"probe","commands":[{COMMAND}]"#))),
        ("ticks as text", case(&format!(r#""name":"probe","ticks":"4","commands":[{COMMAND}]"#))),
        ("ticks 4.0", case(&format!(r#""name":"probe","ticks":4.0,"commands":[{COMMAND}]"#))),
        ("ticks 4e0", case(&format!(r#""name":"probe","ticks":4e0,"commands":[{COMMAND}]"#))),
        ("ticks -4", case(&format!(r#""name":"probe","ticks":-4,"commands":[{COMMAND}]"#))),
        ("ticks -0", case(&format!(r#""name":"probe","ticks":-0,"commands":[]"#))),
        ("ticks 04", case(&format!(r#""name":"probe","ticks":04,"commands":[{COMMAND}]"#))),
        ("ticks 2^32", case(&format!(r#""name":"probe","ticks":4294967296,"commands":[{COMMAND}]"#))),
        ("zero ticks and no commands", case(r#""name":"probe","ticks":0,"commands":[]"#)),
        ("ticks null", case(&format!(r#""name":"probe","ticks":null,"commands":[{COMMAND}]"#))),
        ("a null restore", probe(r#""restore_after":null,"#)),
        ("restore after 2", probe(r#""restore_after":2,"#)),
        ("restore after 0", probe(r#""restore_after":0,"#)),
        ("restore at the last tick", probe(r#""restore_after":4,"#)),
        ("restore after 2^32", probe(r#""restore_after":4294967296,"#)),
        ("restore after -1", probe(r#""restore_after":-1,"#)),
        ("no commands", case(r#""name":"probe","ticks":4"#)),
        ("null commands", case(r#""name":"probe","ticks":4,"commands":null"#)),
        ("an empty log", case(r#""name":"probe","ticks":4,"commands":[]"#)),
        ("a command object of the wrong type", case(r#""name":"probe","ticks":4,"commands":[5]"#)),
        ("a command's unknown key", command(r#""kind":16,"#, r#""kind":16,"extra":0,"#)),
        ("a command's kind twice", command(r#""kind":16,"#, r#""kind":16,"kind":16,"#)),
        ("a command's Kind", command(r#""kind":16,"#, r#""Kind":16,"#)),
        ("a command without kind", command(r#""kind":16,"#, "")),
        ("kind 2^32", command(r#""kind":16,"#, r#""kind":4294967312,"#)),
        ("kind 16.0", command(r#""kind":16,"#, r#""kind":16.0,"#)),
        ("kind as text", command(r#""kind":16,"#, r#""kind":"16","#)),
        ("a numeric lane", command(r#""lane":"1","#, r#""lane":1,"#)),
        ("a lane with a space", command(r#""lane":"1","#, r#""lane":" 1","#)),
        ("a lane with a plus", command(r#""lane":"1","#, r#""lane":"+1","#)),
        ("a lane of -0", command(r#""lane":"1","#, r#""lane":"-0","#)),
        ("an empty lane", command(r#""lane":"1","#, r#""lane":"","#)),
        ("a lane of 2^64", command(r#""lane":"1","#, r#""lane":"18446744073709551616","#)),
        ("a lane with leading zeros", command(r#""lane":"1","#, r#""lane":"001","#)),
        ("a null lane", command(r#""lane":"1","#, r#""lane":null,"#)),
        ("eleven payload words", command(r#","0","0","0","0","0"]"#, r#","0","0","0","0"]"#)),
        ("thirteen payload words", command(r#","0","0","0","0","0"]"#, r#","0","0","0","0","0","0"]"#)),
        ("a numeric payload word", command(r#""payload":["2","#, r#""payload":[2,"#)),
        ("a null payload", command(r#""payload":["2","0","0","0","0","7","18446744073709551615","0","0","0","0","0"]"#, r#""payload":null"#)),
        ("a null version", command(r#""kind":16,"#, r#""kind":16,"version":null,"#)),
        ("version 3", command(r#""kind":16,"#, r#""kind":16,"version":3,"#)),
        ("version 2^32", command(r#""kind":16,"#, r#""kind":16,"version":4294967296,"#)),
        ("admit after 2^64 − 1", command(r#""admit_after":0,"#, r#""admit_after":18446744073709551615,"#)),
        ("admit after 2^64", command(r#""admit_after":0,"#, r#""admit_after":18446744073709551616,"#)),
        ("admit after -0", command(r#""admit_after":0,"#, r#""admit_after":-0,"#)),
        ("admit after 0e0", command(r#""admit_after":0,"#, r#""admit_after":0e0,"#)),
        ("admit after the last tick", command(r#""admit_after":0,"#, r#""admit_after":4,"#)),
        ("target tick 2^53 + 1", command(r#""target_tick":1,"#, r#""target_tick":9007199254740993,"#)),
        (
            "commands out of order",
            case(&format!(
                r#""name":"probe","ticks":4,"commands":[{},{COMMAND}]"#,
                COMMAND.replacen(r#""admit_after":0"#, r#""admit_after":1"#, 1)
            )),
        ),
        ("a trailing comma", probe("").replacen("}]}", "}],}", 1)),
        ("text after the case", probe("") + " x"),
        ("not an object", "5".into()),
        // Code review r12: objects only (serde's derive also reads a struct as a positional array), and JSON's own
        // syntax: lowercase literals, double-quoted strings, no NaN or Infinity, no '+' or leading zero on a number.
        ("a positional case", r#"["probe",1,null,null,[]]"#.into()),
        (
            "a positional command",
            case(r#""name":"probe","ticks":4,"commands":[[0,16,"1","0",0,"0","1","1",1,["2","0","0","0","0","7","18446744073709551615","0","0","0","0","0"],null]]"#),
        ),
        ("a NULL pack", probe(r#""pack":NULL,"#)),
        ("a Null pack", probe(r#""pack":Null,"#)),
        ("a TRUE value", probe(r#""pack":TRUE,"#)),
        ("a nul pack", probe(r#""pack":nul,"#)),
        ("a nulls pack", probe(r#""pack":nulls,"#)),
        ("a single-quoted name", case(&format!(r#"'name':"probe","ticks":4,"commands":[{COMMAND}]"#))),
        ("a single-quoted value", case(&format!(r#""name":'probe',"ticks":4,"commands":[{COMMAND}]"#))),
        ("ticks NaN", case(&format!(r#""name":"probe","ticks":NaN,"commands":[{COMMAND}]"#))),
        ("ticks Infinity", case(&format!(r#""name":"probe","ticks":Infinity,"commands":[{COMMAND}]"#))),
        ("ticks +4", case(&format!(r#""name":"probe","ticks":+4,"commands":[{COMMAND}]"#))),
        ("ticks 4.", case(&format!(r#""name":"probe","ticks":4.,"commands":[{COMMAND}]"#))),
        ("ticks .4", case(&format!(r#""name":"probe","ticks":.4,"commands":[{COMMAND}]"#))),
        ("a trailing comma in a command", case(&format!(r#""name":"probe","ticks":4,"commands":[{}]"#, COMMAND.replacen(r#""0"]}"#, r#""0"],}"#, 1)))),
        ("a trailing comma in the payload", command(r#""0","0"]}"#, r#""0","0",]}"#)),
        ("a trailing comma in the log", case(&format!(r#""name":"probe","ticks":4,"commands":[{COMMAND},]"#))),
        ("an unquoted key", case(&format!(r#"name:"probe","ticks":4,"commands":[{COMMAND}]"#))),
        ("a comment", case(&format!(r#""name":"probe", /* c */ "ticks":4,"commands":[{COMMAND}]"#))),
        ("an escaped name", case(&format!(r#""name":"probe","ticks":4,"commands":[{COMMAND}]"#))),
        ("an escaped key", case(&format!(r#""name":"probe","ticks":4,"commands":[{COMMAND}]"#))),
        ("a raw tab in a name", case(&format!("\"name\":\"pr\tobe\",\"ticks\":4,\"commands\":[{COMMAND}]"))),
        ("a bad escape in a name", case(&format!(r#""name":"pr\qobe","ticks":4,"commands":[{COMMAND}]"#))),
        ("a lone leading surrogate in a name", case(&format!(r#""name":"pr\ud800obe","ticks":4,"commands":[{COMMAND}]"#))),
        ("a lone trailing surrogate in a name", case(&format!(r#""name":"pr\udc00obe","ticks":4,"commands":[{COMMAND}]"#))),
        ("an escaped surrogate pair in a name", case(&format!(r#""name":"pr😀obe","ticks":4,"commands":[{COMMAND}]"#))),
        ("a vertical tab between tokens", case(&format!("\"name\":\"probe\",\u{b}\"ticks\":4,\"commands\":[{COMMAND}]"))),
        ("a false pack", probe(r#""pack":false,"#)),
        ("a true restore", probe(r#""restore_after":true,"#)),
    ]
}

/// The Rust runner's verdict: the case read by serde, then replayed under the reference model.
fn verdict(input: &str) -> Result<(), String> {
    let case: Case = serde_json::from_str(input).map_err(|e| e.to_string())?;
    replay(&case).map(|_| ())
}

#[derive(Serialize)]
struct Entry {
    why: &'static str,
    input: String,
    accept: bool,
}

#[test]
fn the_case_parsing_contract_is_current() {
    let entries: Vec<Entry> = inputs()
        .into_iter()
        .map(|(why, input)| {
            let accept = verdict(&input).is_ok();
            Entry { why, input, accept }
        })
        .collect();
    let text = to_lines(&entries);
    let full = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("corpus/case-parsing.json");
    if std::env::var_os("UC_REBASELINE").is_some() {
        std::fs::write(&full, &text).unwrap();
    } else {
        let checked_in = std::fs::read_to_string(&full).unwrap().replace("\r\n", "\n");
        assert!(checked_in == text, "corpus/case-parsing.json differs from the templates; rebaseline and review");
    }
    // The verdicts the review rounds named (r6, r7, r10, r11, r12), so a change in serde's reading cannot pass silently.
    let of = |why: &str| entries.iter().find(|e| e.why == why).unwrap().accept;
    for (why, accept) in [
        ("the probe", true),
        ("the world toy's pack", true),
        ("a mixed-case pack", true),
        ("a null pack", true),
        ("a null pack, then the world's", false),
        ("the world's pack twice", false),
        ("a key spelled Pack", false),
        ("a numeric pack", false),
        ("an empty pack", false),
        ("restore after 0", false),
        ("a numeric lane", false),
        ("a lane with a space", false),
        ("a positional case", false),
        ("a positional command", false),
        ("a NULL pack", false),
    ] {
        assert_eq!(of(why), accept, "{why}");
    }
}
