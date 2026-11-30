//! The checked-in toy input logs and per-tick witnesses for both replay targets.
#[cfg(test)]
mod abi_tests;
pub mod arbitration;
mod compare;
pub mod contact;
pub mod gate;
pub use compare::compare;
use serde::Deserialize;
use std::collections::BTreeMap;
use uc_core::executor::TICK_NANOS;
use ucsim::{UC_CLAIM, UC_RELEASE, UC_THRUST, UcCommand, UcConfig};

pub const BUILD: &str = env!("UC_BUILD");
pub const FLAGS: &str = env!("UC_FLAGS");

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Case {
    pub name: String,
    ticks: u32,
    pub restore_after: Option<u32>,
    commands: Vec<Command>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Command {
    tick: u64,
    entity: u64,
    request: u64,
    action: Action,
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum Action {
    Thrust(i64),
    Claim,
    Release,
}

impl Command {
    fn to_abi(&self) -> UcCommand {
        let mut command = UcCommand::toy();
        command.header.kind = match self.action {
            Action::Thrust(value) => {
                command.thrust.delta_vx_mm_s = value;
                UC_THRUST
            }
            Action::Claim => UC_CLAIM,
            Action::Release => UC_RELEASE,
        };
        command.header.target_tick = self.tick;
        command.header.entity = self.entity;
        command.header.request_id = self.request;
        command.header.source_seq = self.request;
        command
    }
}

pub fn cases() -> Vec<Case> {
    serde_json::from_str(include_str!("../corpus/cases.json")).expect("valid corpus logs")
}

pub fn perturbed() -> Case {
    serde_json::from_str(include_str!("../corpus/perturbed.json")).expect("valid negative control")
}

pub fn expected() -> BTreeMap<String, Vec<Tick>> {
    serde_json::from_str(include_str!("../corpus/expected.json")).expect("valid corpus witnesses")
}

fn hex(bytes: [u8; 32]) -> String {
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

#[derive(Clone, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Tick {
    pub tick: u64,
    pub bodies: Vec<Body>,
    pub receipts: Vec<Receipt>,
    pub state_hash: String,
    pub receipt_hash: String,
}

#[derive(Clone, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Body {
    pub entity: u64,
    pub x_mm: i64,
    pub vx_mm_s: i64,
    pub remainder: i64,
    pub seat_owner: u64,
}

#[derive(Clone, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Receipt {
    pub entity: u64,
    pub request_id: u64,
    pub tick: u64,
    pub code: u32,
}

pub fn replay(case: &Case) -> Result<Vec<Tick>, String> {
    let commands: Vec<_> = case.commands.iter().map(Command::to_abi).collect();
    let mut ticks = Vec::new();
    ucsim::replay_log(
        &commands,
        case.ticks,
        case.restore_after,
        |tick| tick * TICK_NANOS,
        |row, states, receipts| {
            ticks.push(Tick {
                tick: row.tick,
                bodies: states
                    .iter()
                    .map(|(id, b)| Body {
                        entity: id.0,
                        x_mm: b.x_mm,
                        vx_mm_s: b.vx_mm_s,
                        remainder: b.remainder,
                        seat_owner: b.seat_owner,
                    })
                    .collect(),
                receipts: receipts
                    .iter()
                    .map(|r| Receipt {
                        entity: r.entity,
                        request_id: r.request_id,
                        tick: r.tick,
                        code: r.code,
                    })
                    .collect(),
                state_hash: hex(row.state_hash),
                receipt_hash: hex(row.receipt_hash),
            });
        },
    )
    .map_err(|code| {
        format!(
            "case={} offline replay returned {code} build={BUILD} flags={FLAGS:?}",
            case.name
        )
    })?;
    Ok(ticks)
}
