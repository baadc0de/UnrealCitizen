# Allocation registry

Every number the persistent-universe packages allocate, in one place: pack section kinds and schemas, the ABI's read
tiers and record sizes, capability bits, command kinds and refusal tags, event codes, entity and frame kinds, registrar
resource kinds, `UcApi` function slots, the registry encoding, checkpoint magic and `RULES_VERSION`, the prepared-record
and cache formats, rounding-row prefixes and decision ids.

The code defines the values; this file says **who owns each number, which PR allocated it and what is free**. A brief
states what a number means and points here for the number. Where this file and the code disagree, the code is right and
this file is corrected in the same PR.

**Status.**
- **Merged**: on `main`, read from the code line named in the section's "Defined in".
- **Reserved**: a merged PR set the number aside; the code refuses it or never advertises it.
- **Planned**: written in a brief or on an unmerged branch, not on `main`. A forecast under rule 3 below.
- **Free**: the next number of that space.
- **Proposed**: a rule this registry suggests and no package or owner has decided; listed again under "Open items".

Last checked against `main` at `29fb107` (WP-F7 PR 1, #111). Planned rows were read from the briefs on `main`
(WP-F7 PR 2, WP-F8 Part B) and from `origin/wp/F9-presentation` at `34ff719` (WP-F9 PR 1).

## 0. The allocation rule

This replaces the merge-order statements that were in WP-F7 "Deliverables" (its outcome is now known, §1–§9 below) and
restates WP-F9 "Numbering".

1. **Fixed at reservation, whatever the merge order:** capability bits (the coordinator's decision recorded in WP-F7
   "Numbering") and rounding-row prefixes (`F<n>-`, one per package). A package reserves them by adding a row here in
   the PR that merges its brief.
2. **Fixed at first merge:** pack section kinds and schemas, command kinds and their refusal tags, event codes,
   registrar resource kinds, `UcApi` slots, read tiers, the registry encoding, the checkpoint magic, `RULES_VERSION`
   and the prepared record's `RecordFormat`. The PR that introduces the thing takes the next free number in this file
   and changes its row from Planned to Merged in that same PR.
3. **A Planned row is a forecast.** A brief may be written against it. A PR that finds its Planned number taken
   renumbers on its branch before it merges, and its description states the final numbers.
4. **A number that was Merged or Reserved is never reused**, withdrawn ones included.

When each version number moves is `docs/04-persistent-universe.md` §3 "Version numbers: when each one moves".

## 1. Pack container and section kinds

Defined in `crates/uc-pack/src/lib.rs`: `MAGIC`, `MAGIC_V1`, `Kind::code`, `Kind::schema` (the schema written),
`Kind::schemas` (the schemas decoded). Layouts: `docs/pu/simulation-pack.md`.

| Item | Value | Owner | PR | Status |
|---|---|---|---|---|
| Container magic | `UCPACK\0\x02` (version 2); the version 1 magic is recognised and refused | WP-F2 PR 1 | #89 | Merged |
| Kind 1 `vehicle` | schema 1 | WP-N6, WP-F2 | #80, #89 | Merged |
| Kind 2 `environment` | schema 1 | WP-N6, WP-F2 | #80, #89 | Merged |
| Kind 3 `flight` | writes schema 2, decodes 1 and 2 | WP-F2 PR 2; schema 2 WP-F5 PR 2 | #90, #101 | Merged |
| Kind 4 `world` | writes schema 3, decodes 1 to 3 | WP-F3 PR 1; schema 2 WP-F5 PR 1; schema 3 WP-F6 PR 1 | #96, #100, #102 | Merged |
| Kind 5 `terrain` | schema 1 | WP-F3 PR 2 | #97 | Merged |
| Kind 5 `terrain`, schema 2 | `control_residual_max`, `control_count` | WP-F7 PR 3 | — | Planned (WP-F7 §21) |
| Kind 6 `quantum` | schema 1 | WP-F6 PR 1 | #102 | Merged |
| Kind 7 `actor` | schema 1 | WP-F8 PR 1 | #106 | Merged |
| Kind 8 `interior` | schema 1 | WP-F8 PR 1 | #106 | Merged |
| Kind 8 `interior`, next schema | ladder and seat parts | WP-F8 Part B | — | Planned, optional (WP-F8 §15.2) |
| Kind 9 `landing` | schema 1 | WP-F7 PR 1 | #111 | Merged |
| Kind 10 | — | — | — | Free |

The `(kind, schema)` pairs the rules require (`crates/uc-rules/src/content.rs`: `QUANTUM_SCHEMA` 1, `INTERIOR_SCHEMA` 1,
`WORLD_SCHEMA` 3; `crates/uc-rules/src/landing/mod.rs`: `LANDING_SCHEMA` 1): every ship `(quantum, 1)`,
`(interior, 1)`, `(landing, 1)` and its flight model's `(flight, 2)`; every environment `(interior, 1)`; a world
section must be schema 3.

## 2. The ABI: major, read tiers, record sizes

Defined in `crates/ucsim/src/records.rs` (`UC_ABI_VERSION`, `UC_*_SIZE_V3_*`) and `crates/ucsim/src/lib.rs` (`uc_read`:
the tier is the index of the published size the caller's `UcBuffers` and `UcPublication` prefixes select; both must
select the same one). The staged header `game/Source/ThirdParty/UcSimLib/include/ucsim.h` is identical to
`crates/ucsim/include/ucsim.h`.

`UC_ABI_VERSION` is **3**. **"v3.n" names read tier n**; it is not a constant and not a version a caller negotiates
(`docs/04-persistent-universe.md` §3 "Extension rule").

| Tier | Adds | `UcBuffers` | `UcPublication` | Owner | PR | Status |
|---|---|---:|---:|---|---|---|
| 0 (v3.0) | the registry arrays | 72 | 112 | WP-F1 | #92 | Merged |
| 1 (v3.1) | tombstones | 88 | 120 | WP-F1 | #92 | Merged |
| 2 (v3.2) | `UcMotion` 96, `UcActuation` 88 | 120 | 128 | WP-F4 PR 1 | #94 | Merged |
| 3 (v3.3) | `UcQuantum` 104 | 136 | 136 | WP-F6 PR 2 | #103 | Merged |
| 4 (v3.4) | `UcWalker` 176, `UcLiftState` 80, `UcAperture` 48; `UcStatus` grows from 72 to 104 | 184 | 152 | WP-F8 PR 2 | #107 | Merged |
| 5 (v3.5, `TIER_LANDING`) | `UcLanding` 56, `UcPad` 56, `UcFrameAperture` 32; `UcEvent` v4 (72 bytes) at and above this tier | 232 | 168 | WP-F7 PR 2 | — | Planned (WP-F7 §9) |
| 6 | — | — | — | — | — | Free |

Other published sizes on `main`, each the record's only size (`_V3_0`): `UcAdmission` 48, `UcSchedule` 72,
`UcSendSample` 32, `UcGrantCommand` 48, `UcGrantAdmission` 56, `UcGrantView` 136, `UcSeatSpec` 32, `UcFrame` 104,
`UcEntityView` 192, `UcReceipt` 56, `UcEvent` 64, `UcTombstone` 32; frozen for the major: `UcCursor` 32, `UcConfig` 128.
`UcCommand` is 176 bytes (an 80-byte header and a 96-byte payload); the payloads the header asserts: `UcWalk` 72,
`UcDoorOrder` 24, `UcLiftCall` 24. `UC_CHECKPOINT_MAX_BYTES` is 405,289,256.

`UcShipResource` 24 and `UcContentItem` 120, both 8-byte aligned (WP-F9 PR 1, #193, Merged; size, offsets and alignment asserted in `lib.rs` and `ucsim.h`; `UcShipResource` declares its alignment, `#[repr(C, align(8))]` and `UCSIM_ALIGNED(8)`, since its `u32` fields alone align it to 4).
`UcSkyBody` 48, `UcSun` 24 and `UcLocalSun` 40 (#229, Merged; sizes and offsets asserted in `lib.rs` and `ucsim.h`).
Planned: `UcLogEntry` (WP-F9 Part B, size with its PR).
`UC_CAP_PLANET`'s records (WP-W9 PR F; sizes, offsets and alignment asserted in `lib.rs` and `ucsim.h`): `UcPlanetConfig` 72,
`UcPlanetBody` 24, `UcPlanetStatus` 320, `UcPlanetBodyInfo` 40 (v3.0) / 72 (v3.1, adds `orbit_key`, WP-W9 J2) and `UcPlanetTile` 144 (records under the extension rule), and the
plain array elements `UcPlanetPost` 32 and `UcPlanetTexel` 24, both 8-byte aligned. `UcPlanetPost.reserved[0]` tags ground (0), sea ice (1) or lasting snow (2). The planet generator's version, 5, is
`crates/uc-planet/src/planet.rs` `GENERATOR_VERSION` (the stored maps' key, WP-W9 §5.1). Version 2 repaired the face edges, version 3 added dry relief and smooth shores, and version 4 added wet relief. Version 5 adds rock-dependent shore detail and rounds lake shores (WP-W10 PR 5d).

Return codes (`records.rs`): `UC_OK` 0, `UC_INVALID` 1, `UC_UNSUPPORTED` 2, `UC_BUSY` 3, `UC_TOO_SMALL` 4, `UC_RESYNC` 5,
`UC_NO_DATA` 6, `UC_STOPPED` 7, `UC_PANIC` 8, `UC_POISONED` 9, `UC_INCOMPATIBLE` 10, `UC_BAD_FP_MODE` 11 (#105), `UC_PLANET_CANCELLED`
12 (WP-W9 PR F: the cancelled bake's answer in `UcPlanetStatus.result`; the receipt code `UC_CANCELLED`'s 12 is another space). 13 is
free.

## 3. Capability bits (`UcApi.capabilities`)

Defined in `crates/ucsim/src/records.rs` (`UC_CAP_*`), with a compile-time assertion that the twenty-four bits defined on `main` (bits 18 and 23 among them, Reserved) are
powers of two and pairwise disjoint. Library capabilities: `uc_get_api` advertises them; a session negotiates none.

| Bit | Value | Name | Owner | PR | Status |
|---:|---:|---|---|---|---|
| 0 | 1 | `UC_CAP_OFFLINE` | WP-N1 | #76 | Merged |
| 1 | 2 | `UC_CAP_LIVE` | WP-N1 | #76 | Merged |
| 2 | 4 | `UC_CAP_LOOPBACK` | WP-N1 | #76 | Merged |
| 3 | 8 | `UC_CAP_CORPUS` | WP-N1 | #76 | Merged |
| 4 | 16 | `UC_CAP_GRANTS` | WP-N5 | #79 | Merged |
| 5 | 32 | `UC_CAP_PACK` | WP-N6 | #80 | Merged |
| 6 | 64 | `UC_CAP_SCHEDULE` | WP-N1b | #83 | Merged |
| 7 | 128 | `UC_CAP_RENEW` | WP-N5b | #84 | Merged |
| 8 | 256 | `UC_CAP_SEAT_CATALOG` | WP-N5b | #84 | Merged |
| 9 | 512 | `UC_CAP_SET` | WP-N5b | #84 | Merged |
| 10 | 1,024 | `UC_CAP_LIFT` | WP-N5b | #84 | Merged |
| 11 | 2,048 | `UC_CAP_REGISTRY` | WP-F1 | #92 | Merged |
| 12 | 4,096 | `UC_CAP_TOMBSTONES` | WP-F1 | #92 | Merged |
| 13 | 8,192 | `UC_CAP_FLIGHT` | WP-F4 PR 1 | #94 | Merged |
| 14 | 16,384 | `UC_CAP_ENVIRONMENT` | WP-F5 PR 1 | #100 | Merged |
| 15 | 32,768 | `UC_CAP_QUANTUM` | WP-F6 PR 2 | #103 | Merged |
| 16 | 65,536 | `UC_CAP_FP_MODE` | the floating-point mode check | #105 | Merged |
| 17 | 131,072 | `UC_CAP_WALK` | WP-F8 PR 2 | #107 | Merged |
| 18 | 262,144 | `UC_CAP_WALK_GRANTS` | WP-F8 PR 3 | #107 defines it, never advertises it | Reserved |
| 19 | 524,288 | `UC_CAP_LANDING` | WP-F7 PR 2 | — | Planned, fixed (WP-F7 "Numbering") |
| 20 | 1,048,576 | WP-F7's second bit, "if it ever needs" one; WP-F7 says it does not | WP-F7 | — | Planned, fixed; unnamed (open item 3) |
| 21 | 2,097,152 | `UC_CAP_INCARNATION` | WP-F9 PR 1 | #193 | Merged |
| 22 | 4,194,304 | `UC_CAP_CONTENT` | WP-F9 PR 1 | #193 | Merged |
| 23 | 8,388,608 | `UC_CAP_LOG` (WP-F9 Part B's; #193 defines it, never advertises it) | WP-F9 Part B | #193 | Reserved |
| 24 | 16,777,216 | `UC_CAP_SKY` | WP-Y2 | #229 | Merged |
| 25 | 33,554,432 | `UC_CAP_PLANET` (the planet handle, WP-W9 §5.2) | WP-W9 PR F | #252 | Merged |
| 26–63 | — | — | — | — | Free |

## 4. Command kinds (`UcCommandHeader.kind`) and refusal tags

Defined in `crates/ucsim/src/records.rs`. A tagged refusal is a `DENIED` receipt whose `result` is
`(tag << 32) | code`, where the **tag is the command kind**; on `main` only kind 21 has one (`UC_QUANTUM_REFUSAL_TAG`).

| Kind | Name | Owner | PR | Status | Refusal codes under its tag |
|---:|---|---|---|---|---|
| 1 | `UC_THRUST` | WP-N1, WP-F1 | #76, #92 | Merged | — |
| 2 | `UC_CLAIM` (shares its value with the grant operation) | WP-N1, WP-F1 | #76, #92 | Merged | — |
| 3 | `UC_RELEASE` (likewise) | WP-N1, WP-F1 | #76, #92 | Merged | — |
| 4–6 | unallocated. The values are the grant operations `UC_USE`, `UC_RENEW`, `UC_SET` (§7), in the space kinds 2 and 3 share | — | — | Free; **Proposed:** never allocate them as command kinds (open item 6) | — |
| 7–15 | — | — | — | Free | — |
| 16 | `UC_CREATE` | WP-F1 | #92 | Merged | code 1 `IN_PAD_VOLUME`: Planned (WP-F7 PR 2); codes 2–4 withdrawn in WP-F7's review round 11, never reused |
| 17 | `UC_DESTROY` | WP-F1 | #92 | Merged | — |
| 18 | `UC_REFRAME` | WP-F1 | #92 | Merged | code 1 `IN_PAD_VOLUME`: Planned (WP-F7 PR 2); codes 2–4 withdrawn in WP-F7's review round 11, never reused (as under tag 16) |
| 19 | `UC_PILOT` (system: the registrar's pilot state) | WP-F4 PR 1 | #94 | Merged | — |
| 20 | `UC_DEMAND` | WP-F4 PR 1 | #94 | Merged | — |
| 21 | `UC_QUANTUM` | WP-F6 PR 2 | #103 | Merged | codes 1–21 (WP-F6 §4.4): Merged |
| 22 | `UC_WALK` | WP-F8 PR 2 | #107 | Merged | none: a `DENIED` has result 0 (also for a never-created id); a mismatched frame, membership epoch, generation or pose epoch, or a destroyed id, is `STALE` |
| 23 | `UC_SEATING` (system) | WP-F8 PR 3 | #107 refuses it at admission (`UC_BAD_COMMAND`) | Reserved | — |
| 24 | `UC_DOOR_ORDER` | WP-F8 PR 2 | #107 | Merged | — |
| 25 | `UC_LIFT_CALL` | WP-F8 PR 2 | #107 | Merged | — |
| 26 | `UC_PAD_LEASE` (system) | WP-F7 PR 2 | — | Planned | — |
| 27 | `UC_PAD_SPAWN` | WP-F7 PR 2 | — | Planned | codes 1–13 |
| 28 | `UC_ENV_DOOR` (withdrawn before it is numbered if owner question 4 of WP-F7 §22 goes the other way) | WP-F7 PR 2 | — | Planned | codes 1–4 |
| 29 | — | — | — | Free | — |

Sub-enumerations (`records.rs`, all Merged): `UcWalk.action` 0 none, 1 `MountLadder` (admitted, executed `DENIED`
until WP-F8 Part B), 2 `Place`; `UcDoorOrder.action` 1 open, 2 close, 3 lock, 4 unlock, 5 close and lock, 6 open and
unlock; `UcLiftCall.action` 0 call a stop, 1 close; `UcQuantumOrder.action` 1 spool, 2 unspool, 3 target, 4 clear
target, 5 engage, 6 abort; flight modes 0 SCM, 1 boost, 2 maximum, 3 precision. Holds: `UC_HOLD_MAX` 600 ticks for a
demand; 1 to 60 ticks for `UC_WALK` (checked at admission in `crates/ucsim/src/host.rs`; no named constant).

## 5. Event codes (`UcEvent.code`) and the per-tick bound

| Code | Meaning | Owner | PR | Status |
|---:|---|---|---|---|
| 1–12 | the command result codes, one numbering seen in three places. **As an event** (an executed command's terminal outcome, `host.rs` `code`): `UC_STALE` 3, `UC_APPLIED` 7, `UC_GRANTED` 8, `UC_DENIED` 9, `UC_RELEASED` 10; an executed caller command's event comes with its receipt, a registrar-generated `UC_PILOT` transition's (`request_id` 0) with none. **In `UcAdmission`** (the result of `uc_submit`): `UC_ACCEPTED` 1, `UC_DUPLICATE` 2, `UC_LATE` 4, `UC_FULL` 5, `UC_BAD_COMMAND` 6, never events; and `UC_STALE` 3 for a live thrust sample already expired at submission. (`uc_grant_submit` likewise writes `UC_ACCEPTED` into `UcGrantAdmission` and can return `UC_FULL`.) **As a receipt without an event:** `UC_CANCELLED` 12 (`uc_stop` cancels a caller's queued command), and the `UC_STALE` of a live thrust accepted and then expired before its tick. `UC_SUPERSEDED` 11 is defined and unused since v3 | WP-N1, WP-N5, WP-F1 | #76, #79, #92 | Merged |
| 13–63 | — | — | — | Free; **Proposed:** keep them for receipt codes (open item 6) |
| 64–71 | `UC_QT_SPOOLED` 64, `UC_QT_CALIBRATED` 65, `UC_QT_CALIBRATION_LOST` 66, `UC_QT_DEPARTED` 67, `UC_QT_ARRIVED` 68, `UC_QT_ABORTED` 69, `UC_QT_DROPPED` 70, `UC_QT_READY` 71 | WP-F6 PR 2 | #103 | Merged |
| 72 | `UC_LANDED` | WP-F7 PR 2 | — | Planned |
| 73 | `UC_LIFTED` | WP-F7 PR 2 | — | Planned |
| 74 | `UC_SUPPORT_LOST` | WP-F7 PR 2 | — | Planned |
| 75 | `UC_PAD_VACATED` | WP-F7 PR 2 | — | Planned |
| 76– | — | — | — | Free |

**Bounds on `main`** (`records.rs`): `UC_QUEUE_CAPACITY` 128, `UC_EVENTS_PER_TICK_MAX` 196,992, `UC_HISTORY_CAPACITY`
32.

**Events per tick, by source.** `UC_EVENTS_PER_TICK_MAX` is the sum of this table's merged rows; a PR that adds a
source adds its row here and recomputes the constant, the checkpoint validator's watermark bound and the host's
preflight from the whole table.

| Source | At most per tick | Owner | Status |
|---|---:|---|---|
| Callers' commands, one event each | 128 (`UC_QUEUE_CAPACITY`) | WP-F6 §8.1 | Merged |
| A quantum order's extra events, at most 2 each | 2 × 128 | WP-F6 §8.1 | Merged |
| Stage 3q (at most 2 per ship) and stage 6 (at most 1 per ship in Transit, never in the same tick as its stage 3q) | 2 × 65,536 (`limits::LIVE`) | WP-F6 §8.1 | Merged |
| The registrar's pilot transitions (`UC_PILOT`, system, outside the callers' 128), one per ship | 65,536 | WP-F6 §8.1 | Merged |
| **Merged total** | **196,992** = 3 × 128 + 3 × 65,536 | | |
| The registrar's pad transitions (`UC_PAD_LEASE`, system), one per pad | 65,536 (`PADS_MAX`) | WP-F7 PR 2 (§9) | Planned |
| Stage 3L lift-offs, one per Landed ship | 65,536 | WP-F7 PR 2 | Planned |
| Stage 5L, one per ship | 65,536 | WP-F7 PR 2 | Planned |
| Stage 6 vacates, one per pad | 65,536 | WP-F7 PR 2 | Planned |
| `UC_SEATING` (system), "one registrar system command per live entity per tick" | not derived in the brief | WP-F8 PR 3 (§15.2) | Planned |

**Open item 1: the two planned bounds do not agree** (see "Open items").

## 6. Entity kinds, frame kinds, walker modes, stances, lift phases

Defined in `crates/ucsim/src/records.rs` unless named otherwise.

| Space | Values | Owner, PR | Status |
|---|---|---|---|
| Entity kind (`UcCreate.kind`, `UcEntityView.kind`, the encoding) | 1 ship, 2 body | WP-F1, #92 | Merged |
| | 3 walker (its content is its `actor` section's ordinal) | WP-F8 PR 2, #107 | Merged |
| Frame kind (`UcFrame.kind`) | 0 root, 1 content, 2 ship | WP-F1, #92 | Merged |
| Walker mode (`UcWalker.mode`, the encoding) | 0 Walking | WP-F8 PR 2, #107 | Merged |
| | 1 Ladder, 2 Transition, 3 Seated, 4 SeatPending, 5 SeatHold (restore refuses them) | WP-F8 PR 3 | Reserved (WP-F8 §15.2) |
| Published stance (`UcWalker.stance`) | 0 Stand, 1 Crouch | WP-F8 PR 2, #107 | Merged |
| Pack stance row (`uc-pack/src/actor.rs` `STANCES`; a different numbering from the published stance) | 0 Stand, 1 StandArmed, 2 Crouch, 3 Ladder, 4 Seated | WP-F8 PR 1, #106 | Merged |
| Lift phase (`uc-rules/src/aboard.rs` `phase`) | 0 Idle, 1 Closing, 2 Waiting, 3 Moving, 4 Opening, 5 Open | WP-F8 PR 2, #107 | Merged |
| Pose value (the `UC_POSE` resource) | `UC_WALKING` 1, `UC_SEATED` 2 | WP-N5, #79 | Merged |
| Session mode (`UcConfig.mode`) | `UC_OFFLINE` 0, `UC_LIVE` 1 | WP-N1, #76 | Merged |

## 7. Registrar resource kinds and grant operations

Defined in `crates/ucsim/src/records.rs`. The `kind` of `uc_grant_submit` and `uc_grant_read`.

| Value | Resource kind | Owner | PR | Status |
|---:|---|---|---|---|
| 1 | `UC_SEAT` | WP-N5 | #79 | Merged |
| 2 | `UC_DOOR` | WP-N5 | #79 | Merged |
| 3 | `UC_PAD` (WP-F7 PR 2 keeps the kind; its key becomes the content resource id) | WP-N5 | #79 | Merged |
| 4 | `UC_GARAGE` | WP-N5 | #79 | Merged |
| 5 | `UC_FLIGHT_CONTROL` | WP-N5, WP-F4 | #79, #94 | Merged |
| 6 | `UC_CONTACT_GROUP` (the reserved claim of `docs/04-persistent-universe.md` §2.3) | WP-N5 | #79 | Merged |
| 7 | `UC_POSE` (its `Use` samples are retired under `UC_CAP_WALK_GRANTS`, WP-F8 PR 3) | WP-N5 | #79 | Merged |
| 8 | `UC_LIFT` | WP-N5b | #84 | Merged |
| 9 | `UC_SHIP_SEAT` | WP-F9 PR 1 | #193 | Merged |
| 10 | `UC_SHIP_DOOR` | WP-F9 PR 1 | #193 | Merged |
| 11 | `UC_SHIP_LIFT` | WP-F9 PR 1 | #193 | Merged |
| 12 | — | — | — | Free |

Grant operations: claim 2 and release 3 (the command kinds' values), `UC_USE` 4, `UC_RENEW` 5, `UC_SET` 6. 7 is free.

Content-query kinds (`UcContentItem.kind`, a separate space; WP-F9 PR 1, #193, Merged): 1 vehicle, 2 environment, 3 pad
(answered from WP-F9 Part B), 4 destination, 5 body, 6 seat, 7 content frame.

## 8. `UcApi` function slots

Defined in `crates/ucsim/src/lib.rs` (`struct UcApi`, declaration order). The table starts with 16 bytes (`size`,
`version`, `capabilities`) and `toy_config` (128 bytes); slots are 8 bytes each from offset 144. `sizeof(UcApi)` = 464
(384 before WP-W9 PR F, 304 before #193, 360 before #229), `offsetof(UcApi, create)` = 144 and the offsets of slots 20–39 are asserted in the header
(`crates/ucsim/cbindgen.toml`); the other offsets of slots 2–19 follow from the declaration order and the asserted
total, and are not asserted one by one.

| # | Offset | Slot | Owner | PR | Status |
|---:|---:|---|---|---|---|
| 1–4 | 144–168 | `create`, `connect`, `submit`, `read` | WP-N1 | #76 | Merged |
| 5–7 | 176–192 | `status`, `stop`, `destroy` | WP-N1 | #76 | Merged |
| 8–10 | 200–216 | `step`, `checkpoint`, `restore` | WP-N1 | #76 | Merged |
| 11–12 | 224–232 | `diagnostics`, `run_corpus` | WP-N1 | #76 | Merged |
| 13–16 | 240–264 | `registrar_create`, `registrar_destroy`, `grant_submit`, `grant_read` | WP-N5 | #79 | Merged |
| 17 | 272 | `create_with_pack` | WP-N6 | #80 | Merged |
| 18 | 280 | `schedule` | WP-N1b | #83 | Merged |
| 19 | 288 | `registrar_seats` | WP-N5b | #84 | Merged |
| 20 | 296 | `lane_receipt` | WP-F1 | #92 | Merged |
| 21–27 | 304–352 | `create_strict_with_pack`, `registrar_register`, `registrar_retire`, `admitted_counts`, `content_count`, `content_item`, `content_id` (each offset asserted in `cbindgen.toml`) | WP-F9 PR 1 | #193 | Merged |
| 28–30 | 360–376 | `create_at`, `sun`, `local_sun` | WP-Y2 | #229 | Merged |
| 31–39 | 384–448 | `planet_open`, `planet_status`, `planet_cancel`, `planet_close`, `planet_body`, `planet_tile`, `planet_bound`, `planet_height`, `planet_map` (`UC_CAP_PLANET`, WP-W9 §5.2; each offset asserted in `cbindgen.toml`) | WP-W9 PR F | #252 | Merged |
| 40 | 456 | `planet_render_height` (optional `UC_CAP_PLANET` slot for the drawn sea bed) | WP-W10 PR 5b | | Active |
| next two | — | `log_control`, `log_read` | WP-F9 Part B | — | Planned; renumber past F's nine if it merges second (rule 3) |
| next | — | a walking-sample read call | WP-F8 PR 3 | — | Planned (named in WP-F9 "Numbering" only); likewise |

## 9. Registry encoding, checkpoint, rules version, tags and keys

| Item | Value | Defined in | Owner, PR | Status |
|---|---|---|---|---|
| Registry encoding | 5 (`VERSION`) | `crates/uc-rules/src/encoding.rs` | WP-F8 PR 2, #107 | Merged |
| Checkpoint magic | `UCN1CP08` (v8) | `crates/ucsim/src/checkpoint.rs` | WP-P5, #162 | Merged |
| `RULES_VERSION` | 5 | `crates/uc-rules/src/lib.rs` | WP-F8 PR 2, #107 | Merged |
| `UC_CHECKPOINT_MAX_BYTES` | 405,289,256 | `crates/ucsim/src/records.rs` | WP-F8 PR 2, #107 | Merged; recomputed by WP-F7 PR 2 |
| Earlier, superseded | checkpoint v1 and `RULES_VERSION` 1 (WP-N1, #76; the two-body fixture); encoding 1, checkpoint v3 and `RULES_VERSION` 2 (WP-F1, #92); encoding 2, checkpoint v4 and `RULES_VERSION` 3 (WP-F4 PR 1, #94); encoding 3 and checkpoint v5, `RULES_VERSION` unchanged (WP-F3 PR 1, #96); encoding 4, checkpoint v6 and `RULES_VERSION` 4 (WP-F6 PR 2, #103); checkpoint v7 (WP-F8 PR 2, #107) | the constants' history (`git log -G`) | — | never reused |
| Next: encoding 6, checkpoint `UCN1CP09` (v9), `RULES_VERSION` 6 | — | — | WP-F7 PR 2 | Planned (WP-F7 §9) |
| WP-F8 PR 3's walker tags (ladder, remount, transition, seat) | an extension of encoding 5 if every PR 2 checkpoint restores unchanged; else the next free encoding and checkpoint numbers | — | WP-F8 PR 3 | Planned, unnumbered (open item 2) |
| Flight model tags | `REF` version 2 `0x52454602`, `SUB` version 2 `0x53554202` | `crates/uc-rules/src/flight/reference.rs`, `substitute.rs` | WP-F5 PR 2, #101 | Merged |
| Rules identity derive key | `"UnrealCitizen rules identity v1"` | `crates/uc-rules/src/lib.rs` | WP-F4 PR 1, #94 | Merged |
| Content resource derive key | `"UnrealCitizen content resource v1"` | `crates/uc-rules/src/landing/resources.rs` | WP-F7 PR 1, #111 | Merged |

## 10. Prepared record, cache and gate script versions

| Item | Value | Defined in | Owner, PR | Status |
|---|---|---|---|---|
| `FUCPrepared::RecordFormat` | 36 | `game/Source/UnrealCitizen/Public/UCScenario.h` | WP-F10 PR 1, #98; 36: WP-K4 | Merged |
| `FUCPrepared::StampFormat` | 91 | `UCScenario.h` | Placed lift gateway timings, cleared item ports and loading-platform links | In review |
| `CACHE_FORMAT_VERSION` | 91 | `crates/scviewer-core/src/cache.rs` | Placed lift gateway timings, cleared item ports and loading-platform links, in step with the level stamp | In review |
| `CATALOGUE_VERSION` | 2 | `crates/scviewer-core/src/catalogue.rs` | viewer | Merged |
| Contact gate script | `contact-gate-v1` | `crates/uc-conformance/src/gate.rs` | WP-N6b, #85 | Merged |

WP-L4 PR 1 (#272) moved the stamp and cache to 86 for the light fog multiplier. WP-L4 PR 3 (#275) moved both to 87 for saved fog volumes and fog
lights. WP-W10 PR 1 (#278) moved both to 88 for prepared valleys with the packed ground arrays.

`RecordFormat` stayed 35 (36 since WP-K4) while the record gained `terrain_level` (#99), the actor pack and an always-present bundle
(#106) and `player_start` (#107); the rule from here on, accepted by the owner on 2026-12-04, is `WP-F10-scenario.md` §3 "When `RecordFormat`
moves".

## 11. Rounding rows and corpus classification

| Prefix | Rows | Status |
|---|---|---|
| WP-F4 §2's table (unprefixed "row n") | as that table | Merged |
| `F5-` | F5-1 to F5-12 | Merged (#100, #101) |
| `F6-` | F6-1 to F6-15 (WP-F6 §10) | Merged (#103) |
| `F7-` | F7-1, F7-4, F7-7 | Merged (#111, WP-F7 PR 1: `landing/resources.rs`, `uc-pack/src/landing.rs`) |
| | F7-12 and F7-13, their admission parts: the static carry charge `S_W`; the body-depth tests | Merged (#111: `landing/admission.rs`) |
| | F7-12 and F7-13, their runtime parts: the carry error at stages 1, 5 and 5L; the velocity clamp at stage 4 | Planned (WP-F7 PR 2) |
| | F7-2, F7-3, F7-5, F7-8 to F7-11, F7-15 to F7-17 | Planned (WP-F7 PR 2) |
| | F7-6, F7-14 | Reserved (WP-F7 Part B, PR 3: the corridor and the approach brain) |
| `F8-` | F8-1 (the DataCore `f32` conversion, `scviewer-core/src/actor_data.rs`) | Merged (#106, WP-F8 PR 1) |
| | F8-2 to F8-13, F8-17, F8-20, F8-21 | Merged (#107, WP-F8 PR 2) |
| | F8-14, F8-15, F8-16, F8-18 | Reserved (WP-F8 Part B) |
| | F8-19 | removed, never reused |

Frozen corpus baselines (`crates/uc-conformance/corpus/baselines/`): `pre-f5-reference`, `f5-pr1-reference`,
`f5-pr1-substitute`, `f6-pr1-reference`, `f6-pr1-substitute`, `f8-pr1-reference`, `f8-pr1-substitute`. Classification
lists (`crates/uc-conformance/src/rebaseline.rs`): `CHANGED_OR_ADDED_IN_PR1`, `CHANGED_IN_AIR`, `NEW_IN_PR2` (WP-F5),
`NEW_IN_F6`, `NEW_IN_F8`, `CHANGED_BY_F8` (empty). WP-F7 PR 1 added no list there: its changed vehicle sections are
printed by `crates/scviewer-core/tests/landing_data.rs` under the label `CHANGED_BY_F7_PR1`. Projections
(`uc_rules::encoding`), two separate paths that each decode encoding 5: `project_v4` (to encoding 4; F8 PR 1's
baselines) and `project_v3` (to encoding 3, making the same F8 assertion itself; the older baselines). `project_v3`
does not take `project_v4`'s output.

## 12. Decision ids

D1 to D22 are assigned in `docs/02-implementation-plan.md`; D21 is the replaceable flight model (2026-11-30, #91) and
D22 the AVBD solver (2026-12-02, #104). **D23** is the game direction (declared 2026-11-29, recorded by WP-W0, PR #82,
which numbered it D21 before main assigned that id; renumbered by the owner's decision of 2026-12-04). **D24** is the engine, the fork of
Unreal Engine 6 (2026-12-24, #120). **D25** is the round planets (2026-12-29), **D26** the sky and the weather (2026-12-30).
**The next free id is D27.**

## Open items

1. **`UC_EVENTS_PER_TICK_MAX` after WP-F7 PR 2 and WP-F8 PR 3.** Not decided here. Two derivations exist, and neither
   counts the other's sources:
   - WP-F7 PR 2 (§9): **459,136** = 3 × `UC_QUEUE_CAPACITY` + 5 × `limits::LIVE` + 2 × `PADS_MAX` = 384 + 327,680 +
     131,072. It adds the four Planned WP-F7 rows of §5 to the merged ones and has no row for a registrar system
     command per walker.
   - WP-F8 Part B (§15.2): **196,992 kept**, on the statement that "one registrar system command per live entity per
     tick" stays within the merged bound; it amends WP-F6 §8.1's derivation text and counts none of WP-F7's rows.

   Whichever PR merges second must recompute from the whole table in §5, and say whether `UC_SEATING` and
   `UC_PAD_LEASE` events fall inside or outside the `3 × UC_QUEUE_CAPACITY` term.
2. **The encoding, checkpoint and rules version of WP-F8 PR 3**, if it cannot extend encoding 5. Under rule 2 it takes
   checkpoint v9 if WP-F7 PR 2 has not merged, else v10. The encoding and `RULES_VERSION` both take 6 or 7 respectively.
   The later of the two PRs renumbers.
3. **Capability bit 20** is held for WP-F7 without a name or a use. Releasing it is WP-F7's or the coordinator's call;
   until then it is not free.
4. **The slot of WP-F8 PR 3's sample-read call** against WP-F9's slots: first merge decides (WP-F9 "Numbering").
5. **`UC_ENV_DOOR` (28)** exists only if owner question 4 of WP-F7 §22 keeps explicit door orders.
6. **Two proposals of this registry, for the coordinator:** command kinds 4–6 are never allocated (they are grant
   operation values, and kinds 2 and 3 already share that space); event codes 13–63 are kept for receipt codes, so a
   package's own events start at 64 as WP-F6's and WP-F7's do. Neither is a merged decision.
