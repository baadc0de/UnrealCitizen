//! The checked-in corpus logs and per-tick witnesses for both replay targets (WP-N2; v3 since WP-F1).
//!
//! The cases are authored in Rust (`scripts`) and resolved into one explicit command log (`corpus/log.json`): fences,
//! frames and sequence numbers are filled in as a client would fill them from its latest publication. Every runner
//! (this crate, `uc-bot`, the game's corpus runner) replays that log through the live admission path, and
//! `corpus/expected.json` holds the reviewed witnesses. A test keeps both files equal to what the scripts produce;
//! `UC_REBASELINE=1 cargo test -p uc-conformance --lib corpus_files` rewrites them for review.
//!
//! Flight-dependent witnesses are named per model (WP-F4 §5): `expected.json` under the reference model, which the
//! library and the game run, and `expected-substitute.json` under the substitute model, which exercises the seam.
#[cfg(test)]
mod abi_tests;
pub mod arbitration;
mod compare;
pub mod contact;
pub mod environment;
pub mod gate;
pub mod incarnation;
pub mod landing;
pub mod quantum;
pub mod rebaseline;
pub mod scripts;
pub mod terrain;
pub mod walk;
pub mod world;
pub use compare::compare;
use serde::{Deserialize, Deserializer, Serialize, Serializer};
use std::collections::BTreeMap;
use uc_core::executor::TICK_NANOS;
use ucsim::{UcCommand, UcCommandHeader, UcConfig, UcCorpusCommand, UcPayload};

pub const BUILD: &str = env!("UC_BUILD");
pub const FLAGS: &str = env!("UC_FLAGS");

/// A `u64` written as a decimal string: JSON numbers lose ids above 2^53 in most readers (the game's among them).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, PartialOrd, Ord)]
pub struct Id(pub u64);
impl Serialize for Id {
    fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
        s.serialize_str(&self.0.to_string())
    }
}
impl<'de> Deserialize<'de> for Id {
    fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
        String::deserialize(d)?
            .parse()
            .map(Id)
            .map_err(serde::de::Error::custom)
    }
}

/// serde's derived reading also takes a struct as a positional array (`["probe", 1, null, null, []]`); the corpus logs
/// are read as objects only, as the game's reader reads them (code review r12). The derive is `remote = "Self"`, so its
/// reading and writing are inherent functions; the trait impls here read through `deserialize_map` (an array is
/// refused before the derive sees it) and write unchanged. `deny_unknown_fields` and the duplicate-field check stay
/// the derive's.
macro_rules! object_only {
    ($t:ident, $what:literal) => {
        impl<'de> Deserialize<'de> for $t {
            fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
                struct Object;
                impl<'de> serde::de::Visitor<'de> for Object {
                    type Value = $t;
                    fn expecting(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
                        f.write_str($what)
                    }
                    fn visit_map<A: serde::de::MapAccess<'de>>(self, map: A) -> Result<$t, A::Error> {
                        $t::deserialize(serde::de::value::MapAccessDeserializer::new(map))
                    }
                }
                d.deserialize_map(Object)
            }
        }
        impl Serialize for $t {
            fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
                $t::serialize(self, s)
            }
        }
    };
}
object_only!(Command, "a command object");
object_only!(Case, "a case object");

/// One explicit command of the log: a JSON object only (see [`object_only!`]).
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(remote = "Self", deny_unknown_fields)]
pub struct Command {
    pub admit_after: u64,
    pub kind: u32,
    pub lane: Id,
    pub generation: Id,
    pub frame: u32,
    pub frame_epoch: Id,
    pub seq: Id,
    pub request: Id,
    pub target_tick: u64,
    pub payload: [Id; 12],
    /// A raw size or version for malformed-record cases; absent means the v3 command.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub version: Option<u32>,
}
impl Command {
    pub fn to_abi(&self) -> UcCorpusCommand {
        let mut c = UcCommand::new(self.kind, self.lane.0);
        c.header = UcCommandHeader {
            generation: self.generation.0,
            frame: self.frame,
            frame_epoch: self.frame_epoch.0,
            source_seq: self.seq.0,
            request_id: self.request.0,
            target_tick: self.target_tick,
            version: self.version.unwrap_or(c.header.version),
            ..c.header
        };
        c.payload = UcPayload {
            raw: self.payload.map(|w| w.0),
        };
        UcCorpusCommand {
            admit_after: self.admit_after,
            command: c,
        }
    }
    pub fn from_abi(c: &UcCorpusCommand) -> Self {
        let h = c.command.header;
        Self {
            admit_after: c.admit_after,
            kind: h.kind,
            lane: Id(h.entity),
            generation: Id(h.generation),
            frame: h.frame,
            frame_epoch: Id(h.frame_epoch),
            seq: Id(h.source_seq),
            request: Id(h.request_id),
            target_tick: h.target_tick,
            payload: c.command.payload.words().map(Id),
            version: (h.version != ucsim::UC_ABI_VERSION).then_some(h.version),
        }
    }
}

