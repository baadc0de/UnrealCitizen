//! WP-F9 §9 "New arbitration corpus" (`corpus/arbitration-incarnation.json`): incarnation handles on the privately
//! stepped strict fixture (`ucsim::fixtures::open_strict_offline`, review r5 finding 7) — offline strict clients on one
//! offline registrar, stepped with `uc_step`, running the production registrar decision, registration, retirement and
//! detach paths. Each case states its expected handles, codes and terminals inline; every round is witnessed by a
//! state hash (each client's pose, every named resource's lease, F9's counts) and a receipt hash (admissions,
//! terminals, handles, codes), compared with `corpus/arbitration-incarnation-expected.json` and across targets
//! (`check_determinism.ps1`). `UC_BLESS_INCARNATION=1` rewrites the goldens (reviewed like any corpus change).
use crate::{BUILD, FLAGS};
use serde::{Deserialize, Serialize};
use std::{collections::BTreeMap, ptr};
use ucsim::{fixtures::open_strict_offline, *};

/// The ship every client creates in its own session (each session's registry is its own).
const SHIP: u64 = 40;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Case {
    name: String,
    clients: u32,
    rounds: Vec<Vec<Step>>,
}

#[derive(Deserialize, Clone, Copy, PartialEq, Eq)]
#[serde(rename_all = "snake_case")]
enum Op {
    Create,
    Destroy,
    Register,
    Retire,
    Claim,
    Release,
    Set,
    Detach,
}

#[derive(Deserialize, Clone, Copy)]
#[serde(rename_all = "snake_case")]
enum Kind {
    ShipSeat,
    ShipDoor,
}

