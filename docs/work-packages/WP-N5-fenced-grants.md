# WP-N5 — Fenced grants for exclusive actions

**Goal:** no exclusive action (seat, door, pad, Garage retrieval, flight control) is ever decided locally. Audit every
place that decides one today, and route it through a fenced grant with an effective tick and an idempotent receipt,
served in Phase 0 by a test registrar in the `ucsim` session. Phase 0 of D20; gate **Authority**
(`docs/04-persistent-universe.md` §6). Depends on WP-N1.

## Inputs

- `docs/04-persistent-universe.md` §2.3 (pessimistic claims), §3 (receipts); `docs/pu/studies/astra-ffi-review.md` §4.1.
- Today's local decisions (`docs/pu/studies/astra-ffi-review.md` cites): `game/Source/UnrealCitizen/Private/SCGarageSubsystem.cpp:445-484`
  (bay occupancy by scanning local actors), `plugins/SCBridge/Source/SCBridge/Private/SCFirstPersonCharacter.cpp:208,666`
  (door sensors and door orders), `SCSeatRuntime.cpp:294-298,461-471` (seat entry disables CMC locally),
  `SCShipLinkDoors.cpp`, `SCShipLinkSubsystem.h:72` (the player is `"you"`).
- Orrery's lease semantics: `out/orrery/crates/orrery_persistd/src/lease.rs` (claim kinds, fencing, TTL),
  `docs/adr/0007-authority-and-leases.md`.

## Scope

1. Audit: a table of every local exclusive decision in the game and the shared plugin, with file:line and the grant it
   becomes.
2. Grant interface in `uc-rules`/`ucsim`: claim, grant/deny with epoch and effective tick, release, expiry; idempotent
   by request id; stale epochs rejected. A test registrar in the session; the `persistd` registrar replaces it in Phase 2.
3. Seat and door paths in Unreal request a grant and act on the receipt (one round trip of latency is accepted).
   A seat grant changes membership, movement mode and pose epoch atomically; late walking samples from the old epoch
   are discarded.
4. Reserve a contact-group claim kind for later ship-to-ship contact.

## Verification

- **Authority gate:** two clients race for one seat and one pad: one winner, one receipt; a dropped acknowledgement
  and a replayed request give no second grant; an old-epoch command after a handoff has no effect; the UI, an observer
  and the Linux verifier (WP-N2 corpus) agree.
- Existing seat, door and Garage automation still pass in single player.

## Out of scope

Networking and `persistd` (Phase 2). Rebase or close the stale PRs #27 (Ship Link) and #28 (Garage) before changing
those files.