/// One case of the log: a JSON object only (see [`object_only!`]).
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(remote = "Self", deny_unknown_fields)]
pub struct Case {
    pub name: String,
    pub ticks: u32,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub restore_after: Option<u32>,
    /// The built-in content the case runs on, by its pack digest (hex): absent for the toy, the world toy's for the
    /// environment cases (WP-F5). A runner sets its session config's `pack_digest` to it.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub pack: Option<String>,
    pub commands: Vec<Command>,
}
impl Case {
    /// The pack digest the case's session is created with: the toy's when `pack` is absent; a present `pack` must be
    /// 64 hex digits, else the case's parse error (code review r6: an empty one is not the toy).
    pub fn pack_digest(&self) -> Result<[u8; 32], String> {
        match &self.pack {
            None => Ok(ucsim::toy::digest()),
            Some(hex) => blake3::Hash::from_hex(hex)
                .map(|h| *h.as_bytes())
                .map_err(|e| format!("case {}: pack {hex:?} is not a 64-hex-digit digest ({e})", self.name)),
        }
    }
}

/// The resolved log, as checked in.
pub fn cases() -> Vec<Case> {
    serde_json::from_str(include_str!("../corpus/log.json")).expect("valid corpus log")
}

/// The negative control: a case whose input differs from its witnessed namesake.
pub fn perturbed() -> Case {
    serde_json::from_str(include_str!("../corpus/perturbed.json")).expect("valid negative control")
}

pub fn expected() -> BTreeMap<String, Vec<Tick>> {
    serde_json::from_str(include_str!("../corpus/expected.json")).expect("valid corpus witnesses")
}

/// The witnesses under the substitute flight model.
pub fn expected_substitute() -> BTreeMap<String, Vec<Tick>> {
    serde_json::from_str(include_str!("../corpus/expected-substitute.json")).expect("valid substitute witnesses")
}

pub(crate) fn hex(bytes: [u8; 32]) -> String {
    blake3::Hash::from_bytes(bytes).to_hex().to_string()
}

