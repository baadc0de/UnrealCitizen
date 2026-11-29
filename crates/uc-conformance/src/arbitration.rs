//! Shared-authority corpus. Each trace drives two ABI sessions plus a read-only observer.
use crate::{BUILD, FLAGS};
use serde::Deserialize;
use std::{
    collections::{BTreeMap, BTreeSet},
    ptr,
};
use ucsim::*;

#[derive(Deserialize, Clone, Copy)]
#[serde(rename_all = "snake_case")]
enum Kind {
    Seat,
    Pad,
    Garage,
    Door,
    Flight,
    Pose,
}

impl Kind {
    fn key(self, actor: u64) -> (u32, u64) {
        match self {
            Self::Seat => (UC_SEAT, 17),
            Self::Pad => (UC_PAD, 17),
            Self::Garage => (UC_GARAGE, 17),
            Self::Door => (UC_DOOR, 17),
            Self::Flight => (UC_FLIGHT_CONTROL, 4),
            Self::Pose => (UC_POSE, actor),
        }
    }
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Case {
    name: String,
    kind: Kind,
    rounds: Vec<Vec<Order>>,
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum Operation {
    Claim,
    Release,
    Use,
}

#[derive(Deserialize)]
#[serde(rename_all = "snake_case")]
enum Outcome {
    Granted,
    Denied,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Order {
    actor: u64,
    id: u64,
    op: Operation,
    epoch: u64,
    target: Option<Kind>,
    #[serde(default)]
    value: i64,
    #[serde(default)]
    drop_ack: bool,
    outcome: Outcome,
    terminal_epoch: u64,
    effective_tick: u64,
}

fn check(code: u32) -> Result<(), String> {
    if code == UC_OK {
        Ok(())
    } else {
        Err(format!("ucsim returned {code}"))
    }
}

struct Fixture {
    token: u64,
    clients: Vec<*mut UcSession>,
}
impl Fixture {
    fn open() -> Result<Self, String> {
        let mut f = Self {
            token: 0,
            clients: vec![],
        };
        let seat = UcSeatSpec {
            seat: 17,
            ship: 4,
            pilot: 1,
            ..Default::default()
        };
        unsafe { check(uc_registrar_create(1, &seat, 1, &mut f.token))? };
        for actor in 1..=3 {
            let mut client = ptr::null_mut();
            let cfg = UcConfig {
                actor,
                registrar: f.token,
                ..UcConfig::toy()
            };
            unsafe { check(uc_create(&cfg, &mut client))? };
            f.clients.push(client);
        }
        Ok(f)
    }
    fn read(
        &self,
        client: usize,
        key: (u32, u64),
        actor: u64,
        id: u64,
    ) -> Result<UcGrantView, String> {
        let mut view = UcGrantView::default();
        unsafe {
            check(uc_grant_read(
                self.clients[client],
                key.0,
                key.1,
                actor,
                id,
                &mut view,
            ))?
        };
        Ok(view)
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        for client in self.clients.drain(..) {
            unsafe {
                uc_destroy(client);
            }
        }
        if self.token != 0 {
            uc_registrar_destroy(self.token);
        }
    }
}

/// Each ordered witness hashes LE integer fields, independently of native record padding.
fn hash_words(words: impl IntoIterator<Item = u64>) -> String {
    let mut h = blake3::Hasher::new();
    for word in words {
        h.update(&word.to_le_bytes());
    }
    h.finalize().to_hex().to_string()
}

impl Order {
    fn submit(
        &self,
        f: &Fixture,
        case: &Case,
        tick: u64,
        admissions: &mut BTreeMap<(u64, u64), UcGrantAdmission>,
        receipts: &mut Vec<u64>,
    ) -> Result<(u32, u64), String> {
        let key = self.target.unwrap_or(case.kind).key(self.actor);
        let operation = match self.op {
            Operation::Claim => UC_CLAIM,
            Operation::Release => UC_RELEASE,
            Operation::Use => UC_USE,
        };
        let cmd = UcGrantCommand {
            kind: key.0,
            resource: key.1,
            request_id: self.id,
            epoch: self.epoch,
            operation,
            value: self.value,
            ..Default::default()
        };
        let mut a = UcGrantAdmission::default();
        let actor_index = match self.actor {
            1 => 0,
            2 => 1,
            _ => return Err("unknown corpus actor".into()),
        };
        unsafe { check(uc_grant_submit(f.clients[actor_index], &cmd, &mut a))? };
        if a.code != UC_ACCEPTED || a.actor != self.actor || a.request_id != self.id {
            return Err(format!(
                "tick={tick} entity={} field=admission {a:?}",
                self.actor
            ));
        }
        if let Some(prior) = admissions.insert((self.actor, self.id), a)
            && prior != a
        {
            return Err(format!(
                "tick={tick} entity={} field=retry {a:?}",
                self.actor
            ));
        }
        receipts.extend([
            u64::from(key.0),
            key.1,
            a.actor,
            a.request_id,
            a.tick,
            a.epoch,
            a.due_tick,
            u64::from(a.code),
        ]);
        Ok(key)
    }

    fn check_terminal(
        &self,
        f: &Fixture,
        case: &Case,
        tick: u64,
        receipts: &mut Vec<u64>,
    ) -> Result<(), String> {
        let key = self.target.unwrap_or(case.kind).key(self.actor);
        // Drop this client's first acknowledgement. Its request remains committed;
        // a later send must recover the identical terminal even after another grant.
        let client = if self.drop_ack {
            2
        } else {
            (self.actor - 1) as usize
        };
        let v = f.read(client, key, self.actor, self.id)?;
        let expected = match self.outcome {
            Outcome::Granted => UC_GRANTED,
            Outcome::Denied => UC_DENIED,
        };
        if (
            v.actor,
            v.request_id,
            v.terminal,
            v.terminal_epoch,
            v.effective_tick,
        ) != (
            self.actor,
            self.id,
            expected,
            self.terminal_epoch,
            self.effective_tick,
        ) {
            return Err(format!(
                "tick={tick} entity={} field=terminal request={} actual={v:?}",
                self.actor, self.id
            ));
        }
        receipts.extend([
            v.actor,
            v.request_id,
            u64::from(v.terminal),
            v.terminal_epoch,
            v.effective_tick,
        ]);
        if v.flight_ship != 0 {
            receipts.extend([v.flight_ship, v.flight_epoch]);
        }
        Ok(())
    }
}

pub type Witness = (u64, String, String);
pub type Report = Vec<(String, Vec<Witness>)>;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ExpectedLease {
    kind: u32,
    id: u64,
    holder: u64,
    epoch: u64,
    expires: u64,
    value: i64,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ExpectedPose {
    seat: u64,
    frame: u64,
    epoch: u64,
    movement: u32,
    x_mm: i64,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct ExpectedTick {
    tick: u64,
    leases: Vec<ExpectedLease>,
    poses: [ExpectedPose; 2],
    state_hash: String,
    receipt_hash: String,
}

macro_rules! field {
    ($tick:expr,$entity:expr,$name:literal,$expected:expr,$actual:expr) => {
        if $expected != $actual {
            return Err(format!(
                "tick={} entity={} field={} expected={} actual={}",
                $tick, $entity, $name, $expected, $actual
            ));
        }
    };
}

impl ExpectedLease {
    fn compare(&self, tick: u64, v: &UcGrantView) -> Result<(), String> {
        field!(tick, self.id, "lease.holder", self.holder, v.holder);
        field!(tick, self.id, "lease.epoch", self.epoch, v.epoch);
        field!(tick, self.id, "lease.expires", self.expires, v.expires);
        field!(tick, self.id, "lease.value", self.value, v.value);
        Ok(())
    }
}

impl ExpectedPose {
    fn compare(&self, tick: u64, actor: u64, v: &UcGrantView) -> Result<(), String> {
        field!(tick, actor, "pose.seat", self.seat, v.seat);
        field!(tick, actor, "pose.frame", self.frame, v.frame);
        field!(tick, actor, "pose.epoch", self.epoch, v.pose_epoch);
        field!(tick, actor, "pose.movement", self.movement, v.movement);
        field!(tick, actor, "pose.x_mm", self.x_mm, v.x_mm);
        Ok(())
    }
}

fn replay(case: &Case, expected: &[ExpectedTick]) -> Result<Vec<Witness>, String> {
    let f = Fixture::open()?;
    let mut rows = Vec::new();
    let mut admissions = BTreeMap::new();
    let mut watched = BTreeSet::from([case.kind.key(1)]);
    if matches!(case.kind, Kind::Seat) {
        watched.insert(Kind::Flight.key(1));
    }
    field!(0, "all", "tick_count", expected.len(), case.rounds.len());
    for (index, (orders, golden)) in case.rounds.iter().zip(expected).enumerate() {
        let tick = index as u64 + 1;
        field!(tick, "all", "tick", golden.tick, tick);
        let mut receipts = Vec::new();
        for order in orders {
            watched.insert(order.submit(&f, case, tick, &mut admissions, &mut receipts)?);
        }
        for &client in &f.clients {
            unsafe { check(uc_step(client, 1))? };
        }
        for order in orders {
            order.check_terminal(&f, case, tick, &mut receipts)?;
        }
        let mut state = vec![tick];
        field!(
            tick,
            "all",
            "lease_count",
            golden.leases.len(),
            watched.len()
        );
        for (&key, lease) in watched.iter().zip(&golden.leases) {
            field!(tick, key.1, "lease.kind", lease.kind, key.0);
            field!(tick, key.1, "lease.id", lease.id, key.1);
            for (actor, pose) in [1, 2].into_iter().zip(&golden.poses) {
                let v = f.read(2, key, actor, 0)?;
                if v.tick != tick
                    || f.read(0, key, actor, 0)? != v
                    || f.read(1, key, actor, 0)? != v
                {
                    return Err(format!(
                        "tick={tick} entity={actor} field=baseline resource={key:?}"
                    ));
                }
                lease.compare(tick, &v)?;
                pose.compare(tick, actor, &v)?;
                state.extend([
                    u64::from(key.0),
                    key.1,
                    actor,
                    v.holder,
                    v.epoch,
                    v.expires,
                    v.value as u64,
                    v.seat,
                    v.frame,
                    v.pose_epoch,
                    u64::from(v.movement),
                    v.x_mm as u64,
                ]);
            }
        }
        let state_hash = hash_words(state);
        let receipt_hash = hash_words(receipts);
        field!(tick, "all", "state_hash", golden.state_hash, state_hash);
        field!(
            tick,
            "all",
            "receipt_hash",
            golden.receipt_hash,
            receipt_hash
        );
        rows.push((tick, state_hash, receipt_hash));
    }
    Ok(rows)
}

pub fn verify() -> Result<Report, String> {
    let cases: Vec<Case> = serde_json::from_str(include_str!("../corpus/arbitration.json"))
        .expect("valid arbitration corpus");
    let mut golden: BTreeMap<String, Vec<ExpectedTick>> =
        serde_json::from_str(include_str!("../corpus/arbitration-expected.json"))
            .expect("valid arbitration witnesses");
    let mut report = Vec::new();
    for case in cases {
        let expected = golden
            .remove(&case.name)
            .ok_or_else(|| format!("missing arbitration golden {}", case.name))?;
        let rows = replay(&case, &expected).map_err(|detail| {
            format!("case={} {detail} build={BUILD} flags={FLAGS:?}", case.name)
        })?;
        report.push((case.name, rows));
    }
    if !golden.is_empty() {
        return Err("unplayed arbitration goldens".into());
    }
    Ok(report)
}

#[cfg(test)]
mod baseline_tests {
    use super::*;

    #[test]
    fn divergence_identifies_the_first_incorrect_lease_field() {
        let expected = ExpectedLease {
            kind: UC_PAD,
            id: 17,
            holder: 2,
            epoch: 1,
            expires: 601,
            value: 0,
        };
        let view = UcGrantView {
            holder: 2,
            epoch: 2,
            expires: 601,
            ..Default::default()
        };
        let difference = expected.compare(1, &view).unwrap_err();
        assert!(
            difference.contains("tick=1 entity=17 field=lease.epoch"),
            "{difference}"
        );
    }
}