#[derive(Deserialize, Clone, Copy, PartialEq, Eq)]
#[serde(rename_all = "snake_case")]
enum Outcome {
    Granted,
    Denied,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Step {
    client: usize,
    op: Op,
    /// Register: the handle expected; grants: the handle named.
    #[serde(default)]
    handle: u64,
    #[serde(default)]
    kind: Option<Kind>,
    #[serde(default)]
    index: u32,
    #[serde(default)]
    id: u64,
    #[serde(default)]
    epoch: u64,
    #[serde(default)]
    value: i64,
    /// Retire: the generation named (default: the live one, else 1).
    #[serde(default)]
    generation: u64,
    /// Register and retire: the expected return code.
    #[serde(default)]
    code: u32,
    /// Grants: the expected terminal after the round's step.
    #[serde(default)]
    outcome: Option<Outcome>,
}

/// Every registration's rows: the pilot seat at pose index 1 and a door at ordinal 0.
fn ship_rows() -> [UcShipResource; 2] {
    [
        UcShipResource { kind: UC_SHIP_SEAT, index: 1, pilot: 1, ..Default::default() },
        UcShipResource { kind: UC_SHIP_DOOR, index: 0, ..Default::default() },
    ]
}

struct Fixture {
    token: u64,
    clients: Vec<*mut UcSession>,
    seq: Vec<u64>,
}
impl Fixture {
    fn open(n: u32) -> Result<Self, String> {
        let mut token = 0;
        check(unsafe { uc_registrar_create(1, ptr::null(), 0, &mut token) })?;
        let mut f = Self { token, clients: vec![], seq: vec![] };
        for actor in 1..=u64::from(n) {
            f.clients.push(open_strict_offline(token, actor, UcConfig::toy(), None).map_err(|c| format!("open {c}"))?);
            f.seq.push(0);
        }
        Ok(f)
    }
    fn tick(&self, c: usize) -> Result<u64, String> {
        let mut s = UcSchedule::default();
        check(unsafe { uc_schedule(self.clients[c], &mut s) })?;
        Ok(s.sealed_tick)
    }
    fn entity(&self, c: usize) -> Result<Option<UcEntityView>, String> {
        let mut entities = vec![UcEntityView::default(); 8];
        let mut b = UcBuffers::empty();
        b.size = UC_BUFFERS_SIZE_V3_0;
        b.entities = entities.as_mut_ptr();
        b.entity_capacity = 8;
        let mut frames = vec![UcFrame::default(); 8];
        b.frames = frames.as_mut_ptr();
        b.frame_capacity = 8;
        let mut receipts = vec![UcReceipt::default(); 16];
        b.receipts = receipts.as_mut_ptr();
        b.receipt_capacity = 16;
        let mut events = vec![UcEvent::default(); 16];
        b.events = events.as_mut_ptr();
        b.event_capacity = 16;
        let mut h = UcPublication { size: UC_PUBLICATION_SIZE_V3_0, ..Default::default() };
        check(unsafe { uc_read(self.clients[c], &UcCursor::default(), &b, &mut h) })?;
        entities.truncate(h.entity_count as usize);
        Ok(entities.into_iter().find(|e| e.entity == SHIP))
    }
    fn submit(&mut self, c: usize, kind: u32, generation: u64, frame: (u32, u64), words: [u64; 12]) -> Result<(), String> {
        self.seq[c] += 1;
        let mut cmd = UcCommand::new(kind, SHIP);
        cmd.header.source_seq = self.seq[c];
        cmd.header.request_id = self.seq[c];
        cmd.header.generation = generation;
        cmd.header.frame = frame.0;
        cmd.header.frame_epoch = frame.1;
        cmd.header.target_tick = self.tick(c)? + 1;
        cmd.payload = UcPayload { raw: words };
        let mut a = UcAdmission::default();
        check(unsafe { uc_submit(self.clients[c], &cmd, 1, &mut a) })?;
        if a.code != UC_ACCEPTED {
            return Err(format!("client {c} command {kind} admission {}", a.code));
        }
        Ok(())
    }
    fn view(&self, c: usize, kind: u32, resource: u64, request: u64) -> Result<UcGrantView, String> {
        let mut v = UcGrantView::default();
        check(unsafe { uc_grant_read(self.clients[c], kind, resource, c as u64 + 1, request, &mut v) })?;
        Ok(v)
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        for &c in &self.clients {
            if !c.is_null() {
                unsafe {
                    uc_stop(c);
                    uc_destroy(c);
                }
            }
        }
        uc_registrar_destroy(self.token);
    }
}

fn check(code: u32) -> Result<(), String> {
    if code == UC_OK { Ok(()) } else { Err(format!("ucsim returned {code}")) }
}
fn hash_words(words: impl IntoIterator<Item = u64>) -> String {
    let mut h = blake3::Hasher::new();
    for w in words {
        h.update(&w.to_le_bytes());
    }
    h.finalize().to_hex().to_string()
}
fn kind_code(k: Kind) -> u32 {
    match k {
        Kind::ShipSeat => UC_SHIP_SEAT,
        Kind::ShipDoor => UC_SHIP_DOOR,
    }
}

pub type Witness = (u64, String, String);

fn replay(case: &Case) -> Result<Vec<Witness>, String> {
    let mut f = Fixture::open(case.clients)?;
    let mut rows = Vec::new();
    // Every resource a step named, for the state witness.
    let mut named: BTreeMap<(u32, u64), ()> = BTreeMap::new();
    for (round, steps) in case.rounds.iter().enumerate() {
        let tick = round as u64 + 1;
        let at = |detail: String| format!("round={tick} {detail}");
        let mut receipts = vec![tick];
        let mut decided = vec![];
        for (n, s) in steps.iter().enumerate() {
            let c = s.client;
            let entity = f.entity(c)?;
            let generation = entity.map_or(0, |e| e.generation);
            match s.op {
                Op::Create => f.submit(c, UC_CREATE, 0, (0, 0), create_words(UC_KIND_SHIP, 0, 0, [0; 3], [0; 3]))?,
                Op::Destroy => {
                    let e = entity.ok_or_else(|| at(format!("step={n} no ship to destroy")))?;
                    f.submit(c, UC_DESTROY, e.generation, (e.frame, e.membership_epoch), [0; 12])?;
                }
                Op::Register => {
                    let r = ship_rows();
                    let mut h = 0;
                    let code = unsafe {
                        uc_registrar_register(f.clients[c], SHIP, generation, r.as_ptr(), r.len() as u32, &mut h)
                    };
                    if code != s.code || (code == UC_OK && h != s.handle) {
                        return Err(at(format!("step={n} register code {code} handle {h}")));
                    }
                    receipts.extend([u64::from(code), h]);
                }
                Op::Retire => {
                    let g = if s.generation != 0 { s.generation } else { generation.max(1) };
                    let code = unsafe { uc_registrar_retire(f.clients[c], SHIP, g) };
                    if code != s.code {
                        return Err(at(format!("step={n} retire code {code}")));
                    }
                    receipts.push(u64::from(code));
                }
                Op::Detach => {
                    let old = std::mem::replace(&mut f.clients[c], ptr::null_mut());
                    let stop = unsafe { uc_stop(old) };
                    check(unsafe { uc_destroy(old) })?;
                    receipts.push(u64::from(stop));
                    f.clients[c] = open_strict_offline(f.token, c as u64 + 1, UcConfig::toy(), None)
                        .map_err(|code| at(format!("re-attach {code}")))?;
                    f.seq[c] = 0;
                }
                Op::Claim | Op::Release | Op::Set => {
                    let kind = kind_code(s.kind.ok_or_else(|| at(format!("step={n} grant without kind")))?);
                    let resource = (s.handle << 24) | u64::from(s.index);
                    named.insert((kind, resource), ());
                    let (operation, value) = match s.op {
                        Op::Claim => (UC_CLAIM, 0),
                        Op::Release => (UC_RELEASE, 0),
                        _ => (UC_SET, s.value),
                    };
                    let cmd =
                        UcGrantCommand { kind, resource, request_id: s.id, epoch: s.epoch, operation, value, ..Default::default() };
                    let mut a = UcGrantAdmission::default();
                    check(unsafe { uc_grant_submit(f.clients[c], &cmd, &mut a) })?;
                    if a.code != UC_ACCEPTED {
                        return Err(at(format!("step={n} grant admission {}", a.code)));
                    }
                    receipts.extend([u64::from(kind), resource, a.actor, a.request_id, a.tick, a.epoch, a.due_tick]);
                    decided.push((n, c, kind, resource, s.id, s.outcome));
                }
            }
        }
        for &client in &f.clients {
            check(unsafe { uc_step(client, 1) })?;
        }
        for (n, c, kind, resource, id, outcome) in decided {
            let v = f.view(c, kind, resource, id)?;
            let expected = match outcome {
                Some(Outcome::Granted) => UC_GRANTED,
                Some(Outcome::Denied) => UC_DENIED,
                None => return Err(at(format!("step={n} grant without an outcome"))),
            };
            if v.terminal != expected {
                return Err(at(format!("step={n} client={c} terminal {} expected {expected} view {v:?}", v.terminal)));
            }
            receipts.extend([v.request_id, u64::from(v.terminal), v.terminal_epoch, v.effective_tick, v.flight_ship, v.flight_epoch]);
        }
        let mut state = vec![tick];
        for c in 0..f.clients.len() {
            let pose = f.view(c, UC_PAD, 1, 0)?;
            state.extend([c as u64, pose.seat, pose.frame, pose.pose_epoch, u64::from(pose.movement)]);
            for &(kind, resource) in named.keys() {
                let v = f.view(c, kind, resource, 0)?;
                state.extend([u64::from(kind), resource, v.holder, v.epoch, v.expires, v.value as u64]);
            }
        }
        let counts = fixtures::with_rules(f.token, |g| g.incarnation_counts()).map_err(|c| at(format!("rules {c}")))?;
        state.extend([counts.handles, counts.index, counts.rows, counts.ship_leases].map(|v| v as u64));
        rows.push((tick, hash_words(state), hash_words(receipts)));
    }
    Ok(rows)
}

#[derive(Serialize, Deserialize, PartialEq, Eq, Debug)]
struct Golden {
    tick: u64,
    state_hash: String,
    receipt_hash: String,
}

/// Replay every incarnation case and compare its witnesses with the goldens.
pub fn verify() -> Result<Vec<(String, Vec<Witness>)>, String> {
    let cases: Vec<Case> = serde_json::from_str(include_str!("../corpus/arbitration-incarnation.json"))
        .expect("valid incarnation corpus");
    let mut golden: BTreeMap<String, Vec<Golden>> =
        serde_json::from_str(include_str!("../corpus/arbitration-incarnation-expected.json"))
            .expect("valid incarnation witnesses");
    let bless = std::env::var_os("UC_BLESS_INCARNATION").is_some();
    let mut blessed = BTreeMap::new();
    let mut report = Vec::new();
    for case in cases {
        let rows = replay(&case).map_err(|d| format!("case={} {d} build={BUILD} flags={FLAGS:?}", case.name))?;
        let as_golden: Vec<Golden> =
            rows.iter().map(|(tick, s, r)| Golden { tick: *tick, state_hash: s.clone(), receipt_hash: r.clone() }).collect();
        if bless {
            blessed.insert(case.name.clone(), as_golden);
        } else {
            let expected = golden.remove(&case.name).ok_or_else(|| format!("missing incarnation golden {}", case.name))?;
            if let Some((e, a)) = expected.iter().zip(&as_golden).find(|(e, a)| e != a) {
                return Err(format!("case={} tick={} expected {e:?} actual {a:?} build={BUILD}", case.name, a.tick));
            }
            if expected.len() != as_golden.len() {
                return Err(format!("case={} tick_count expected {} actual {}", case.name, expected.len(), as_golden.len()));
            }
        }
        report.push((case.name, rows));
    }
    if bless {
        let path = concat!(env!("CARGO_MANIFEST_DIR"), "/corpus/arbitration-incarnation-expected.json");
        let text = serde_json::to_string_pretty(&blessed).expect("goldens serialise") + "\n";
        std::fs::write(path, text).map_err(|e| e.to_string())?;
    } else if !golden.is_empty() {
        return Err("unplayed incarnation goldens".into());
    }
    Ok(report)
}