pub fn identities() -> String {
    let config = UcConfig::toy();
    format!(
        "rules={} rules_digest={} pack_digest={}",
        config.rules_version,
        hex(config.rules_digest),
        hex(config.pack_digest)
    )
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Tick {
    pub tick: u64,
    pub entities: Vec<Entity>,
    pub admissions: Vec<Admission>,
    pub receipts: Vec<Receipt>,
    pub events: Vec<Event>,
    pub watermark: u64,
    /// Every lane's marks and latest terminal receipt (`uc_lane_receipt`), hashed.
    pub lanes_hash: String,
    /// The registry encoding's parts, hashed one by one (counters, tombstones, frames, entities): a state difference
    /// names its part.
    pub parts: [String; 4],
    pub state_hash: String,
    pub receipt_hash: String,
    pub admission_hash: String,
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Event {
    pub code: u32,
    pub seq: u32,
    pub entity: Id,
    pub generation: Id,
    pub authority_epoch: Id,
    pub tick: u64,
    pub actor: Id,
    pub request: Id,
}

/// The canonical entity fields: the published position (`floor` millimetres and sixtieths) and velocity (mm/s, half
/// away) as `UcEntityView` carries them, and the exact lattice as `UcMotion` carries it (WP-F4): the position's
/// remainder in s-units, the velocity in v-units, the orientation, the body rates in w-units, and a ship's pilot.
#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Entity {
    pub entity: Id,
    pub generation: u32,
    pub kind: u32,
    pub frame: u32,
    pub membership: Id,
    pub pos_mm: [i64; 3],
    pub sub_mm: [i64; 3],
    pub vel_mm_s: [i64; 3],
    pub s_um3600: [i64; 3],
    pub vel_v: [i64; 3],
    pub orientation: [i32; 4],
    pub ang_w: [i64; 3],
    pub seat_holder: Id,
    pub seat_holder_generation: u32,
    pub pilot: Id,
    pub pilot_epoch: Id,
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Admission {
    pub lane: Id,
    pub request: Id,
    pub code: u32,
}

#[derive(Clone, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Receipt {
    pub lane: Id,
    pub request: Id,
    pub tick: u64,
    pub generation: Id,
    pub result: Id,
    pub code: u32,
}

/// WP-F6 §12's corpus lines (printed by `uc-bot`): each quantum event of a row with its incarnation's state at the end of
/// the tick (frame, membership, the full signed position in s-units), joined by entity **and generation** (code review
/// r2, finding 2). An incarnation destroyed in that tick has no surviving row, and the line says so.
pub fn quantum_event_lines(case: &str, row: &Tick) -> Vec<String> {
    row.events
        .iter()
        .filter(|e| e.code >= 64)
        .map(|e| {
            let head = format!("quantum {case} {} {} {} generation={}", row.tick, e.code, e.entity.0, e.generation.0);
            match row.entities.iter().find(|x| x.entity == e.entity && u64::from(x.generation) == e.generation.0) {
                Some(x) => {
                    let pos: [i128; 3] =
                        std::array::from_fn(|i| i128::from(x.pos_mm[i]) * 3_600_000 + i128::from(x.s_um3600[i]));
                    format!("{head} frame={} membership={} pos={pos:?}", x.frame, x.membership.0)
                }
                None => format!("{head} no surviving row (destroyed in this tick)"),
            }
        })
        .collect()
}

pub fn replay(case: &Case) -> Result<Vec<Tick>, String> {
    replay_model::<uc_rules::Reference>(case)
}

/// `replay` under the substitute flight model (WP-F4 §5 "Seam").
pub fn replay_substitute(case: &Case) -> Result<Vec<Tick>, String> {
    replay_model::<uc_rules::Substitute>(case)
}

/// `replay` under flight model `M`.
pub fn replay_model<M: uc_rules::FlightModel>(case: &Case) -> Result<Vec<Tick>, String> {
    let commands: Vec<_> = case.commands.iter().map(Command::to_abi).collect();
    let mut ticks = Vec::new();
    ucsim::replay_log_on::<M>(
        case.pack_digest()?,
        &commands,
        case.ticks,
        case.restore_after,
        |tick| tick * TICK_NANOS,
        |w| {
            ticks.push(Tick {
                tick: w.row.tick,
                entities: w
                    .world
                    .entities()
                    .iter()
                    .map(|(id, e)| {
                        let seat = e.ship.as_ref().map(|s| s.seat).unwrap_or(uc_rules::Holder::VACANT);
                        let pilot = e.ship.as_ref().map(|s| s.pilot).unwrap_or_default();
                        Entity {
                            entity: Id(id.0),
                            generation: e.generation,
                            kind: e.kind.code(),
                            frame: e.frame,
                            membership: Id(e.membership),
                            pos_mm: uc_rules::position::mm(e.pos),
                            sub_mm: uc_rules::position::sub_mm(e.pos),
                            vel_mm_s: uc_rules::position::velocity_mm_s(e.vel),
                            s_um3600: uc_rules::position::remainder(e.pos),
                            vel_v: e.vel,
                            orientation: e.orientation.0,
                            ang_w: e.angular,
                            seat_holder: Id(seat.id.0),
                            seat_holder_generation: seat.generation,
                            pilot: Id(pilot.holder),
                            pilot_epoch: Id(pilot.epoch),
                        }
                    })
                    .collect(),
                admissions: w
                    .admissions
                    .iter()
                    .map(|a| Admission {
                        lane: Id(a.entity),
                        request: Id(a.request_id),
                        code: a.code,
                    })
                    .collect(),
                receipts: w
                    .receipts
                    .iter()
                    .map(|r| Receipt {
                        lane: Id(r.lane),
                        request: Id(r.request_id),
                        tick: r.tick,
                        generation: Id(r.generation),
                        result: Id(r.result),
                        code: r.code,
                    })
                    .collect(),
                events: w
                    .events
                    .iter()
                    .map(|e| Event {
                        code: e.code,
                        seq: e.seq,
                        entity: Id(e.entity),
                        generation: Id(e.generation),
                        authority_epoch: Id(e.authority_epoch),
                        tick: e.tick,
                        actor: Id(e.actor),
                        request: Id(e.request_id),
                    })
                    .collect(),
                watermark: w.watermark,
                lanes_hash: hex(w.lanes_hash),
                parts: uc_rules::encoding::part_hashes(&w.world.encode())
                    .expect("the world's own encoding")
                    .map(hex),
                state_hash: hex(w.row.state_hash),
                receipt_hash: hex(w.row.receipt_hash),
                admission_hash: hex(w.row.admission_hash),
            });
        },
    )
    .map_err(|code| {
        format!(
            "case={} model={:08x} offline replay returned {code} build={BUILD} flags={FLAGS:?}",
            case.name,
            M::TAG
        )
    })?;
    Ok(ticks)
}

/// Serialize a corpus file: one case or row per line inside the array, so a review diff names what changed.
pub fn to_lines<T: Serialize>(items: impl IntoIterator<Item = T>) -> String {
    let lines: Vec<String> = items
        .into_iter()
        .map(|i| serde_json::to_string(&i).expect("serializable"))
        .collect();
    format!("[\n{}\n]\n", lines.join(",\n"))
}

#[cfg(test)]
mod corpus_files {
    use super::*;

    fn check_or_write(path: &str, text: &str) {
        let full = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join(path);
        if std::env::var_os("UC_REBASELINE").is_some() {
            std::fs::write(&full, text).unwrap();
        } else {
            let checked_in = std::fs::read_to_string(&full).unwrap().replace("\r\n", "\n");
            assert!(checked_in == text, "{path} differs from the scripts; rebaseline and review");
        }
    }

    /// The checked-in log and witnesses are exactly what the scripts and the rules produce.
    #[test]
    fn corpus_files() {
        let cases = scripts::resolve_all();
        check_or_write("corpus/log.json", &to_lines(&cases));
        check_or_write("corpus/perturbed.json", &(serde_json::to_string(&scripts::perturbed()).unwrap() + "\n"));
        witnesses("corpus/expected.json", &cases, replay);
        witnesses("corpus/expected-substitute.json", &cases, replay_model::<uc_rules::Substitute>);
    }

    fn witnesses(path: &str, cases: &[Case], run: fn(&Case) -> Result<Vec<Tick>, String>) {
        let mut expected = BTreeMap::new();
        for case in cases {
            expected.insert(case.name.clone(), run(case).unwrap());
        }
        // One witness row per line, cases in name order.
        let cases: Vec<String> = expected
            .iter()
            .map(|(name, rows)| {
                let rows: Vec<String> = rows.iter().map(|r| serde_json::to_string(r).unwrap()).collect();
                format!("{}: [\n{}\n]", serde_json::to_string(name).unwrap(), rows.join(",\n"))
            })
            .collect();
        check_or_write(path, &format!("{{\n{}\n}}\n", cases.join(",\n")));
    }
}

#[cfg(test)]
mod case_parsing;

#[cfg(test)]
mod case_pack {
    use super::*;

    /// Code review r6: an absent `pack` is the toy; a present one must be a digest. An empty or malformed one is the
    /// case's parse error, returned by the replay (never a panic, never the toy).
    #[test]
    fn an_absent_pack_is_the_toy_and_an_invalid_one_is_a_case_error() {
        let base = cases().into_iter().find(|c| c.name == "thrust").unwrap();
        assert_eq!(base.pack, None);
        assert_eq!(base.pack_digest(), Ok(ucsim::toy::digest()));
        let parsed: Case = serde_json::from_str(&serde_json::to_string(&base).unwrap().replacen("{", "{\"pack\":\"\",", 1))
            .expect("an empty pack field parses as a case");
        assert_eq!(parsed.pack.as_deref(), Some(""));
        // Code review r10 (the Unreal runner refuses the same two): the key spelled "Pack" is an unknown field, and a
        // number is not a pack, even one whose decimal text has 64 digits.
        let json = serde_json::to_string(&base).unwrap();
        let capital = json.replacen("{", &format!("{{\"Pack\":\"{}\",", hex(ucsim::toy::world_digest())), 1);
        let e = serde_json::from_str::<Case>(&capital).unwrap_err().to_string();
        assert!(e.contains("unknown field `Pack`"), "{e}");
        let number = json.replacen("{", "{\"pack\":2e63,", 1);
        assert!(serde_json::from_str::<Case>(&number).is_err());
        for bad in ["", "zz", &"0".repeat(63), &"g".repeat(64)] {
            let case = Case { pack: Some(bad.to_string()), ..base.clone() };
            let e = case.pack_digest().unwrap_err();
            assert!(e.contains("case thrust") && e.contains("pack"), "{e}");
            assert_eq!(replay(&case).unwrap_err(), e);
            assert_eq!(replay_substitute(&case).unwrap_err(), e);
        }
        let world = Case { pack: Some(hex(ucsim::toy::world_digest())), ..base };
        assert_eq!(world.pack_digest(), Ok(ucsim::toy::world_digest()));
        // Hex digits in either case name the same bytes (code review r7; the Unreal runner reads the same mixed-case text).
        let mixed: String =
            hex(ucsim::toy::world_digest()).chars().enumerate().map(|(i, c)| if i % 2 == 0 { c.to_ascii_uppercase() } else { c }).collect();
        assert_ne!(mixed, hex(ucsim::toy::world_digest()));
        let world = Case { pack: Some(mixed), ..world };
        assert_eq!(world.pack_digest(), Ok(ucsim::toy::world_digest()));
        assert_eq!(replay(&world).unwrap().len(), world.ticks as usize);
    }
}

#[cfg(test)]
mod crossing_witnesses {
    use super::*;

    /// Entity `id`'s (frame, membership epoch) at each tick of the `crossing` case.
    fn timeline(rows: &[Tick], id: u64) -> Vec<(u32, u64)> {
        rows.iter()
            .map(|r| r.entities.iter().find(|e| e.entity.0 == id).map_or((0, 0), |e| (e.frame, e.membership.0)))
            .collect()
    }

    /// WP-F5 §8 (code review r3): the checked-in `crossing` witnesses record the tangent pass's single exit (tick 23)
    /// and the ±0.5 m oscillation's absence of any crossing, with the same epochs under both models.
    #[test]
    fn the_crossing_case_records_the_tangent_and_the_oscillation() {
        for golden in [expected(), expected_substitute()] {
            let rows = &golden["crossing"];
            assert_eq!(rows.len(), 30);
            let tangent: Vec<_> = (1..=30).map(|t| if t < 23 { (3, 1) } else { (2, 2) }).collect();
            assert_eq!(timeline(rows, 5), tangent);
            assert_eq!(timeline(rows, 6), vec![(3, 1); 30]);
            // The radial entity's single exit at r + 1.5 m (tick 5), as before.
            assert_eq!(timeline(rows, 1)[3..6], [(3, 1), (2, 2), (2, 2)]);
        }
    }

    /// WP-F5 §8 (code review r5): `body-spin`'s ship flies across its reframes. Under both models it leaves the city
    /// for the star at tick 5, stage 6 brings it into the body at q(5), and it returns to the city at tick 8; its motion
    /// differs between the models, so the case is flight-dependent. Since WP-F5 PR 2 it flies through the body's air
    /// (10 m above the city, 866 m up): the reference model compensates the aerodynamics and the substitute damps, so
    /// the two differ from the first piloted tick, before the reframe too.
    #[test]
    fn the_body_spin_ship_steps_its_flight_model_across_the_reframes() {
        let (reference, substitute) = (expected(), expected_substitute());
        let (a, b) = (&reference["body-spin"], &substitute["body-spin"]);
        for rows in [a, b] {
            let frames: Vec<u32> = timeline(rows, 4).iter().map(|&(f, _)| f).collect();
            assert_eq!(frames[..9], [4, 4, 4, 4, 3, 3, 3, 4, 4]);
            let epochs: Vec<u64> = timeline(rows, 4).iter().map(|&(_, m)| m).collect();
            assert_eq!(epochs[..9], [1, 1, 1, 1, 3, 3, 3, 4, 4], "two reframes and one entry");
        }
        let motion = |rows: &[Tick], t: usize| {
            let e = rows[t].entities.iter().find(|e| e.entity.0 == 4).unwrap();
            (e.s_um3600, e.vel_v, e.orientation, e.ang_w)
        };
        // At rest in still air on tick 1 both hold; from the first piloted tick (2) they differ every tick.
        assert_eq!(motion(a, 0), motion(b, 0), "tick 1");
        for t in 1..30 {
            assert_ne!(motion(a, t), motion(b, t), "tick {}", t + 1);
        }
    }
}

#[cfg(test)]
mod aero_witnesses {
    use super::*;

    fn velocities(rows: &[Tick]) -> Vec<[i64; 3]> {
        rows.iter().map(|r| r.entities.iter().find(|e| e.entity.0 == 1).unwrap().vel_v).collect()
    }

    /// WP-F5 §8 PR 2 "Corpus": the new flight-dependent cases do what they are named for under each model. The glider
    /// falls vertically and ever faster under both; at its terminal speed the reference model changes it by under a
    /// mm/s per tick; the toy ship holds its SCM target exactly in air from its first piloted tick under the reference
    /// model, while the substitute's damping keeps it below.
    #[test]
    fn free_fall_terminal_and_cruise_witnesses() {
        let (reference, substitute) = (expected(), expected_substitute());
        for golden in [&reference, &substitute] {
            let fall = velocities(&golden["free-fall"]);
            assert_eq!(fall.len(), 120);
            assert!(fall.iter().all(|v| v[0] == 0 && v[1] == 0));
            assert!(fall.windows(2).all(|w| w[1][2] < w[0][2]), "ever faster");
        }
        let terminal = velocities(&reference["terminal"]);
        assert!(terminal.windows(2).all(|w| (w[1][2] - w[0][2]).abs() < 60_000), "within a mm/s per tick");
        let scm = 203_000 * 60_000;
        let cruise = velocities(&reference["aero-cruise"]);
        assert!(cruise[1..].iter().all(|v| *v == [scm, 0, 0]), "a hold in air: {:?}", &cruise[..3]);
        let damped = velocities(&substitute["aero-cruise"]);
        assert!(damped.iter().all(|v| v[0] < scm && v[0] > scm - 60_000_000));
    }
}

#[cfg(test)]
mod quantum_witnesses {
    use super::*;

    const PLANET: u32 = 3;
    const STAR: u32 = 2;
    fn quantum_events(rows: &[Tick]) -> Vec<(u64, u64, u32)> {
        rows.iter().flat_map(|r| r.events.iter().filter(|e| e.code >= 64).map(|e| (r.tick, e.entity.0, e.code))).collect()
    }
    fn exact(e: &Entity) -> [i128; 3] {
        std::array::from_fn(|i| i128::from(e.pos_mm[i]) * 3_600_000 + i128::from(e.s_um3600[i]))
    }
    fn entity(r: &Tick, id: u64) -> &Entity {
        r.entities.iter().find(|e| e.entity.0 == id).unwrap()
    }
    fn tagged(rows: &[Tick], lane: u64) -> Vec<(u64, u64)> {
        rows.iter()
            .flat_map(|r| r.receipts.iter().filter(move |x| x.lane.0 == lane && x.result.0 >> 32 == 21).map(move |x| (r.tick, x.result.0 & 0xffff_ffff)))
            .collect()
    }

    /// WP-F6 §12 (F0's exit check at the corpus level): `quantum-leg` under both models spools at 318, calibrates at
    /// 390, departs at 391 = k_min and arrives at 1,548 with one `QT_ARRIVED` and no `QT_DROPPED`; the arrival row (which
    /// the previous row's prediction names) has the ship in the planet's frame, its membership one above the previous
    /// row's, and its full exact position the oracle's (the analytic A carried into the planet at q(1548)) within ε_A
    /// plus the link bound. Transit is model-independent: the positions from 391 to the arrival are identical under both
    /// models.
    #[test]
    fn the_quantum_leg_case_arrives_once_at_1548() {
        let (reference, substitute) = (expected(), expected_substitute());
        for golden in [&reference, &substitute] {
            let rows = &golden["quantum-leg"];
            assert_eq!(quantum_events(rows), [(318, 1, 64), (390, 1, 65), (391, 1, 67), (1_548, 1, 68)]);
            let (before, at) = (entity(&rows[1_546], 1), entity(&rows[1_547], 1));
            assert_eq!(rows[1_547].tick, 1_548);
            assert_eq!((before.frame, at.frame), (STAR, PLANET));
            assert_eq!(at.membership.0, before.membership.0 + 1);
            let w = uc_rules::World::<uc_rules::Reference>::new(ucsim::toy::route_content(), uc_protocol::UniverseSeed([0; 32])).unwrap();
            let a = [(12_850_457_093_000i128 - 1_050_000_000) * 3_600_000, 0, 0];
            let oracle = w.carry_position(STAR, a, PLANET, 1_548).unwrap();
            let p = exact(at);
            let err = (0..3).map(|i| ((p[i] - oracle[i]) as f64).powi(2)).sum::<f64>().sqrt();
            assert!(err <= 10.0 + 5.0 * 3_600.0, "{err} s-units");
        }
        // Every row from the departure through the arrival row (index 1,547, tick 1,548; code review r4, finding 9).
        for t in 390..=1_547 {
            let (a, b) = (entity(&reference["quantum-leg"][t], 1), entity(&substitute["quantum-leg"][t], 1));
            assert_eq!((exact(a), a.frame, a.vel_v), (exact(b), b.frame, b.vel_v), "tick {}", t + 1);
        }
    }

    /// Stage 3q's order on the route fixture (§7.3): QT_SPOOLED then QT_CALIBRATED at 390; the zero-delay twin's
    /// retarget at 320 loses calibration.
    #[test]
    fn calibration_and_the_other_cases_record_their_events() {
        let g = expected();
        let cal = quantum_events(&g["quantum-calibration"]);
        let at390: Vec<_> = cal.iter().filter(|e| e.0 == 390).collect();
        assert_eq!(at390, [&(390, 1, 64), &(390, 1, 65)]);
        assert!(cal.contains(&(320, 2, 66)));
        // The same-frame arrival: no epoch moves.
        let rows = &g["quantum-same-frame"];
        assert!(quantum_events(rows).contains(&(348, 1, 68)));
        assert_eq!((entity(&rows[346], 1).frame, entity(&rows[347], 1).frame), (PLANET, PLANET));
        assert_eq!(entity(&rows[346], 1).membership, entity(&rows[347], 1).membership);
        // The clearable refused arrival: QT_DROPPED in the route frame, the membership unchanged; then F5's entry at
        // 400, unevented.
        let rows = &g["quantum-dropped"];
        let drop = quantum_events(rows).into_iter().find(|e| e.1 == 2 && e.2 == 70).unwrap();
        let t = drop.0 as usize;
        assert_eq!(entity(&rows[t - 1], 2).frame, STAR);
        assert_eq!(entity(&rows[t - 1], 2).membership, entity(&rows[t - 2], 2).membership);
        // The drop-out points, full signed positions (code review r4, finding 9). Ship 2's refused arrival leaves it at
        // A, the planet's centre less the 1,050 km arrival radius on the star frame's X axis, exactly (Z(N) = L).
        let km = 1_000_000 * 3_600_000i128;
        assert_eq!(exact(entity(&rows[t - 1], 2)), [12_850_457_093_000 * 3_600_000 - 1_050 * km, 0, 0], "ship 2 at A");
        // Ship 1's cut at index 2 (N_eff 4) drops out at S + Z(2) + Z(min(2, h)) − Z(0) along the axial route from the
        // station spawn (S = the station's pivot + 1 km), the plan's positions for that leg from rest.
        let one = quantum_events(rows).into_iter().find(|e| e.1 == 1 && e.2 == 70).unwrap();
        let s_x = (11_565_411_328_000i128 - 3_998_890_000 + 1_000_000) * 3_600_000;
        let a_x = 12_850_457_093_000i128 * 3_600_000 - 1_050 * km;
        let law = ucsim::toy::route_content().quantum(1).unwrap().normal.law();
        let plan = uc_rules::quantum::plan::Plan::new(&law, 0, a_x - s_x).unwrap();
        let mut ops = uc_rules::quantum::plan::Ops::default();
        let z2 = plan.z(2, plan.wc(2), &mut ops);
        let row = &rows[one.0 as usize - 1];
        assert_eq!((entity(row, 1).frame, exact(entity(row, 1))), (STAR, [s_x + 2 * z2, 0, 0]), "ship 1's drop-out point");
        assert_eq!((entity(&rows[398], 2).frame, entity(&rows[399], 2).frame), (STAR, PLANET));
        assert_eq!(entity(&rows[399], 2).membership.0, entity(&rows[398], 2).membership.0 + 1);
        assert!(!quantum_events(rows).iter().any(|e| e.0 == 400));
    }

    /// `quantum-refusals` under the reference model: every code an order on these placements can produce.
    #[test]
    fn the_refusals_case_produces_its_codes() {
        let g = expected();
        let rows = &g["quantum-refusals"];
        let mut codes: Vec<u64> = (1..=13).flat_map(|lane| tagged(rows, lane)).map(|(_, c)| c).collect();
        codes.sort();
        codes.dedup();
        assert_eq!(codes, [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 16, 17, 18, 19, 21]);
        let states = &g["quantum-states"];
        let mut codes: Vec<u64> = (1..=3).flat_map(|lane| tagged(states, lane)).map(|(_, c)| c).collect();
        codes.sort();
        codes.dedup();
        assert_eq!(codes, [1, 2, 3, 4, 5, 6, 15, 17, 19]);
    }

    /// The real route's arrival-tick oracle (code review r2, finding 4), apart from the rules' plan: Appendix B's pivot
    /// rows for the Golem, the Gladius and the C2 (`N` 1,158, 1,178, 2,086), the fixture's leg and the 10 Gm cruise.
    #[test]
    fn the_arrival_tick_oracle_reproduces_appendix_b() {
        let pivot = 1_287_994_655_000i128 * 3_600_000;
        let golem = (219_200_000_000, 1_500_000, 10_246_910_000, 24_495_000_000);
        for ((d, e, a1, a2), l, want) in [
            (golem, pivot, (1, 757, 579, 0, 1_158)),
            ((161_410_896_000, 1_500_000, 9_393_000_000, 22_045_500_000), pivot, (1, 616, 589, 0, 1_178)),
            ((532_468_704_000, 190_000_000_000, 4_259_250_000, 5_427_125_000), pivot, (2_677, 4_243, 1_043, 0, 2_086)),
            (golem, 1_287_993_655_000 * 3_600_000, (1, 757, 579, 0, 1_158)),
            (golem, 10_000_000_000_000 * 3_600_000, (1, 757, 758, 2_083, 3_599)),
            // Code review r3, finding 1: an admitted leg whose K·G fits i128 but whose doubling does not (ramp tick 1,205).
            ((1 << 46, 0, 128_849_018_879, 1), 186_000_000_000_000_000_000, (0, 65_536, 1_205, 0, 2_410)),
        ] {
            assert_eq!(quantum::plan_ticks(d, e, a1, a2, l), Some(want), "D {d} E {e} A₁ {a1} A₂ {a2} L {l}");
            // The rules' own plan agrees (the oracle stays apart from it).
            let p = uc_rules::quantum::plan::Plan::new(&uc_rules::quantum::plan::Law::new(d, e, a1, a2), 0, l).unwrap();
            assert_eq!((p.ramp.n1, p.ramp.n2, u64::from(p.h), u64::from(p.c), p.n()), want);
        }
    }

    /// Code review r3, finding 6: the real route's spawn orientation turns body +X onto the direction of the marker for
    /// every direction, the antiparallel one (the marker directly behind) included: the rules' own quantised rotation of
    /// +X by the created words points within 10⁻⁶ rad of `u`.
    #[test]
    fn the_spawn_faces_its_marker_in_every_direction() {
        let s = std::f64::consts::FRAC_1_SQRT_2;
        for u in [[1.0, 0.0, 0.0], [-1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, -1.0], [s, -s, 0.0], [-s, 0.0, s], [-1.0, 1e-9, 0.0]] {
            let n = (u[0] * u[0] + u[1] * u[1] + u[2] * u[2]).sqrt();
            let u = u.map(|c| c / n);
            let words = quantum::facing(u);
            // As UC_CREATE reads the words (all zero is the identity).
            let q = uc_rules::flight::Quat::from_raw(words).expect("canonical words");
            let x = q.matrix().rotate([1i128 << 40, 0, 0]).map(|c| c as f64 / (1u64 << 40) as f64);
            let dot = (0..3).map(|i| x[i] * u[i]).sum::<f64>();
            assert!(dot > 1.0 - 1e-12, "u {u:?}: words {words:?} face {x:?} (cos {dot})");
        }
    }

    /// Code review r2, findings 7 and 8: the route verifier refuses a placement index beyond the record's placements
    /// and a record without any, naming the count, and a bundle whose digest is not the record's (by its default path
    /// and by an explicit one); the recorded bundle passes the digest check.
    #[test]
    fn the_route_verifier_checks_its_record() {
        let dir = std::env::temp_dir().join(format!("uc-route-verifier-{}", std::process::id()));
        let packs = dir.join("SCPacks").join("x");
        std::fs::create_dir_all(&packs).unwrap();
        std::fs::create_dir_all(dir.join("SCPrepared")).unwrap();
        let route = ucsim::toy::route_encoded();
        std::fs::write(packs.join("bundle.ucpack"), route).unwrap();
        let other = packs.join("other.ucpack");
        std::fs::write(&other, ucsim::toy::encoded()).unwrap();
        let record = |placements: &str, digest: &str| {
            let definition = serde_json::json!({ "placements": serde_json::from_str::<serde_json::Value>(placements).unwrap() });
            let r = serde_json::json!({
                "scenario": "x",
                "definition": definition.to_string(),
                "bundle": { "pack": "SCPacks/x/bundle.ucpack", "digest": digest },
            });
            let path = dir.join("SCPrepared").join("x.json");
            std::fs::write(&path, r.to_string()).unwrap();
            path.to_string_lossy().into_owned()
        };
        let digest = blake3::Hash::from_bytes(ucsim::toy::route_digest()).to_hex().to_string();
        let one = r#"[{ "vehicle": "golem", "landing_area": "none" }]"#;
        let err = |r: Result<(String, bool), String>| r.err().expect("refused");
        let e = err(quantum::route(&record(one, &digest), None, Some(999)));
        assert!(e.contains("placement 999") && e.contains("1 placements"), "{e}");
        let e = err(quantum::route(&record("[]", &digest), None, None));
        assert!(e.contains("0 placements"), "{e}");
        let wrong = "0".repeat(64);
        let e = err(quantum::route(&record(one, &wrong), None, None));
        assert!(e.contains("is not the one the record"), "{e}");
        let e = err(quantum::route(&record(one, &digest), Some(other.to_str().unwrap()), None));
        assert!(e.contains("is not the one the record"), "the explicit path too: {e}");
        // The recorded bundle passes the digest check (the toy route has no landing area by that name).
        let e = err(quantum::route(&record(one, &digest), None, None));
        assert!(!e.contains("digest") && e.contains("landing area"), "{e}");
        std::fs::remove_dir_all(&dir).ok();
    }

    /// Code review r2, finding 2: at `quantum-batch` tick 321 ship 5 departs, aborts at index 0, is destroyed and created
    /// again in one batch. Its three events belong to generation 1, which has no surviving row; generation 2's row is
    /// never attributed to them. Ship 4's (the same batch without the destroy) are joined to its generation-1 row.
    #[test]
    fn quantum_event_lines_join_by_incarnation() {
        let case = cases().into_iter().find(|c| c.name == "quantum-batch").unwrap();
        let rows = replay(&case).unwrap();
        let row = rows.iter().find(|r| r.tick == 321).unwrap();
        let lines = quantum_event_lines(&case.name, row);
        let of = |entity: &str| lines.iter().filter(|l| l.split(' ').nth(4) == Some(entity)).cloned().collect::<Vec<_>>();
        let five = of("5");
        assert_eq!(five.len(), 3, "{lines:#?}");
        for (line, code) in five.iter().zip([67, 69, 70]) {
            assert_eq!(*line, format!("quantum quantum-batch 321 {code} 5 generation=1 no surviving row (destroyed in this tick)"));
        }
        assert!(row.entities.iter().any(|x| x.entity.0 == 5 && x.generation == 2), "the new incarnation's row exists");
        let four = of("4");
        assert_eq!(four.len(), 3);
        assert!(four.iter().all(|l| l.contains(" generation=1 frame=2 ")), "{four:#?}");
    }

    /// The cross-target witness lines (§11) are produced, and the terminal cruise Abort publishes Cooldown on its own
    /// tick and refuses a second Abort with 15.
    #[test]
    fn the_witness_lines() {
        let lines = quantum::witness();
        for l in &lines {
            println!("{l}");
        }
        assert!(lines.iter().any(|l| l.starts_with("quantum plan golem-fixture n1=1 n2=757 h=579 c=0 N=1158 T=4644740959273069142")));
        assert!(lines.iter().any(|l| l == "quantum abort-cooldown flat u_abort=60001 T_abort=216000"));
        // The arrival witness's route length from its start M + d (code review r5, finding 4): the 1 µm radius from
        // S = [3606, −6, 11] arrives one s-unit short of it.
        assert!(lines.iter().any(|l| l == "quantum arrival radius-1um A=[3605, -6, 11] L=1"), "{lines:#?}");
        assert!(lines.iter().any(|l| l.contains("terminal-cruise abort-tick") && l.contains("state=Cooldown")));
        assert!(lines.iter().any(|l| l == "quantum terminal-cruise second-abort result=0x150000000f"));
        // Appendix B's pivot rows for the three route drives (code review r2, finding 6), compared across targets.
        for row in [
            "quantum plan golem-pivot n1=1 n2=757 h=579 c=0 N=1158 T=4644740959273069142 peak=9052736931433509",
            "quantum plan gladius-pivot n1=1 n2=616 h=589 c=0 N=1178 T=4649372754049856864 peak=9050757685030497",
            "quantum plan c2-pivot n1=2677 n2=4243 h=1043 c=0 N=2086 T=4637863251000000000 peak=4441360879310345",
        ] {
            assert!(lines.iter().any(|l| l.starts_with(row)), "{row}");
        }
        // The named drives' admission-time timing (code review r3, finding 5): k_min 391, 391, 559 as the archive test.
        for row in [
            "quantum drive golem c_process=996195 c_warning=990268 spool=318 delay=90 cool=864 step_max=16666667 n_cal=300 k_min=391 n_min=2 top_e=757",
            "quantum drive gladius c_process=996195 c_warning=990268 spool=264 delay=90 cool=714 step_max=16666667 n_cal=300 k_min=391 n_min=2 top_e=616",
            "quantum drive c2 c_process=996195 c_warning=990268 spool=558 delay=90 cool=1440 step_max=16666667 n_cal=300 k_min=559 n_min=2 top_e=4243",
        ] {
            assert!(lines.iter().any(|l| l == row), "{row}");
        }
        // The arrivals at the grid margin's equality: inside the planet's grid (frame 3) and the moon's (frame 8).
        for (name, frame) in [("planet", 3), ("moon", 8)] {
            let line = lines.iter().find(|l| l.starts_with(&format!("quantum margin {name} "))).expect("a margin line");
            assert!(line.contains("engage=Applied") && line.contains(&format!(" frame={frame} ")) && line.ends_with("inside-grid=true"), "{line}");
        }
    }
}
