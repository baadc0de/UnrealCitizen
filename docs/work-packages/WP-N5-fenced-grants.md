# WP-N5 — Fenced grants for exclusive actions

**Goal:** no exclusive action (seat, door, pad, Garage retrieval, flight control) is ever decided locally. Audit every
place that decides one today and route it through a fenced grant with an effective tick and an idempotent receipt,
served in Phase 0 by a **shared in-process test registrar**. Phase 0 of D20; gate **Authority**
(`docs/04-persistent-universe.md` §6). Depends on WP-N1 (sessions) and WP-N2 (corpus).

## Inputs

- `docs/04-persistent-universe.md` §2.3 (pessimistic claims), §3 (receipts); `docs/pu/studies/astra-ffi-review.md` §4.1.
- Today's local decisions (cited in the review): `game/Source/UnrealCitizen/Private/SCGarageSubsystem.cpp:445-484`
  (bay occupancy by scanning local actors), `plugins/SCBridge/Source/SCBridge/Private/SCFirstPersonCharacter.cpp:208,666`
  (door sensors and door orders), `SCSeatRuntime.cpp:294-298,461-471` (seat entry disables CMC locally),
  `SCShipLinkDoors.cpp`, `SCShipLinkSubsystem.h:72` (the player is `"you"`).
- Orrery's lease semantics: `out/orrery/crates/orrery_persistd/src/lease.rs` (claim kinds, fencing, TTL),
  `docs/adr/0007-authority-and-leases.md` (both in the Orrery clone).

## Scope

1. **Audit:** a table of every local exclusive decision in the game and the shared plugin, with file:line and the grant
   it becomes.
2. **Grant model** in `uc-rules`: claim, grant or deny with epoch and effective tick, release, expiry; idempotent by
   request id; stale epochs rejected. Pure Rust, so the same arbitration runs in the Linux corpus.
3. **Shared test registrar:** one registrar object per process (in `ucsim`), passed to each session through `Config`, so
   the sessions of several PIE clients in one editor process arbitrate through the same registrar over an in-process
   channel with a configurable delay. The `persistd` registrar replaces it in Phase 2 behind the same interface.
4. **Integrations** (each requests a grant and acts on the receipt; one round trip of latency is accepted):
   - seats: a seat grant changes membership, movement mode and pose epoch atomically; late walking samples from the
     old epoch are discarded; the **pilot seat grant carries the flight-control lease**;
   - doors and Ship Link door orders;
   - pads and Garage retrieval: a pad reservation grant before a ship is placed on a bay.
5. Reserve a contact-group claim kind for later ship-to-ship contact.
6. Arbitration corpus: the race cases below as WP-N2 corpus entries, run on Windows and in Arch.

## Verification

- **Authority gate:** two PIE clients race for one seat, one pad and one Garage retrieval: exactly one winning grant per
  contested resource; every request gets its admission receipt and exactly one terminal outcome (granted or denied);
  a dropped acknowledgement and a retried request return the same outcome without a second grant; an old-epoch command after a handoff
  has no effect; the two clients' UI and an observer agree; the arbitration corpus gives the same receipts on Linux.
- Existing seat, door and Garage automation still pass in single player.

## Out of scope

Networking and `persistd` (Phase 2). Rebase or close the stale PRs #27 (Ship Link) and #28 (Garage) before changing
those files.
