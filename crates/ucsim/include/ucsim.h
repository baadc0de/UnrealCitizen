/* Win64 session ABI v3 (docs/work-packages/WP-F1-entity-registry.md section 3; v3.2 in
 * docs/work-packages/WP-F4-flight-rules.md section 5).
 * Records are little-endian, 8-byte aligned, with fixed-width fields. Every record
 * carries size and version (UC_ABI_VERSION); a record of another version is refused.
 * Extension rule. Records that may grow publish their sizes (UC_*_SIZE_V3_*).
 *  Inputs: size is a published size, or larger with every extra byte zero; fields
 *  beyond the caller's size read as zero. Outputs: set size (at least the v3.0 size)
 *  before the call; the library writes the largest published prefix that fits,
 *  zeroes the rest of the caller's size and sets size to the prefix. Publication
 *  arrays have aligned bases and strides (multiples of 8, at least the element's
 *  v3.0 size); each element is written like an output record. An optional array
 *  is used when the selected prefixes of both UcBuffers and UcPublication cover it;
 *  one without the other is UC_INVALID. UcCursor and UcConfig are frozen for v3.
 *  Plain arrays (commands, admissions, seat specs, corpus records) have a fixed
 *  stride for the whole major.
 * Commands: UcCommand is 176 bytes; header entity is the lane (the subject, a
 *  create's requested id, or zero to mint). Admission checks shape, lanes and
 *  timing; every precondition is checked at execution and ends in one terminal
 *  receipt. A create's receipt result is its id. UC_RESYNC delivers a full
 *  baseline: replace the whole entity and frame view. uc_lane_receipt recovers a
 *  lane's latest terminal receipt.
 * Positions: pos_mm is the floor millimetre, sub_mm sixtieths (0..59). Frames are
 *  X forward, Y right, Z up. Orientation (x, y, z, w) is scaled by 2^30; angular
 *  velocity is about body X (roll), Y (pitch), Z (yaw). UcMotion (v3.2) carries the
 *  exact lattice: s-units (1/3,600 um), v-units (1/60 um/s), w-units (1/60 udeg/s).
 * Quantum (UC_CAP_QUANTUM, v3.3, WP-F6 section 8.1): UC_QUANTUM orders a ship's drive under
 *  its occupied pilot (frame and frame_epoch zero); a refused order on a live ship is DENIED
 *  with result (UC_QUANTUM_REFUSAL_TAG << 32) | code, a 64-bit shift (the tag is 21ull).
 *  UcQuantum (one per ship, a function of stored state) arrives with UcBuffers and UcPublication v3.3; quantum events (codes 64-71) follow the command
 *  events; at most UC_EVENTS_PER_TICK_MAX events a tick. A call that could exhaust a session
 *  counter is refused UC_INVALID before any change, and the session becomes terminal.
 * Flight (UC_CAP_FLIGHT): UC_PILOT is trusted input (refused from callers of a
 *  session bound to a registrar, whose host submits the registrar's transitions);
 *  UC_DEMAND names the ship's current pilot and epoch and holds for hold_ticks.
 * Pointers address aligned, live, non-overlapping caller storage for one call.
 * Empty arrays may be NULL. Records are copied. No caller allocations escape.
 * Concurrent calls can return UC_BUSY. Only the live scheduler steps a live
 * session. Stop before detaching readers, then destroy with exclusive ownership.
 * UC_PANIC/UC_POISONED are terminal. Status, stop and destroy remain available.
 * Floating-point mode (UC_CAP_FP_MODE): every call but the uc_get_api bootstrap (which accepts
 *  any mode) requires MXCSR's control bits at UC_MXCSR_DEFAULT (0x1F80: exceptions masked, round
 *  to nearest, FTZ and DAZ off; the exception flags may be anything). On Windows that is the
 *  caller's obligation under the x64 calling convention; on Linux it is a ucsim precondition
 *  (System V lets a caller keep another mode).
 *  Save, set and restore MXCSR around each call if this thread may hold another mode. The library
 *  never writes MXCSR. Best-effort detection, not a guarantee: every function but uc_get_api
 *  refuses a call made in another mode with UC_BAD_FP_MODE before any argument or state is read,
 *  and writes no output (uc_create's handle included). A client that ran in another mode before
 *  UC_CAP_FP_MODE (a directed rounding mode on Linux) now gets UC_BAD_FP_MODE.
 * Walking (UC_CAP_WALK, v3.4, WP-F8 section 7): UC_CREATE kind UC_KIND_WALKER (content the actor
 *  ordinal, a pure yaw); UC_WALK latches a walker's input and runs its action, fenced by frame,
 *  frame_epoch and pose_epoch; UC_DOOR_ORDER and UC_LIFT_CALL name the ship (frame and frame_epoch
 *  zero) with the acting actor in the payload; command 23 is reserved. UcWalker, UcLiftState and
 *  UcAperture arrive with UcBuffers and UcPublication v3.4 (covered together); UcStatus v3.4 adds
 *  the walker diagnostics. UC_CAP_WALK_GRANTS (bit 18) is reserved for F8 Part B.
 * Incarnations (UC_CAP_INCARNATION, WP-F9 section 4): uc_create_strict_with_pack opens the only
 *  strict attachment (live, registrar and actor nonzero; its attach first releases the actor's own
 *  legacy UC_SEAT and UC_LIFT leases). A strict actor may not use UC_SEAT, UC_LIFT or UC_POSE
 *  (UC_INVALID at admission); its ship seats, doors and lifts are UC_SHIP_SEAT, UC_SHIP_DOOR and
 *  UC_SHIP_LIFT under handles uc_registrar_register allocates per live ship incarnation (1 to
 *  2^40 - 1, never reissued), ids (handle << 24) | index, only the exact registered rows.
 *  uc_registrar_retire and detach release and remove everything under a handle. uc_create and
 *  uc_create_with_pack always attach legacy. uc_stop returns UC_POISONED for a poisoned registrar.
 *  uc_admitted_counts reports the session's admitted commands and its attachment's first grant
 *  admissions. Content (UC_CAP_CONTENT, WP-F9 section 7.2): uc_content_count, uc_content_item and
 *  uc_content_id describe vehicles, environments, destinations, bodies, seats and content frames;
 *  pads (kind 3) are UC_UNSUPPORTED. UC_CAP_LOG (bit 23) is reserved for F9 Part B.
 * Sky (UC_CAP_SKY, docs/07-sky-and-weather.md section 5): uc_create_at gives a session the tick its
 *  first state is labelled with. uc_sun and uc_local_sun need no session: the sun over a body
 *  (UcSkyBody) at a tick, and the hour, sunrise and sunset at a place on it, bit-equal everywhere.
 *  Planet (UC_CAP_PLANET, WP-W9-planet-in-unreal.md section 5.2): a handle that bakes the ground of seeded round
 *  bodies on its own threads (or loads verified maps and orbit maps from the cache folder) and answers queries
 *  from any thread, with no session and no callback into the host: poll planet_status. planet_open validates the
 *  whole config, reads the piece library (a missing or wrong one is UC_INVALID) and returns at once; the bake
 *  (bodies one after another, then each uncached body's six orbit maps) runs on the library's thread and its
 *  progress (done of total weighted steps across the configured bodies) and failure, or the answer to
 *  planet_cancel, show up in UcPlanetStatus. A cancel stops the bake within the current step of the body or orbit
 *  face it is working on, and the result is UC_PLANET_CANCELLED whenever any body or face was left out; once the
 *  last face of the last body is in, a cancel leaves the handle ready (an in-flight cache write is given up
 *  without leaving a partial file). When UcPlanetConfig.cache is non-empty, each body's ground maps and
 *  six orbit maps are saved atomically under that folder and loaded on a later open when the key and checksum
 *  match; damaged, short, foreign, older or mismatched files are ignored with a log reason and rebuilt. A body's
 *  tiles, bound, height, body info and maps answer UC_NO_DATA until its maps are in, from any thread, also while
 *  later bodies still bake; each call validates the node's shape first (UC_INVALID), then the body's readiness,
 *  then the bounds that need the body's k. planet_height takes a unit direction in the body frame (its squared
 *  length within 2e-6 of 1); heights and positions are millimetres, above the reference sphere or in the tile's
 *  radial frame (UcPlanetTile.center_mm and axes). The optional planet_render_height slot takes the same arguments
 *  and returns the drawn bed for waves, including the shallow edge under sea ice. Orbit maps: planet_map serves the level the bake painted (10,
 *  or k - 6 on a small body), face by face as it goes in, and computes another level up to
 *  UC_PLANET_MAP_LEVEL_MAX on the calling thread; *required is the texel count, and a sizing call passes texels
 *  null with capacity 0 (UC_TOO_SMALL writes only *required). Lifetime: a UcPlanet* is a number, not an address,
 *  and no two planet_open calls of a process give the same one. planet_close cancels, joins the bake (stopping
 *  within the current step), waits for the calls in flight, which are answered as ever, and frees the planet.
 *  Every call with that handle that comes after the close has begun, a second close included, is UC_INVALID: from
 *  any thread, for the life of the process, also after the close has returned. The corpus flag bakes the config's
 *  bodies with the embedded sample pieces (tests; the pieces folder must then be null); the 10 km corpus body is
 *  uc-planet's Planet::test_body().
 *  Buffers: a tile is one UcPlanetTile record plus UC_PLANET_TILE_POSTS UcPlanetPost, row-major, the four border
 *  corners zero; every byte of a surface record is a share of 255 (soil, scree, rock, sand, cover, litter,
 *  moisture, warmth), the rock tint is in sRGB steps of the rock's red channel. The rules digest does not move by
 *  any of this.
 * Nanosecond timestamps are session-local. Grant admission, due, effective and
 * expiry ticks use the common registrar clock. Observer reads use grant_read.
 */


#ifndef UCSIM_H
#define UCSIM_H

/* Generated by cbindgen 0.29.2; do not edit. */

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stddef.h>
#if defined(_MSC_VER) && !defined(__clang__)
#define UCSIM_ALIGNED(n) __declspec(align(n))
#else
#define UCSIM_ALIGNED(n) __attribute__((aligned(n)))
#endif

#define UC_ABI_VERSION 3

#define UC_CAP_GRANTS 16

#define UC_CAP_PACK 32

#define UC_CAP_SCHEDULE 64

/*
 N5b: the UC_RENEW grant operation (a holder extends its lease under its fence).
 */
#define UC_CAP_RENEW 128

/*
 N5b: uc_registrar_seats adds seat mappings to a live registrar.
 */
#define UC_CAP_SEAT_CATALOG 256

/*
 N5b review: UC_SET, one atomic fenced write of an unheld resource's value (a door's target).
 */
#define UC_CAP_SET 512

/*
 N5b review: UC_LIFT, a lift carriage as one claimable resource.
 */
#define UC_CAP_LIFT 1024

/*
 F1: the entity registry (create, destroy, reframe), three-axis motion, uc_lane_receipt.
 */
#define UC_CAP_REGISTRY 2048

/*
 F1: the tombstone array (UcBuffers and UcPublication v3.1).
 */
#define UC_CAP_TOMBSTONES 4096

/*
 F4: flight (UC_PILOT, UC_DEMAND, UC_CREATE orientation, UcMotion and UcActuation in v3.2, filled orientation and
 angular velocity).
 */
#define UC_CAP_FLIGHT 8192

/*
 F5: the environment (WP-F5 §2.6): content frames may turn between publications (a spinning body's
 `UcFrame.orientation` is its orientation at the publication's tick), and stage 6 may reframe entities across a body's
 grid (visible as their frame and membership epoch).
 */
#define UC_CAP_ENVIRONMENT 16384

/*
 F6: the quantum drive (WP-F6 §8.1): `UC_QUANTUM` orders, the `UcQuantum` array (UcBuffers and UcPublication v3.3), the
 quantum events (codes 64–71) and tagged refusal receipts (`result = (21 << 32) | code`).
 */
#define UC_CAP_QUANTUM 32768

/*
 The floating-point mode check (`docs/04-persistent-universe.md` §3): every call requires the default x86-64 SSE mode
 (Windows: the caller's obligation under the x64 calling convention; Linux: a ucsim precondition); every entry point
 but `uc_get_api` detects a call made in another mode and refuses it with `UC_BAD_FP_MODE`.
 */
#define UC_CAP_FP_MODE 65536

/*
 F8 (WP-F8 §7): the walker kind, `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`, the sensors and the lift's phase machine,
 the `UcWalker`, `UcLiftState` and `UcAperture` arrays (UcBuffers and UcPublication v3.4) and `UcStatus` v3.4.
 */
#define UC_CAP_WALK 131072

/*
 F8 Part B (PR 3): seats, ladders, walking samples and the registrar's retention. Reserved: never advertised by PR 2.
 */
#define UC_CAP_WALK_GRANTS 262144

/*
 F9 (WP-F9 §4, §7.1): incarnation handles — `uc_create_strict_with_pack` (strict attachments), registration and
 retirement of ship incarnations under handles (kinds `UC_SHIP_SEAT`, `UC_SHIP_DOOR`, `UC_SHIP_LIFT`, ids
 `(handle << 24) | index`), detach retiring a strict attachment's handles, `uc_admitted_counts`, and `uc_stop`'s
 `UC_POISONED` for a poisoned registrar.
 */
#define UC_CAP_INCARNATION 2097152

/*
 F9 (WP-F9 §7.2): the content queries `uc_content_count`, `uc_content_item` (`UcContentItem`) and `uc_content_id`.
 */
#define UC_CAP_CONTENT 4194304

/*
 F9 Part B (WP-F9 §18.1): the host command log. Reserved: never advertised by F9 PR 1.
 */
#define UC_CAP_LOG 8388608

/*
 The sky's clock (`docs/07-sky-and-weather.md` §5): a session's start label (`uc_create_at`), and the calls without a
 session `uc_sun` (`UcSkyBody`, `UcSun`) and `uc_local_sun` (`UcLocalSun`).
 */
#define UC_CAP_SKY 16777216

/*
 The planet handle (`docs/work-packages/WP-W9-planet-in-unreal.md` §5.2): `planet_open` bakes seeded round bodies
 on its own threads and answers queries from any thread, without a session and without a callback into the host.
 */
#define UC_CAP_PLANET 33554432

#define UC_SEAT 1

#define UC_DOOR 2

#define UC_PAD 3

#define UC_GARAGE 4

#define UC_FLIGHT_CONTROL 5

#define UC_CONTACT_GROUP 6

#define UC_POSE 7

#define UC_LIFT 8

/*
 WP-F9 §4.1 (UC_CAP_INCARNATION): a registered ship incarnation's seat, door and lift, id `(handle << 24) | index`;
 only strict attachments, only their own handles' exact registered rows.
 */
#define UC_SHIP_SEAT 9

#define UC_SHIP_DOOR 10

#define UC_SHIP_LIFT 11

/*
 WP-F9 §7.1: rows per registration (a per-call shape limit: above it UC_INVALID).
 */
#define UC_SHIP_ROWS_MAX 256

/*
 WP-F9 §7.2 (UC_CAP_CONTENT): content query kinds. Pads are F9 Part B's (UC_UNSUPPORTED until then).
 */
#define UC_CONTENT_VEHICLE 1

#define UC_CONTENT_ENVIRONMENT 2

#define UC_CONTENT_PAD 3

#define UC_CONTENT_DESTINATION 4

#define UC_CONTENT_BODY 5

#define UC_CONTENT_SEAT 6

#define UC_CONTENT_FRAME 7

/*
 UcContentItem.flags: a destination on its parent's surface.
 */
#define UC_CONTENT_ON_PARENT_SURFACE 1

/*
 UcContentItem.flags: reserved for a seat's pilot flag; zero in v3.0 (the content carries none).
 */
#define UC_CONTENT_SEAT_PILOT 2

/*
 UcContentItem.flags: a frame spins.
 */
#define UC_CONTENT_SPINS 4

/*
 UcContentItem.flags: reserved for "seat flag known"; zero in v3.0.
 */
#define UC_CONTENT_SEAT_FLAG_KNOWN 2147483648

#define UC_USE 4

#define UC_RENEW 5

#define UC_SET 6

#define UC_WALKING 1

#define UC_SEATED 2

#define UC_CAP_OFFLINE 1

#define UC_CAP_LIVE 2

#define UC_CAP_LOOPBACK 4

#define UC_CAP_CORPUS 8

#define UC_QUEUE_CAPACITY 128

/*
 The most events one tick can publish (WP-F6 §8.1): 3 × UC_QUEUE_CAPACITY + 3 × the live-entity limit 65,536.
 */
#define UC_EVENTS_PER_TICK_MAX 196992

#define UC_HISTORY_CAPACITY 32

/*
 Live thrust sample lifetime on the session clock.
 */
#define UC_INPUT_LIFETIME_NS 100000000

#define UC_CONNECTION_LOCAL 1

#define UC_LEASE_NONE 0

#define UC_OK 0

#define UC_INVALID 1

#define UC_UNSUPPORTED 2

#define UC_BUSY 3

#define UC_TOO_SMALL 4

#define UC_RESYNC 5

#define UC_NO_DATA 6

#define UC_STOPPED 7

#define UC_PANIC 8

#define UC_POISONED 9

#define UC_INCOMPATIBLE 10

/*
 The calling thread's MXCSR control bits are not those of `UC_MXCSR_DEFAULT` (FTZ, DAZ, another rounding mode or an
 unmasked exception), which breaks the contract of every call (`UC_CAP_FP_MODE`): detected, the call was refused, and
 no state read or changed, no output written. Set the default mode around every call (the exception flags may be anything) and repeat it.
 */
#define UC_BAD_FP_MODE 11

/*
 The floating-point mode every call requires: MXCSR with every exception masked, round to nearest, FTZ and DAZ off.
 */
#define UC_MXCSR_DEFAULT 8064

/*
 MXCSR's sticky exception flags (bits 0-5): status, not mode; the check ignores them.
 */
#define UC_MXCSR_FLAGS 63

#define UC_OFFLINE 0

#define UC_LIVE 1

/*
 Command kinds. Claim and release share their values with the grant operations.
 */
#define UC_THRUST 1

#define UC_CLAIM 2

#define UC_RELEASE 3

#define UC_CREATE 16

#define UC_DESTROY 17

#define UC_REFRAME 18

/*
 F4: the registrar's post-transition pilot state; trusted (refused from callers of a bound session).
 */
#define UC_PILOT 19

/*
 F4: a pilot's demand, held for hold_ticks.
 */
#define UC_DEMAND 20

/*
 F6: a pilot's quantum order (UcQuantumOrder): applied only when (pilot, flight_epoch) is the ship's occupied pilot.
 */
#define UC_QUANTUM 21

/*
 F8: a walker's input and action (UcWalk), fenced by the header's frame and frame_epoch and the payload's pose_epoch.
 */
#define UC_WALK 22

/*
 F8: an order for one aperture of a ship incarnation (UcDoorOrder); the header names the ship (frame and frame_epoch
 zero), the acting actor rides in the payload.
 */
#define UC_DOOR_ORDER 24

/*
 F8: a lift call or close (UcLiftCall), as UC_DOOR_ORDER. Command 23 is reserved for UC_SEATING (F8 Part B) and refused
 at admission until then.
 */
#define UC_LIFT_CALL 25

/*
 UcWalk.action.
 */
#define UC_WALK_NONE 0

#define UC_WALK_MOUNT_LADDER 1

#define UC_WALK_PLACE 2

/*
 UcDoorOrder.action.
 */
#define UC_DOOR_OPEN 1

#define UC_DOOR_CLOSE 2

#define UC_DOOR_LOCK 3

#define UC_DOOR_UNLOCK 4

#define UC_DOOR_CLOSE_AND_LOCK 5

#define UC_DOOR_OPEN_AND_UNLOCK 6

/*
 UcLiftCall.action.
 */
#define UC_LIFT_CALL_STOP 0

#define UC_LIFT_CLOSE 1

/*
 UcQuantumOrder.action.
 */
#define UC_QT_SPOOL 1

#define UC_QT_UNSPOOL 2

#define UC_QT_TARGET 3

#define UC_QT_CLEAR_TARGET 4

#define UC_QT_ENGAGE 5

#define UC_QT_ABORT 6

/*
 Quantum event codes (UcEvent.code; actor and request_id zero), after the tick's command events.
 */
#define UC_QT_SPOOLED 64

#define UC_QT_CALIBRATED 65

#define UC_QT_CALIBRATION_LOST 66

#define UC_QT_DEPARTED 67

#define UC_QT_ARRIVED 68

#define UC_QT_ABORTED 69

#define UC_QT_DROPPED 70

#define UC_QT_READY 71

/*
 A refused UC_QUANTUM receipt's result: `(UC_QUANTUM_REFUSAL_TAG << 32) | code`, code 1 to 21 (WP-F6 §4.4).
 The tag is a 64-bit literal (`21ull`), so the shift is defined in C and C++; the header's trailer asserts refusal 1.
 */
#define UC_QUANTUM_REFUSAL_TAG 21ull

/*
 Flight modes (UcDemand.mode, UcActuation.mode).
 */
#define UC_MODE_SCM 0

#define UC_MODE_BOOST 1

#define UC_MODE_MAXIMUM 2

#define UC_MODE_PRECISION 3

/*
 The longest demand hold, in ticks.
 */
#define UC_HOLD_MAX 600

/*
 Entity kinds (UcCreate.kind, UcEntityView.kind).
 */
#define UC_KIND_SHIP 1

#define UC_KIND_BODY 2

/*
 F8: a walker; its content is its actor ordinal (UC_CAP_WALK).
 */
#define UC_KIND_WALKER 3

/*
 Frame kinds (UcFrame.kind).
 */
#define UC_FRAME_ROOT 0

#define UC_FRAME_CONTENT 1

#define UC_FRAME_SHIP 2

#define UC_ACCEPTED 1

#define UC_DUPLICATE 2

#define UC_STALE 3

#define UC_LATE 4

#define UC_FULL 5

#define UC_BAD_COMMAND 6

#define UC_APPLIED 7

#define UC_GRANTED 8

#define UC_DENIED 9

#define UC_RELEASED 10

/*
 Defined, unused since v3: every thrust executes in log order (WP-F1 §2).
 */
#define UC_SUPERSEDED 11

#define UC_CANCELLED 12

/*
 Published sizes of the records under the extension rule (WP-F1 §3). A record grows only by a new published size.
 */
#define UC_BUFFERS_SIZE_V3_0 72

#define UC_BUFFERS_SIZE_V3_1 88

#define UC_BUFFERS_SIZE_V3_2 120

#define UC_BUFFERS_SIZE_V3_3 136

#define UC_BUFFERS_SIZE_V3_4 184

#define UC_PUBLICATION_SIZE_V3_0 112

#define UC_PUBLICATION_SIZE_V3_1 120

#define UC_PUBLICATION_SIZE_V3_2 128

#define UC_PUBLICATION_SIZE_V3_3 136

#define UC_PUBLICATION_SIZE_V3_4 152

#define UC_ADMISSION_SIZE_V3_0 48

#define UC_STATUS_SIZE_V3_0 72

#define UC_STATUS_SIZE_V3_4 104

#define UC_WALKER_SIZE_V3_0 176

#define UC_LIFT_STATE_SIZE_V3_0 80

#define UC_APERTURE_SIZE_V3_0 48

#define UC_SCHEDULE_SIZE_V3_0 72

#define UC_SEND_SAMPLE_SIZE_V3_0 32

#define UC_GRANT_COMMAND_SIZE_V3_0 48

#define UC_GRANT_ADMISSION_SIZE_V3_0 56

#define UC_GRANT_VIEW_SIZE_V3_0 136

#define UC_SEAT_SPEC_SIZE_V3_0 32

/*
 WP-F9 §7.1: a plain input array element, fixed for the major.
 */
#define UC_SHIP_RESOURCE_SIZE_V3_0 24

/*
 WP-F9 §7.2: an output record under the extension rule.
 */
#define UC_CONTENT_ITEM_SIZE_V3_0 120

/*
 UC_CAP_SKY: an input record and two output records under the extension rule.
 */
#define UC_SKY_BODY_SIZE_V3_0 48

#define UC_SUN_SIZE_V3_0 24

#define UC_LOCAL_SUN_SIZE_V3_0 40

#define UC_FRAME_SIZE_V3_0 104

#define UC_ENTITY_VIEW_SIZE_V3_0 192

#define UC_RECEIPT_SIZE_V3_0 56

#define UC_EVENT_SIZE_V3_0 64

#define UC_TOMBSTONE_SIZE_V3_0 32

#define UC_MOTION_SIZE_V3_0 96

#define UC_ACTUATION_SIZE_V3_0 88

#define UC_QUANTUM_SIZE_V3_0 104

/*
 Frozen for v3 (embedded in UcPublication and the API table): their only size.
 */
#define UC_CURSOR_SIZE_V3_0 32

#define UC_CONFIG_SIZE_V3_0 128

/*
 The checkpoint byte ceiling under the session limits (WP-F1 §3); uc_restore refuses a longer one before decoding.
 */
#define UC_CHECKPOINT_MAX_BYTES 405289256

/*
 `UcLocalSun.day`: the sun rises and sets at the place; it never rises; it never sets.
 */
#define UC_SUN_RISES 0

#define UC_SUN_NEVER_RISES 1

#define UC_SUN_NEVER_SETS 2

/*
 `UcLocalSun.hour_ms` where there is no hour: on a pole, on a body that does not turn, under a star over a pole.
 */
#define UC_NO_HOUR UINT32_MAX

/*
 UC_CAP_PLANET: the phases of a bake (`UcPlanetStatus.phase`; WP-W9 §5.2): the bodies' ground maps one after
 another, then each body's six orbit maps, then ready.
 */
#define UC_PLANET_PHASE_MAPS 0

#define UC_PLANET_PHASE_ORBIT 1

#define UC_PLANET_PHASE_READY 2

/*
 UC_CAP_PLANET: the free return code 12 (`docs/pu/allocations.md` §2): a cancelled bake's answer in
 `UcPlanetStatus.result` after `planet_cancel`. The receipt code `UC_CANCELLED`'s 12 is another space.
 */
#define UC_PLANET_CANCELLED 12

/*
 UC_CAP_PLANET: bodies per handle; `UcPlanetStatus.map_digests` has this many slots.
 */
#define UC_PLANET_BODIES_MAX 8

/*
 UC_CAP_PLANET: a tile's row width and post count (uc-planet's `TILE_SIDE`; asserted in lib.rs), row-major with a
 one-post border whose four corners stay zero.
 */
#define UC_PLANET_TILE_SIDE 67

#define UC_PLANET_TILE_POSTS 4489

/*
 UC_CAP_PLANET: an orbit map's finest level (`planet_map`): 11 is 2,048² a face; the bake paints level 10, or
 k - 6 on a smaller body.
 */
#define UC_PLANET_MAP_LEVEL_MAX 11

/*
 UC_CAP_PLANET: a production body's radius bounds and relief ceiling (uc-planet's `Planet::new` refuses outside
 them). With the corpus flag the radius may go down to `UC_PLANET_TEST_RADIUS_MIN_M` (test bodies).
 */
#define UC_PLANET_RADIUS_MIN_M 100000

#define UC_PLANET_RADIUS_MAX_M 1300000

#define UC_PLANET_TEST_RADIUS_MIN_M 1000

#define UC_PLANET_RELIEF_MAX_Q16 65536

/*
 UC_CAP_PLANET: the bake's worker count per handle.
 */
#define UC_PLANET_THREADS_MAX 128

/*
 UC_CAP_PLANET: the star's latitude for the paint rule, in radians scaled by 2^22; the bound is π/2.
 */
#define UC_PLANET_SUN_LAT_MAX_Q22 6587193

/*
 UC_CAP_PLANET: published sizes under the extension rule (`UcPlanetBody`, `UcPlanetPost` and `UcPlanetTexel` are
 plain array elements, fixed for the major).
 */
#define UC_PLANET_CONFIG_SIZE_V3_0 72

#define UC_PLANET_BODY_SIZE_V3_0 24

#define UC_PLANET_STATUS_SIZE_V3_0 320

#define UC_PLANET_BODY_INFO_SIZE_V3_0 40

#define UC_PLANET_BODY_INFO_SIZE_V3_1 72

#define UC_PLANET_TILE_SIZE_V3_0 144

/*
 One planet handle, opaque: the value of a `UcPlanet*` is a number the library hands out once and never again,
 not an address. Nothing dereferences it, so a closed handle is refused, never followed.
 */
typedef struct UcPlanet UcPlanet;

/*
 Opaque. The caller detaches all users before destroy.
 */
typedef struct UcSession UcSession;

/*
 Local session identity. Copy the bootstrap table's toy_config before changing mode or seed. Frozen for v3.
 */
typedef struct UcConfig {
  uint32_t size;
  uint32_t version;
  uint32_t mode;
  uint32_t rules_version;
  uint8_t rules_digest[32];
  uint8_t pack_digest[32];
  uint8_t seed[32];
  /*
   Process registrar token and persistent actor. Both zero select the isolated N1 fixture.
   */
  uint64_t registrar;
  uint64_t actor;
} UcConfig;

/*
 Header for one fixed-stride command. Size covers the entire UcCommand. Entity is the command's lane: its subject,
 a create's requested id, or zero for a minted create.
 */
typedef struct UcCommandHeader {
  uint32_t size;
  uint32_t version;
  uint32_t kind;
  uint32_t frame;
  uint64_t entity;
  uint64_t generation;
  uint64_t frame_epoch;
  uint64_t authority_epoch;
  uint64_t source_seq;
  uint64_t request_id;
  uint64_t target_tick;
  uint64_t sample_ns;
} UcCommandHeader;

/*
 UC_THRUST: one velocity increment in mm/s, in the subject's frame (a test and corpus input; F4 flies by demand).
 */
typedef struct UcThrust {
  int64_t delta_v_mm_s[3];
} UcThrust;

/*
 UC_CREATE: a ship's content is its zero-based vehicle ordinal; a body's is zero. Orientation `(x, y, z, w)`: all
 zeros is the identity, anything else is normalised (UC_CAP_FLIGHT; an older library refuses a non-zero one).
 */
typedef struct UcCreate {
  uint32_t kind;
  uint32_t frame;
  uint32_t content;
  uint32_t reserved;
  int64_t pos_mm[3];
  int64_t vel_mm_s[3];
  int32_t orientation[4];
} UcCreate;

/*
 UC_REFRAME: the frame to move into.
 */
typedef struct UcReframe {
  uint32_t frame;
  uint32_t reserved;
} UcReframe;

/*
 UC_CLAIM, UC_RELEASE: the ship whose test seat is claimed or released, and its generation.
 */
typedef struct UcSeatTarget {
  uint64_t ship;
  uint64_t ship_generation;
} UcSeatTarget;

/*
 UC_PILOT: the registrar's post-transition state of the ship's FlightControl (actor zero when vacant). Applied only
 when its epoch advances the ship's; the header's entity and generation name the ship incarnation.
 */
typedef struct UcPilot {
  uint64_t actor;
  uint64_t flight_epoch;
} UcPilot;

/*
 UC_DEMAND: ppm of each axis limit (precision mode: v-units, 1/60 µm/s), angular ppm, the mode and the hold. Applied
 only when (pilot, flight_epoch) is the ship's occupied pilot; the header names the ship incarnation.
 */
typedef struct UcDemand {
  uint64_t pilot;
  uint64_t flight_epoch;
  int64_t linear[3];
  int32_t angular[3];
  uint32_t mode;
  uint32_t hold_ticks;
  uint32_t reserved;
} UcDemand;

/*
 UC_QUANTUM: the pilot and epoch (the ship's occupied pilot), the action (UC_QT_*) and, for UC_QT_TARGET only, the
 destination's ordinal in the world section. Every other payload byte, and the header's frame and frame_epoch, zero.
 */
typedef struct UcQuantumOrder {
  uint64_t pilot;
  uint64_t flight_epoch;
  uint32_t action;
  uint32_t destination;
} UcQuantumOrder;

/*
 UC_WALK (F8, WP-F8 §7.2): the walker's input, held for hold_ticks (1 to 60), and its action. Fenced by the header's
 frame and frame_epoch (its membership) and pose_epoch (at least 1). move_ppm: forward, right, each within ±10⁶;
 facing µdeg below 360,000,000; gait 0 to 5; crouch 0 or 1; action 0 none, 1 MountLadder (F8 Part B: DENIED), 2 Place
 (action_ref the target frame, place_mm the feet there); every other byte zero.
 */
typedef struct UcWalk {
  uint64_t pose_epoch;
  int32_t move_ppm[2];
  uint32_t facing;
  uint32_t gait;
  uint32_t jump_seq;
  uint32_t crouch;
  uint32_t hold_ticks;
  uint32_t action;
  uint32_t action_ref;
  uint32_t action_end;
  int64_t place_mm[3];
} UcWalk;

/*
 UC_DOOR_ORDER (F8, WP-F8 §7.3): the acting actor (non-zero; a bound session's own), the aperture ordinal, the action
 (UC_DOOR_*) and access (reserved, zero).
 */
typedef struct UcDoorOrder {
  uint64_t actor;
  uint32_t aperture;
  uint32_t action;
  uint32_t access;
  uint32_t reserved;
} UcDoorOrder;

/*
 UC_LIFT_CALL (F8, WP-F8 §7.3): the acting actor, the lift and stop ordinals, the action (UC_LIFT_CALL_STOP or
 UC_LIFT_CLOSE) and the call source + 1 (0 a bare call; zero with UC_LIFT_CLOSE).
 */
typedef struct UcLiftCall {
  uint64_t actor;
  uint32_t lift;
  uint32_t stop;
  uint32_t action;
  uint32_t source;
} UcLiftCall;

/*
 The 96-byte command payload. Every byte a kind does not use must be zero.
 */
typedef union UcPayload {
  struct UcThrust thrust;
  struct UcCreate create;
  struct UcReframe reframe;
  struct UcSeatTarget seat;
  struct UcPilot pilot;
  struct UcDemand demand;
  struct UcQuantumOrder quantum;
  struct UcWalk walk;
  struct UcDoorOrder door;
  struct UcLiftCall lift;
  uint64_t raw[12];
} UcPayload;

/*
 Fixed-stride tagged command.
 */
typedef struct UcCommand {
  struct UcCommandHeader header;
  union UcPayload payload;
} UcCommand;

/*
 Immediate receipt, stamped at the last sealed tick and at admission on the session clock.
 */
typedef struct UcAdmission {
  uint32_t size;
  uint32_t version;
  uint32_t code;
  uint32_t reserved;
  uint64_t entity;
  uint64_t request_id;
  uint64_t tick;
  uint64_t admitted_ns;
} UcAdmission;

/*
 Pass an initial zero token for the latest baseline. Otherwise pass back the successful publication cursor. Frozen
 for v3 (embedded in UcPublication).
 */
typedef struct UcCursor {
  uint32_t size;
  uint32_t version;
  uint64_t epoch;
  uint64_t revision;
  uint64_t serial;
} UcCursor;

/*
 A frame: the root (self-parented), a content frame, or a ship's frame (its translation and orientation are its
 ship's). Translation in the parent: floor millimetres plus sixtieths. Orientation `(x, y, z, w)` scaled by 2^30.
 */
typedef struct UcFrame {
  uint32_t size;
  uint32_t version;
  uint32_t frame;
  uint32_t parent;
  uint32_t kind;
  uint32_t reserved;
  uint64_t owner;
  uint64_t epoch;
  int64_t pos_mm[3];
  int64_t sub_mm[3];
  int32_t orientation[4];
} UcFrame;

/*
 One entity in its frame. Position = pos_mm + sub_mm / 60 (floor; UcMotion has the exact remainder); vel_mm_s is
 rounded half away. Orientation `(x, y, z, w)` scaled by 2^30; angular velocity µdeg/s about body X, Y, Z, rounded
 half away (UC_CAP_FLIGHT). A vacant test seat has a zero holder.
 */
typedef struct UcEntityView {
  uint32_t size;
  uint32_t version;
  uint32_t kind;
  uint32_t frame;
  uint64_t entity;
  uint64_t generation;
  uint64_t membership_epoch;
  uint64_t authority_epoch;
  uint32_t content;
  uint32_t reserved;
  int64_t pos_mm[3];
  int64_t sub_mm[3];
  int64_t vel_mm_s[3];
  int32_t orientation[4];
  int64_t angular_velocity[3];
  uint64_t seat_holder;
  uint64_t seat_holder_generation;
  uint64_t sample_tick;
} UcEntityView;

/*
 Terminal result for (lane, request_id) at its tick. A create's result is its id and generation its generation.
 */
typedef struct UcReceipt {
  uint32_t size;
  uint32_t version;
  uint32_t code;
  uint32_t reserved;
  uint64_t lane;
  uint64_t request_id;
  uint64_t tick;
  uint64_t generation;
  uint64_t result;
} UcReceipt;

/*
 Transition identified by publication epoch/revision and (emitter entity, generation, authority_epoch, tick, seq).
 */
typedef struct UcEvent {
  uint32_t size;
  uint32_t version;
  uint32_t code;
  uint32_t seq;
  uint64_t entity;
  uint64_t generation;
  uint64_t authority_epoch;
  uint64_t tick;
  uint64_t actor;
  uint64_t request_id;
} UcEvent;

/*
 An entity destroyed in the publication's tick, with its last generation (UC_CAP_TOMBSTONES).
 */
typedef struct UcTombstone {
  uint32_t size;
  uint32_t version;
  uint64_t entity;
  uint64_t generation;
  uint64_t tick;
} UcTombstone;

/*
 An entity's exact motion (UC_CAP_FLIGHT, v3.2): exact position = pos_mm × 3,600,000 + s_um3600 in s-units
 (1/3,600 µm), velocity in v-units (1/60 µm/s), body angular velocity in w-units (1/60 µdeg/s). Entity id order.
 */
typedef struct UcMotion {
  uint32_t size;
  uint32_t version;
  uint64_t entity;
  uint64_t generation;
  int64_t s_um3600[3];
  int64_t vel_v[3];
  int64_t ang_w[3];
} UcMotion;

/*
 A ship's actuation summary for the tick (UC_CAP_FLIGHT, v3.2): signed ppm demanded and applied on linear X, Y, Z
 then angular X, Y, Z, and the canonical pilot (zero when vacant). Entity id order.
 */
typedef struct UcActuation {
  uint32_t size;
  uint32_t version;
  uint64_t entity;
  uint64_t generation;
  uint32_t mode;
  uint32_t reserved;
  int32_t demanded[6];
  int32_t applied[6];
  uint64_t pilot;
} UcActuation;

/*
 A ship's quantum drive (UC_CAP_QUANTUM, v3.3; WP-F6 §8.1), a function of its stored state. In Transit: state 3, the phase
 of the tick just moved (stage one 1, stage two 2, cruise 3, braking 4), the leg's destination + 1, flags bit 5 when
 cut, the route frame, the departure and predicted arrival ticks, the distance travelled and the route length (mm,
 floor) and the last tick's speed (mm/s, half away). Outside Transit: the target (destination + 1), the spool, the
 cooldown's end and, from the last calibration sample, flags bit 0 calibrated, 1 within the process angle, 2 within
 the warning angle, 3 the delay elapsed, 4 inside an obstruction sphere, 6 the sample unavailable, and the
 calibration in ppm of its requirement. Entity id order; ships only.
 */
typedef struct UcQuantum {
  uint32_t size;
  uint32_t version;
  uint64_t entity;
  uint64_t generation;
  uint32_t state;
  uint32_t phase;
  uint32_t destination;
  uint32_t flags;
  uint32_t spool;
  uint32_t spool_ticks;
  uint32_t calibration_ppm;
  uint32_t route_frame;
  uint64_t departure_tick;
  uint64_t arrival_tick;
  uint64_t cooldown_end;
  int64_t travelled_mm;
  int64_t length_mm;
  int64_t speed_mm_s;
} UcQuantum;

/*
 A walker (UC_CAP_WALK, v3.4; WP-F8 §7.4), entity id order: its mode (0 Walking), stance (0 Stand, 1 Crouch), facing
 (µdeg), grounded flag, pose epoch, discontinuity, transition sequence and last consumed jump sequence. Bytes 68–175
 are reserved for F8 Part B and zero unless UC_CAP_WALK_GRANTS is advertised.
 */
typedef struct UcWalker {
  uint32_t size;
  uint32_t version;
  uint64_t entity;
  uint64_t generation;
  uint32_t mode;
  uint32_t stance;
  uint32_t facing;
  uint32_t grounded;
  uint64_t pose_epoch;
  uint64_t discontinuity;
  uint64_t transition_seq;
  uint32_t jump_seq;
  uint32_t reserved[27];
} UcWalker;

/*
 A lift (UC_CAP_WALK, v3.4; WP-F8 §7.4), ship then lift order: phase (0 Idle, 1 Closing, 2 Waiting, 3 Moving,
 4 Opening, 5 Open), the stop it is at, its destination, the stop + 1 whose gateway retry is spent, the phase's
 duration and start, the carriage's offset from the rest stop and its last displacement (s-units, v-units; the ship's
 frame) and the queued stops + 1 in insertion order.
 */
typedef struct UcLiftState {
  uint32_t size;
  uint32_t version;
  uint64_t ship;
  uint64_t generation;
  uint32_t lift;
  uint32_t phase;
  uint32_t at;
  uint32_t dest;
  uint32_t retry_stop;
  uint32_t duration;
  uint64_t start;
  int64_t offset;
  int64_t vel;
  uint8_t queue[5];
  uint8_t reserved[3];
} UcLiftState;

/*
 An aperture row that differs from its initial row (UC_CAP_WALK, v3.4; WP-F8 §7.4), ship then aperture order: the
 collision the row gives at the published tick, its target, lock, deferral, sensor mark, settling, whether a lift binds
 it, its playback credit and the tick its stroke began.
 */
typedef struct UcAperture {
  uint32_t size;
  uint32_t version;
  uint64_t ship;
  uint64_t generation;
  uint32_t aperture;
  uint8_t collision_open;
  uint8_t reserved;
  uint8_t target_open;
  uint8_t locked;
  uint8_t deferred;
  uint8_t by_sensor;
  uint8_t settled;
  uint8_t lift_bound;
  uint32_t credit;
  uint64_t since;
} UcAperture;

/*
 Caller-owned output arrays. Capacities are elements; strides are bytes, multiples of 8, at least each element's
 v3.0 size. Null with zero capacity is a size query. The tombstone triple is v3.1; the motion and actuation triples
 are v3.2 and covered together; the quantum triple is v3.3.
 */
typedef struct UcBuffers {
  uint32_t size;
  uint32_t version;
  struct UcFrame *frames;
  struct UcEntityView *entities;
  struct UcReceipt *receipts;
  struct UcEvent *events;
  uint32_t frame_capacity;
  uint32_t entity_capacity;
  uint32_t receipt_capacity;
  uint32_t event_capacity;
  uint32_t frame_stride;
  uint32_t entity_stride;
  uint32_t receipt_stride;
  uint32_t event_stride;
  struct UcTombstone *tombstones;
  uint32_t tombstone_capacity;
  uint32_t tombstone_stride;
  struct UcMotion *motions;
  uint32_t motion_capacity;
  uint32_t motion_stride;
  struct UcActuation *actuations;
  uint32_t actuation_capacity;
  uint32_t actuation_stride;
  struct UcQuantum *quantums;
  uint32_t quantum_capacity;
  uint32_t quantum_stride;
  /*
   v3.4 (UC_CAP_WALK): the walker, lift and aperture arrays, covered together.
   */
  struct UcWalker *walkers;
  uint32_t walker_capacity;
  uint32_t walker_stride;
  struct UcLiftState *lifts;
  uint32_t lift_capacity;
  uint32_t lift_stride;
  struct UcAperture *apertures;
  uint32_t aperture_capacity;
  uint32_t aperture_stride;
} UcBuffers;

/*
 Full state at tick. Counts are required element counts on UC_TOO_SMALL. Only consume cursor on UC_OK or UC_RESYNC.
 Set size to a published size before the call. tombstone_count is v3.1; motion_count and actuation_count v3.2;
 quantum_count v3.3.
 */
typedef struct UcPublication {
  uint32_t size;
  uint32_t version;
  struct UcCursor cursor;
  uint64_t tick;
  uint64_t published_ns;
  uint64_t event_watermark;
  uint8_t state_hash[32];
  uint32_t frame_count;
  uint32_t entity_count;
  uint32_t receipt_count;
  uint32_t event_count;
  uint32_t tombstone_count;
  uint32_t reserved;
  uint32_t motion_count;
  uint32_t actuation_count;
  uint32_t quantum_count;
  uint32_t reserved2;
  /*
   v3.4 (UC_CAP_WALK).
   */
  uint32_t walker_count;
  uint32_t lift_count;
  uint32_t aperture_count;
  uint32_t reserved3;
} UcPublication;

/*
 Current local state. Age, send, admission, and publication timestamps use monotonic nanoseconds since session creation.
 */
typedef struct UcStatus {
  uint32_t size;
  uint32_t version;
  uint32_t mode;
  uint32_t stopped;
  uint32_t terminal_error;
  uint32_t pending;
  uint32_t connection;
  uint32_t lease;
  uint64_t tick;
  uint64_t now_ns;
  uint64_t publication_age_ns;
  uint64_t dropped_sends;
  uint64_t last_tick_lateness_ns;
  /*
   v3.4 (UC_CAP_WALK): host diagnostics in walker-ticks, zero at creation and after every successful uc_restore,
   never state: moves a link refused, ticks with an overlap, ticks blocked; registrar_skips is F8 Part B's (zero).
   */
  uint64_t walk_carry_refusals;
  uint64_t walk_overlaps;
  uint64_t walk_blocked;
  uint64_t registrar_skips;
} UcStatus;

/*
 One dequeued loopback message. Byte count includes the publication header and all rows.
 */
typedef struct UcSendSample {
  uint32_t size;
  uint32_t version;
  uint32_t bytes;
  uint32_t reserved;
  uint64_t tick;
  uint64_t sent_ns;
} UcSendSample;

/*
 One corpus command: submitted after tick admit_after is sealed (WP-F1 §5).
 */
typedef struct UcCorpusCommand {
  uint64_t admit_after;
  struct UcCommand command;
} UcCorpusCommand;

/*
 Canonical per-tick results for cross-run comparison. The admission hash covers every admission submitted before the
 tick; the receipt hash every terminal receipt in publication order.
 */
typedef struct UcCorpusTick {
  uint32_t size;
  uint32_t version;
  uint64_t tick;
  uint8_t state_hash[32];
  uint8_t receipt_hash[32];
  uint8_t admission_hash[32];
} UcCorpusTick;

/*
 Pack-supplied seat mapping, copied at registrar creation or added later with uc_registrar_seats. Pilot is zero or one.
 */
typedef struct UcSeatSpec {
  uint32_t size;
  uint32_t version;
  uint64_t seat;
  uint64_t ship;
  uint32_t pilot;
  uint32_t reserved;
} UcSeatSpec;

/*
 Actor is bound by Config. Epoch compares against the selected resource (pose for UC_POSE).
 */
typedef struct UcGrantCommand {
  uint32_t size;
  uint32_t version;
  uint32_t operation;
  uint32_t kind;
  uint64_t resource;
  uint64_t request_id;
  uint64_t epoch;
  int64_t value;
} UcGrantCommand;

/*
 Immutable first admission, also returned on exact retry. All ticks use the registrar clock.
 */
typedef struct UcGrantAdmission {
  uint32_t size;
  uint32_t version;
  uint32_t code;
  uint32_t reserved;
  uint64_t actor;
  uint64_t request_id;
  uint64_t tick;
  uint64_t epoch;
  uint64_t due_tick;
} UcGrantAdmission;

/*
 One coherent registrar baseline for a resource and actor, plus the requested terminal receipt.
 Zero terminal means no decision yet. The receipt's effective tick and epoch survive later handoffs.
 */
typedef struct UcGrantView {
  uint32_t size;
  uint32_t version;
  uint32_t movement;
  uint32_t terminal;
  uint64_t tick;
  uint64_t holder;
  uint64_t epoch;
  uint64_t expires;
  int64_t value;
  uint64_t seat;
  uint64_t frame;
  uint64_t pose_epoch;
  int64_t x_mm;
  uint64_t effective_tick;
  uint64_t terminal_epoch;
  /*
   Secondary fence carried by a granted pilot-seat claim, zero otherwise.
   */
  uint64_t flight_ship;
  uint64_t flight_epoch;
  uint64_t actor;
  uint64_t request_id;
} UcGrantView;

/*
 The live scheduler's own timeline. next_deadline_ns is when next_tick is scheduled to be sealed. Admission is LATE only
 once a target is actually sealed (a delayed scheduler can still admit next_tick after its deadline).
 Tick T is scheduled at origin_ns + (T - origin_tick) * interval_ns, for T from origin_tick until the next debt reset.
 Offline sessions report zero deadlines and origin. Times are session-clock nanoseconds.
 */
typedef struct UcSchedule {
  uint32_t size;
  uint32_t version;
  uint64_t sealed_tick;
  uint64_t next_tick;
  uint64_t next_deadline_ns;
  uint64_t origin_tick;
  uint64_t origin_ns;
  uint64_t interval_ns;
  uint64_t debt_resets;
  uint64_t now_ns;
} UcSchedule;

/*
 One row of a ship incarnation's registration (WP-F9 §7.1, UC_CAP_INCARNATION), a plain input array element fixed
 for the major: size exactly UC_SHIP_RESOURCE_SIZE_V3_0, version 3, kind UC_SHIP_SEAT, UC_SHIP_DOOR or UC_SHIP_LIFT,
 index below 2^24 (a seat's pose index in its vehicle's complete pose array; a door's or lift's ordinal on the
 prepared actor), pilot 0 or 1 (seats only), reserved zero. The row's id is (handle << 24) | index. Aligned to 8
 bytes like every record (its fields alone would align it to 4).
 */
typedef struct UCSIM_ALIGNED(8) UcShipResource {
  uint32_t size;
  uint32_t version;
  uint32_t kind;
  uint32_t index;
  uint32_t pilot;
  uint32_t reserved;
} UcShipResource;

/*
 A signed 128-bit integer as two little-endian words (WP-F9 §7.2): value = hi × 2^64 + lo.
 */
typedef struct UcI128 {
  uint64_t lo;
  int64_t hi;
} UcI128;

/*
 One content item (WP-F9 §7.2, UC_CAP_CONTENT), an output record under the extension rule. kind and index name it;
 frame: an environment's binding content frame (0: no frame binds it), a destination's, body's or pad's frame, a
 frame's own id; owner: a seat's vehicle ordinal, a pad's environment ordinal, a frame's parent; flags:
 UC_CONTENT_*; local: a seat's index in its vehicle's complete pose array; resource: a pad's content resource id;
 value_mm: a body's reference radius and atmosphere height (floor mm); translation: an i128 per axis in s-units as
 (lo, hi) words (a frame's exact translation in its parent; a pad's position); orientation: a frame's static
 orientation at 2^30 (a spinning frame's at tick 0; a pad's in its frame). Every field is copied or exactly derived
 from the session's content.
 */
typedef struct UcContentItem {
  uint32_t size;
  uint32_t version;
  uint32_t kind;
  uint32_t index;
  uint32_t frame;
  uint32_t owner;
  uint32_t flags;
  uint32_t local;
  uint64_t resource;
  int64_t value_mm[2];
  struct UcI128 translation[3];
  int32_t orientation[4];
} UcContentItem;

/*
 A body as its sky sees it (UC_CAP_SKY), an input record under the extension rule: the spin period in ms (0: it does not
 turn; else 1,000 to 2^53), the frame's orientation at tick 0 in the system frame, (x, y, z, w) at 2^30 (all zeros: the
 identity), and the direction to its star in the system frame, a unit vector at 2^30, constant: no body orbits. reserved
 is zero.
 */
typedef struct UcSkyBody {
  uint32_t size;
  uint32_t version;
  int64_t period_ms;
  int32_t orientation[4];
  int32_t star[3];
  uint32_t reserved;
} UcSkyBody;

/*
 The direction to the sun in the body frame, a unit vector at 2^30 (UC_CAP_SKY).
 */
typedef struct UcSun {
  uint32_t size;
  uint32_t version;
  int32_t direction[3];
  uint32_t reserved;
} UcSun;

/*
 The sun at a place (UC_CAP_SKY). day: UC_SUN_*. hour_ms: the local hour on a dial of 24 h a turn, in ms (43,200,000 is
 noon), or UC_NO_HOUR. sin_height: the sine of the sun's height at 2^30, negative below the horizon. sunrise_tick,
 sunset_tick: the first tick after the asked one where the sun is up again, and where it is down again; both 0 unless
 day is UC_SUN_RISES. Up means the middle of the disc on or over the level horizon, without refraction.
 */
typedef struct UcLocalSun {
  uint32_t size;
  uint32_t version;
  uint32_t day;
  uint32_t hour_ms;
  int32_t sin_height;
  uint32_t reserved;
  uint64_t sunrise_tick;
  uint64_t sunset_tick;
} UcLocalSun;

/*
 UC_CAP_PLANET: one body to bake, a plain input array element fixed for the major (as `UcShipResource` is):
 size exactly `UC_PLANET_BODY_SIZE_V3_0`, version 3. `id`: the body's own id, 0 to 255, unique in the array; the
 crate's node addresses carry it. `radius_m`: the reference sphere's radius. `sea_mm`: the sea level above it.
 `relief_q16`: the relief's share of the generator's full relief, 65,536 = 1. `reserved` zero.
 */
typedef struct UCSIM_ALIGNED(8) UcPlanetBody {
  uint32_t id;
  uint32_t radius_m;
  int32_t sea_mm;
  uint32_t relief_q16;
  uint32_t reserved;
} UcPlanetBody;

/*
 UC_CAP_PLANET: what to bake, an input record under the extension rule. `seed` feeds the generator. `bodies`:
 an aligned array of `body_count` (1 to `UC_PLANET_BODIES_MAX`) `UcPlanetBody` rows, each validated whole.
 `threads`: the bake's worker count, 1 to `UC_PLANET_THREADS_MAX`. `corpus` 1 bakes with the embedded sample
 pieces (tests; the pieces folder must then be null) and lets the radius go down to
 `UC_PLANET_TEST_RADIUS_MIN_M`. `sun_lat_q22`: the star's latitude for the paint rule. `pieces`: the piece
 library's folder as UTF-8, `pieces_len` bytes without a terminator, read before the call returns (a missing or
 wrong folder is UC_INVALID). `cache`: folder where each body's ground maps and six orbit maps are cached as
 verified files (null or `cache_len == 0`: nothing is read or written; a damaged, short, foreign, older, or
 key-mismatched file is logged, ignored and baked anew). `reserved` zero.
 */
typedef struct UcPlanetConfig {
  uint32_t size;
  uint32_t version;
  uint64_t seed;
  const struct UcPlanetBody *bodies;
  uint32_t body_count;
  uint32_t threads;
  uint32_t corpus;
  /*
   The star's latitude in radians scaled by 2^22, at most `UC_PLANET_SUN_LAT_MAX_Q22`.
   */
  int32_t sun_lat_q22;
  const uint8_t *pieces;
  uint32_t pieces_len;
  const uint8_t *cache;
  uint32_t cache_len;
  uint32_t reserved;
} UcPlanetConfig;

/*
 UC_CAP_PLANET: the bake's progress, an output record under the extension rule. Polled from any thread; no
 callback ever runs from the library. `phase`: `UC_PLANET_PHASE_*`. `body`: the index of the body the bake is
 working on, `body_count` when none is (ready, cancelled, failed). `done`: weighted steps finished across the
 configured bodies' ground maps and orbit maps; `total`: weighted steps in all (`done == total` once ready).
 `result`: UC_OK while the bake runs, the failure's code if a body could not be baked, `UC_PLANET_CANCELLED`
 once a `planet_cancel` has stopped the bake. `pieces_digest`: the piece library's; `map_digests`: each body's
 ground maps, index order, zeros until baked; `generator_version`: the crate's generator (part of the cache key).
 */
typedef struct UCSIM_ALIGNED(8) UcPlanetStatus {
  uint32_t size;
  uint32_t version;
  uint32_t phase;
  uint32_t body;
  uint32_t done;
  uint32_t total;
  uint32_t result;
  uint32_t generator_version;
  uint8_t pieces_digest[32];
  /*
   One per configured body, index order; `UC_PLANET_BODIES_MAX` slots (asserted in lib.rs).
   */
  uint8_t map_digests[8][32];
} UcPlanetStatus;

/*
 UC_CAP_PLANET: one baked body, an output record under the extension rule. `id`: the body's own id. `k`: its
 lattice level (the finest posts). `levels`: the tile levels it serves, 0 to k - 6 inclusive (k - 5 of them).
 `radius_m`, `sea_mm`, `relief_q16`: the config's row. `reserved`, `reserved2` zero.
 v3.1 (`UC_PLANET_BODY_INFO_SIZE_V3_1`, 72 bytes) adds `orbit_key`: BLAKE3 identity digest over the body's cache
 key (generator and paint versions, seed, body parameters, painter sun, pieces digest) and colour palette.
 */
typedef struct UCSIM_ALIGNED(8) UcPlanetBodyInfo {
  uint32_t size;
  uint32_t version;
  uint32_t id;
  uint32_t k;
  uint32_t levels;
  uint32_t radius_m;
  int32_t sea_mm;
  uint32_t relief_q16;
  uint32_t reserved;
  uint32_t reserved2;
  uint8_t orbit_key[32];
} UcPlanetBodyInfo;

/*
 UC_CAP_PLANET: one tile of WP-W9 §5.1, an output record under the extension rule; the posts go to a separate
 array of `UC_PLANET_TILE_POSTS` `UcPlanetPost`. `body`, `face`, `level`, `i`, `j`: the node as passed.
 `center_mm`: the tile's frame origin in body axes, binary64. `axes`: that frame's X, Y and Z (Z radial) unit
 vectors, binary64. `height_range_mm`: the least and greatest radial height over the 65 by 65 interior posts.
 `skirt_mm`: the measured skirt depth. Heights are millimetres above the reference sphere; positions are
 millimetres in the tile's radial frame.
 */
typedef struct UcPlanetTile {
  uint32_t size;
  uint32_t version;
  uint32_t body;
  uint32_t face;
  uint32_t level;
  uint32_t i;
  uint32_t j;
  uint32_t reserved;
  double center_mm[3];
  double axes[3][3];
  int32_t height_range_mm[2];
  uint32_t skirt_mm;
  uint32_t reserved2;
} UcPlanetTile;

/*
 UC_CAP_PLANET: one tile post, a plain output array element fixed for the major. `position_mm`: in the tile's
 radial frame, binary32, centred at the middle post. `height_mm`: above the reference sphere. `record`: the
 painted surface shares — soil, scree, rock, sand, cover, litter, moisture, warmth, each 0..255 of the post (the
 four layers sum to 255). `rock_tint`: the landscape's warm tint in sRGB steps of the rock's red channel. All
 millimetres. `reserved[0]`: 0 for ground, 1 for sea ice, 2 for lasting snow.
 `reserved[1]`: 1 where the drawn bed was raised under a sea ice lead, otherwise 0.
 Row-major in the tile; the four border corners stay zero.
 */
typedef struct UCSIM_ALIGNED(8) UcPlanetPost {
  float position_mm[3];
  int32_t height_mm;
  uint8_t record[8];
  int8_t rock_tint;
  uint8_t reserved[7];
} UcPlanetPost;

/*
 UC_CAP_PLANET: one orbit map texel, a plain output array element fixed for the major, row-major over the face.
 `record`: the painted shares as in `UcPlanetPost`. `normal_q15`: the unit normal in body axes, 32,767 = 1.
 `height_mm`: above the reference sphere. `rock_tint`: as in `UcPlanetPost`.
 */
typedef struct UCSIM_ALIGNED(8) UcPlanetTexel {
  uint8_t record[8];
  int16_t normal_q15[3];
  int32_t height_mm;
  int8_t rock_tint;
  uint8_t reserved[3];
} UcPlanetTexel;

/*
 Negotiated bootstrap prefix followed by complete function pointer slots in declaration order.
 */
typedef struct UcApi {
  uint32_t size;
  uint32_t version;
  uint64_t capabilities;
  struct UcConfig toy_config;
  uint32_t (*create)(const struct UcConfig *config, struct UcSession **out);
  uint32_t (*connect)(struct UcSession *session, const struct UcConfig *config);
  uint32_t (*submit)(struct UcSession *session,
                     const struct UcCommand *commands,
                     uint32_t count,
                     struct UcAdmission *out);
  uint32_t (*read)(struct UcSession *session,
                   const struct UcCursor *since,
                   const struct UcBuffers *buffers,
                   struct UcPublication *out);
  uint32_t (*status)(struct UcSession *session, struct UcStatus *out);
  uint32_t (*stop)(struct UcSession *session);
  uint32_t (*destroy)(struct UcSession *session);
  uint32_t (*step)(struct UcSession *session, uint32_t ticks);
  uint32_t (*checkpoint)(struct UcSession *session,
                         uint8_t *bytes,
                         uint32_t capacity,
                         uint32_t *required);
  uint32_t (*restore)(struct UcSession *session, const uint8_t *bytes, uint32_t len);
  uint32_t (*diagnostics)(struct UcSession *session, struct UcSendSample *out);
  uint32_t (*run_corpus)(struct UcSession *session,
                         const struct UcCorpusCommand *commands,
                         uint32_t count,
                         uint32_t ticks,
                         struct UcCorpusTick *out,
                         uint32_t capacity);
  uint32_t (*registrar_create)(uint32_t delay_ticks,
                               const struct UcSeatSpec *seats,
                               uint32_t count,
                               uint64_t *out);
  uint32_t (*registrar_destroy)(uint64_t token);
  uint32_t (*grant_submit)(struct UcSession *session,
                           const struct UcGrantCommand *command,
                           struct UcGrantAdmission *out);
  uint32_t (*grant_read)(struct UcSession *session,
                         uint32_t kind,
                         uint64_t resource,
                         uint64_t actor,
                         uint64_t request_id,
                         struct UcGrantView *out);
  uint32_t (*create_with_pack)(const struct UcConfig *config,
                               const uint8_t *bytes,
                               uint32_t len,
                               struct UcSession **out);
  uint32_t (*schedule)(struct UcSession *session, struct UcSchedule *out);
  uint32_t (*registrar_seats)(uint64_t token, const struct UcSeatSpec *seats, uint32_t count);
  uint32_t (*lane_receipt)(struct UcSession *session, uint64_t lane, struct UcReceipt *out);
  uint32_t (*create_strict_with_pack)(const struct UcConfig *config,
                                      const uint8_t *bytes,
                                      uint32_t len,
                                      struct UcSession **out);
  uint32_t (*registrar_register)(struct UcSession *session,
                                 uint64_t ship,
                                 uint64_t generation,
                                 const struct UcShipResource *rows,
                                 uint32_t count,
                                 uint64_t *handle);
  uint32_t (*registrar_retire)(struct UcSession *session, uint64_t ship, uint64_t generation);
  uint32_t (*admitted_counts)(struct UcSession *session, uint64_t *commands, uint64_t *grants);
  uint32_t (*content_count)(struct UcSession *session, uint32_t kind, uint32_t *out);
  uint32_t (*content_item)(struct UcSession *session,
                           uint32_t kind,
                           uint32_t index,
                           struct UcContentItem *out);
  uint32_t (*content_id)(struct UcSession *session,
                         uint32_t kind,
                         uint32_t index,
                         uint8_t *bytes,
                         uint32_t capacity,
                         uint32_t *required);
  uint32_t (*create_at)(const struct UcConfig *config,
                        const uint8_t *bytes,
                        uint32_t len,
                        uint32_t strict,
                        uint64_t start_tick,
                        struct UcSession **out);
  uint32_t (*sun)(const struct UcSkyBody *body, uint64_t tick, struct UcSun *out);
  uint32_t (*local_sun)(const struct UcSkyBody *body,
                        const int32_t *up,
                        uint64_t tick,
                        struct UcLocalSun *out);
  uint32_t (*planet_open)(const struct UcPlanetConfig *config, struct UcPlanet **out);
  uint32_t (*planet_status)(struct UcPlanet *planet, struct UcPlanetStatus *out);
  uint32_t (*planet_cancel)(struct UcPlanet *planet);
  uint32_t (*planet_close)(struct UcPlanet *planet);
  uint32_t (*planet_body)(struct UcPlanet *planet, uint32_t body, struct UcPlanetBodyInfo *out);
  uint32_t (*planet_tile)(struct UcPlanet *planet,
                          uint32_t body,
                          uint32_t face,
                          uint32_t level,
                          uint32_t i,
                          uint32_t j,
                          struct UcPlanetTile *tile,
                          struct UcPlanetPost *posts);
  uint32_t (*planet_bound)(struct UcPlanet *planet,
                           uint32_t body,
                           uint32_t face,
                           uint32_t level,
                           uint32_t i,
                           uint32_t j,
                           int32_t *out);
  uint32_t (*planet_height)(struct UcPlanet *planet,
                            uint32_t body,
                            const double *direction,
                            int32_t *out);
  uint32_t (*planet_map)(struct UcPlanet *planet,
                         uint32_t body,
                         uint32_t face,
                         uint32_t level,
                         struct UcPlanetTexel *texels,
                         uint32_t capacity,
                         uint32_t *required);
  uint32_t (*planet_render_height)(struct UcPlanet *planet,
                                   uint32_t body,
                                   const double *direction,
                                   int32_t *out);
} UcApi;

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/*
 Negotiate UC_ABI_VERSION. Supply space for at least 16 bytes of metadata. Only complete slots are copied.
 size reports bytes written. Inspect size before loading any optional slot.

 # Safety
 `out` must point to exclusive storage aligned for `UcApi` and writable for
 `table_size` bytes. Read only the initialized prefix reported in `size`.
 */
uint32_t uc_get_api(uint32_t major,
                    uint32_t table_size,
                    struct UcApi *out);

/*
 Create a local offline or independently scheduled live session. On failure the handle is null, except on
 UC_BAD_FP_MODE: that refusal writes nothing, and the output keeps the value it had.

 # Safety
 `config` must point to an aligned, initialized config and remain readable for the call.
 `out` must point to a separate, exclusively writable session pointer slot.
 */
uint32_t uc_create(const struct UcConfig *config,
                   struct UcSession **out);

/*
 Create a session using the supplied simulation content. The caller may release the input after return.

 # Safety
 The config and output follow uc_create's contract: on failure the handle is null, except on UC_BAD_FP_MODE, which
 writes nothing. The byte array must be readable for len bytes.
 */
uint32_t uc_create_with_pack(const struct UcConfig *config,
                             const uint8_t *bytes,
                             uint32_t len,
                             struct UcSession **out);

/*
 WP-F9 §7.1 (UC_CAP_INCARNATION): uc_create_with_pack's contract, plus mode UC_LIVE and a nonzero registrar and
 actor (else UC_INVALID, the handle null). The only way to open a strict attachment: its actor may not use UC_SEAT,
 UC_LIFT or UC_POSE, its ship resources are UC_SHIP_* under its own handles, and the attach first releases the actor's
 own legacy UC_SEAT and UC_LIFT leases. uc_create and uc_create_with_pack always attach legacy.

 # Safety
 As uc_create_with_pack.
 */
uint32_t uc_create_strict_with_pack(const struct UcConfig *config,
                                    const uint8_t *bytes,
                                    uint32_t len,
                                    struct UcSession **out);

/*
 UC_CAP_SKY: the three creates with a start label. The first publication is the state labelled `start_tick`, and the
 ticks go on from it, so the bodies' spin, and all that follows from it, stands where that tick has it; the creates
 without one start at 0. `len` 0 names a built-in content (uc_create), else `bytes` is the pack (uc_create_with_pack);
 `strict` is 0, or 1 for uc_create_strict_with_pack's attachment. UC_INVALID for another `strict` and for the last
 tick. A checkpoint carries its own tick: a restored session goes on there. A registrar's ticks do not move with it.

 # Safety
 As uc_create_with_pack.
 */
uint32_t uc_create_at(const struct UcConfig *config,
                      const uint8_t *bytes,
                      uint32_t len,
                      uint32_t strict,
                      uint64_t start_tick,
                      struct UcSession **out);

/*
 UC_CAP_SKY: the direction to the sun in the body frame for the state labelled `tick`, from the rules' own spin. Needs
 no session. UC_INVALID for a broken body (UcSkyBody).

 # Safety
 `body` must point to an aligned, initialized record, `out` to separate aligned storage for one UcSun whose size field
 is set, both for the call.
 */
uint32_t uc_sun(const struct UcSkyBody *body,
                uint64_t tick,
                struct UcSun *out);

/*
 UC_CAP_SKY: the local hour at a place on a body at `tick`, and the ticks of its next sunrise and sunset (UcLocalSun).
 `up` is the place's vertical: three i32, a unit vector in the body frame scaled by 2^30. Needs no session. Dearer than
 uc_sun (about a hundred of them): for a clock, not for every frame. UC_INVALID for a broken body or `up`, and in the
 last two days before the end of the tick counter.

 # Safety
 As uc_sun; `up` must be aligned and readable for three i32.
 */
uint32_t uc_local_sun(const struct UcSkyBody *body,
                      const int32_t *up,
                      uint64_t tick,
                      struct UcLocalSun *out);

/*
 WP-F9 §4.1, §7.1: register ship incarnation (ship, generation), live in this strict session, with exactly `rows`
 (0 to UC_SHIP_ROWS_MAX distinct (kind, index) pairs); atomic: on UC_OK the new handle is written, else nothing
 changes. UC_INVALID for a legacy session, a dead incarnation, a second registration or a broken row; UC_FULL at a
 registrar capacity; UC_UNSUPPORTED unbound; UC_BUSY retries.

 # Safety
 Use a live handle. For nonzero `count`, `rows` must be an aligned array of `count` initialized rows; `handle`
 exclusively writable storage for one u64 (null or misaligned: UC_INVALID, nothing changes).
 */
uint32_t uc_registrar_register(struct UcSession *session,
                               uint64_t ship,
                               uint64_t generation,
                               const struct UcShipResource *rows,
                               uint32_t count,
                               uint64_t *handle);

/*
 WP-F9 §4.4, §7.1: retire this session's handle for (ship, generation): none is a no-op (UC_OK); the incarnation
 still live in this session is UC_INVALID; else every lease held under it is released (a held seat stands its
 holder) and everything under the handle removed. Nonblocking: UC_BUSY changes nothing; retry.

 # Safety
 Use a live handle.
 */
uint32_t uc_registrar_retire(struct UcSession *session,
                             uint64_t ship,
                             uint64_t generation);

/*
 WP-F9 §5, §7.1: the caller commands this session's host admitted (UC_ACCEPTED), and the grant requests the registrar
 first admitted for this session's attachment (0 unbound; an exact retry is not counted), each counted at admission.
 Both written, or neither.

 # Safety
 Use a live handle; both outputs exclusively writable storage for one u64 (null or misaligned: UC_INVALID).
 */
uint32_t uc_admitted_counts(struct UcSession *session,
                            uint64_t *commands,
                            uint64_t *grants);

/*
 WP-F9 §7.2 (UC_CAP_CONTENT): the number of items of a content kind (UC_CONTENT_*). Pads: UC_UNSUPPORTED.

 # Safety
 Use a live handle; `out` aligned, exclusively writable storage for one u32.
 */
uint32_t uc_content_count(struct UcSession *session,
                          uint32_t kind,
                          uint32_t *out);

/*
 WP-F9 §7.2: one content item by the output-prefix rule; UC_INVALID out of range.

 # Safety
 Use a live handle; `out` an aligned UcContentItem whose size is set.
 */
uint32_t uc_content_item(struct UcSession *session,
                         uint32_t kind,
                         uint32_t index,
                         struct UcContentItem *out);

/*
 WP-F9 §7.2: a content item's id, UTF-8 without a terminator. `*required` is its length; UC_TOO_SMALL (writing only
 `*required`) when `capacity` is below it. A sizing call passes `bytes` null and `capacity` 0.

 # Safety
 Use a live handle; `required` aligned writable storage for one u32; for nonzero `capacity`, `bytes` exclusively
 writable for `capacity` bytes.
 */
uint32_t uc_content_id(struct UcSession *session,
                       uint32_t kind,
                       uint32_t index,
                       uint8_t *bytes,
                       uint32_t capacity,
                       uint32_t *required);

/*
 Remote admission is unsupported in this local implementation.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 The local implementation ignores `config`, which may be null.
 */
uint32_t uc_connect(struct UcSession *session, const struct UcConfig *config);

/*
 Admit at most UC_QUEUE_CAPACITY commands in array order. UC_BUSY admits nothing. On UC_OK inspect every admission. Sequence and request IDs must both increase per actor. Use status.now_ns for a live thrust sample or zero to stamp at admission.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 For nonzero `count`, `commands` must be an aligned array of `count` initialized
 commands, and `out` a separate, exclusively writable array of `count` admissions.
 Keep both arrays valid for the call and the commands unchanged.
 */
uint32_t uc_submit(struct UcSession *session,
                   const struct UcCommand *commands,
                   uint32_t count,
                   struct UcAdmission *out);

/*
 Read the oldest successor of the cursor or the latest full state on expiry. UC_NO_DATA means caught up. A zero token selects the latest baseline, including its transitions. Retry UC_BUSY.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 `since` and `buffers` must point to aligned, initialized records readable for the call.
 `out` must hold one writable publication header. Each nonempty output array must
 be aligned and writable for its declared capacity in elements. Keep all output
 storage exclusive, disjoint from the inputs and valid for the call.
 */
uint32_t uc_read(struct UcSession *session,
                 const struct UcCursor *since,
                 const struct UcBuffers *buffers,
                 struct UcPublication *out);

/*
 Read lifecycle and queue state, including terminal error after a panic. Retry UC_BUSY.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 `out` must point to aligned storage exclusively writable for one `UcStatus`.
 */
uint32_t uc_status(struct UcSession *session, struct UcStatus *out);

/*
 Read the scheduler's timeline: the sealed tick, the first admissible target tick and its deadline, and the
 tick-to-time mapping since the last discarded wall-clock debt. next_deadline_ns is the scheduled sealing time of
 next_tick. Admission returns UC_LATE when the target has actually been sealed, which is expected after that time
 but not guaranteed by it: near the deadline, target a later tick. Retry UC_BUSY.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 `out` must point to aligned storage exclusively writable for one `UcSchedule`.
 */
uint32_t uc_schedule(struct UcSession *session,
                     struct UcSchedule *out);

/*
 Stop scheduling and cancel queued requests in a final publication. Idempotent even under saturation or poison.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 */
uint32_t uc_stop(struct UcSession *session);

/*
 Detach callers before passing exclusive ownership. Stops, joins all workers, detaches the actor from its registrar, then
 releases the handle. Never reuse the pointer. `UC_POISONED`: the registrar was poisoned, so the detach ran no cleanup (the
 handle is released all the same).

 # Safety
 Pass a live handle returned by `uc_create` exactly once. All other calls using
 it must have returned. Prevent any new calls, including concurrent destruction.
 */
uint32_t uc_destroy(struct UcSession *session);

/*
 Advance an offline session by an exact number of fixed ticks.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 */
uint32_t uc_step(struct UcSession *session, uint32_t ticks);

/*
 Copy a versioned offline checkpoint including pending input and admission watermarks. Required is a byte count.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 `required` must be exclusively writable and aligned for one `u32`. For nonzero
 `capacity`, `bytes` must be a separate, exclusively writable buffer of that many bytes.
 */
uint32_t uc_checkpoint(struct UcSession *session,
                       uint8_t *bytes,
                       uint32_t capacity,
                       uint32_t *required);

/*
 Atomically install a validated offline checkpoint with matching identities and seed. Starts a new publication revision.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 For nonzero `len`, `bytes` must point to `len` initialized bytes that remain
 readable and unchanged for the call.
 */
uint32_t uc_restore(struct UcSession *session,
                    const uint8_t *bytes,
                    uint32_t len);

/*
 Pop the next timestamped local loopback send. UC_NO_DATA means the channel is empty.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 `out` must point to aligned storage exclusively writable for one `UcSendSample`.
 */
uint32_t uc_diagnostics(struct UcSession *session, struct UcSendSample *out);

/*
 Run a corpus log from an offline session through the live admission path (WP-F1 §5): each command is submitted
 after its admit_after tick is sealed; refused admissions are witnessed, not errors. admit_after must not decrease
 and lie within the run. Output requires one row per tick.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call.
 For nonzero `count`, `commands` must be aligned and readable for `count`
 initialized corpus commands throughout the call. For nonzero `capacity`, `out` must
 be a separate, aligned, exclusively writable array of `capacity` tick records.
 */
uint32_t uc_run_corpus(struct UcSession *session,
                       const struct UcCorpusCommand *commands,
                       uint32_t count,
                       uint32_t ticks,
                       struct UcCorpusTick *out,
                       uint32_t capacity);

/*
 The lane's latest terminal receipt (WP-F1 §3 recovery). UC_NO_DATA when the lane has none yet.

 # Safety
 Use a live handle from `uc_create`. No caller may destroy it during this call. `out` must point to aligned storage
 for one UcReceipt whose size field is set.
 */
uint32_t uc_lane_receipt(struct UcSession *session,
                         uint64_t lane,
                         struct UcReceipt *out);

/*
 Create a process registrar and copy its seat catalog. Delay is in ticks. Several registrars may
 live at once; each token names one.
 # Safety
 Supply count initialized seat records and a disjoint writable token.
 */
uint32_t uc_registrar_create(uint32_t delay_ticks,
                             const struct UcSeatSpec *seats,
                             uint32_t count,
                             uint64_t *out);

/*
 Add seat mappings to a live registrar (Phase 0: game instances register a ship's seats as it is
 placed). The same mapping again succeeds. A zero id or ship, or a different mapping for a known
 seat, returns UC_INVALID and adds none of the batch.
 # Safety
 Supply count initialized seat records.
 */
uint32_t uc_registrar_seats(uint64_t token, const struct UcSeatSpec *seats, uint32_t count);

/*
 Retire the registrar after all attached sessions are destroyed. UC_BUSY leaves it live.
 */
uint32_t uc_registrar_destroy(uint64_t token);

/*
 Submit or replay a grant admission. UC_BUSY and UC_FULL admit nothing.
 # Safety
 Pass a live attached session, initialized command and disjoint writable admission.
 */
uint32_t uc_grant_submit(struct UcSession *session,
                         const struct UcGrantCommand *command,
                         struct UcGrantAdmission *out);

/*
 Read one resource and actor atomically. Request zero queries state only. A nonzero
 request also retrieves its immutable terminal result once sealed.
 # Safety
 Pass a live attached session and writable view.
 */
uint32_t uc_grant_read(struct UcSession *session,
                       uint32_t kind,
                       uint64_t resource,
                       uint64_t actor,
                       uint64_t request_id,
                       struct UcGrantView *out);

/*
 UC_CAP_PLANET: open a handle that bakes the named bodies (or loads their verified maps and orbit maps from
 `cache`) on its own threads and answers queries from any thread. Validates the whole config, reads the piece
 library (a missing or wrong one is UC_INVALID) and returns at once; the bake's progress is in `planet_status`.
 The handle is a number that no other open of this process gets, before or after. On failure the handle is null,
 except on UC_BAD_FP_MODE, which writes nothing.

 # Safety
 `config` must point to an aligned, initialized record readable for the call. `out` must point to separate,
 exclusively writable handle storage.
 */
uint32_t uc_planet_open(const struct UcPlanetConfig *config,
                        struct UcPlanet **out);

/*
 UC_CAP_PLANET: the bake's progress (`UcPlanetStatus`). Polled from any thread; no callback ever runs from the
 library.

 # Safety
 `planet` is any value (ucsim.h); `out` is aligned storage for one `UcPlanetStatus` whose size is set.
 */
uint32_t uc_planet_status(struct UcPlanet *planet,
                          struct UcPlanetStatus *out);

/*
 UC_CAP_PLANET: stop the bake within the current step of the body or orbit face it is working on; what is
 already baked stays answerable. `planet_status` then reports `UC_PLANET_CANCELLED` whenever any body or face
 was left out. Once the last face of the last body is in, a cancel leaves the handle ready and only gives up
 an unfinished cache write (leaving no partial file).

 # Safety
 `planet` is any value (ucsim.h).
 */
uint32_t uc_planet_cancel(struct UcPlanet *planet);

/*
 UC_CAP_PLANET: close the handle: cancel the bake, join it (stopping within the current step), wait for the
 calls in flight, and free the planet. Every call with this handle that comes after the close has begun, a
 second close included, is UC_INVALID, from any thread, for the life of the process.

 # Safety
 `planet` is any value (ucsim.h).
 */
uint32_t uc_planet_close(struct UcPlanet *planet);

/*
 UC_CAP_PLANET: one baked body (`UcPlanetBodyInfo`): its lattice level k, the tile levels it serves and its
 config row. UC_INVALID for an index out of range; UC_NO_DATA until the body's maps are in.

 # Safety
 `planet` is any value (ucsim.h); `out` is aligned storage for one `UcPlanetBodyInfo` whose size is set.
 */
uint32_t uc_planet_body(struct UcPlanet *planet,
                        uint32_t body,
                        struct UcPlanetBodyInfo *out);

/*
 UC_CAP_PLANET: one tile of WP-W9 §5.1 into the caller's buffers: the `UcPlanetTile` record and
 `UC_PLANET_TILE_POSTS` `UcPlanetPost`, row-major, border corners zero. Any thread, as soon as the body's maps
 are in. The node's shape is validated first (UC_INVALID for a body index out of range, a face, a level above
 k - 6, or an index off the grid), then the body's readiness (UC_NO_DATA), and the bits are the crate's own tile
 and paint rule, bit for bit.

 # Safety
 `planet` is any value (ucsim.h). `tile` is aligned storage for one `UcPlanetTile` whose size is set; `posts`
 is aligned storage for `UC_PLANET_TILE_POSTS` posts. Both are exclusively writable for this call alone.
 */
uint32_t uc_planet_tile(struct UcPlanet *planet,
                        uint32_t body,
                        uint32_t face,
                        uint32_t level,
                        uint32_t i,
                        uint32_t j,
                        struct UcPlanetTile *tile,
                        struct UcPlanetPost *posts);

/*
 UC_CAP_PLANET: the least and greatest height over a node at any level up to k, two i32 in millimetres above the
 reference sphere. The node's shape first (UC_INVALID), then the body's readiness (UC_NO_DATA), then the level.

 # Safety
 `planet` is any value (ucsim.h); `out` is aligned, writable storage for two i32.
 */
uint32_t uc_planet_bound(struct UcPlanet *planet,
                         uint32_t body,
                         uint32_t face,
                         uint32_t level,
                         uint32_t i,
                         uint32_t j,
                         int32_t *out);

/*
 UC_CAP_PLANET: the ground's height in millimetres above the reference sphere under a direction in the body
 frame, at the body's finest detail — the camera's floor and the 1 cm gate. `direction` is a unit vector,
 binary64, its squared length within 2e-6 of 1. UC_INVALID for a bad index or vector; UC_NO_DATA until the body's
 maps are in.

 # Safety
 `planet` is any value (ucsim.h); `direction` is aligned and readable for three f64; `out` is aligned,
 writable storage for one i32.
 */
uint32_t uc_planet_height(struct UcPlanet *planet,
                          uint32_t body,
                          const double *direction,
                          int32_t *out);

/*
 UC_CAP_PLANET: the finest drawn ground height, in mm. Sea depths use this height at ice leads.

 # Safety
 Same arguments and storage requirements as `uc_planet_height`.
 */
uint32_t uc_planet_render_height(struct UcPlanet *planet,
                                 uint32_t body,
                                 const double *direction,
                                 int32_t *out);

/*
 UC_CAP_PLANET: one orbit map of a face and level (`UcPlanetTexel`, row-major). The bake paints every face at its
 own level (10, or k - 6 on a small body) and this serves that map, face by face as it goes in; another level up
 to `UC_PLANET_MAP_LEVEL_MAX` is computed on the calling thread and not stored. `*required` is the texel count;
 UC_TOO_SMALL (writing only it) when capacity is below it; a sizing call passes `texels` null and capacity 0.
 Nothing is written on a wrong body, face or level.

 # Safety
 `planet` is any value (ucsim.h). `required` is aligned, writable storage for one u32; for nonzero
 `capacity`, `texels` is aligned, exclusively writable storage for that many texels.
 */
uint32_t uc_planet_map(struct UcPlanet *planet,
                       uint32_t body,
                       uint32_t face,
                       uint32_t level,
                       struct UcPlanetTexel *texels,
                       uint32_t capacity,
                       uint32_t *required);

#ifdef __cplusplus
}  // extern "C"
#endif  // __cplusplus

#endif  /* UCSIM_H */

#ifndef UCSIM_LAYOUT_CHECKED
#define UCSIM_LAYOUT_CHECKED
#if defined(__cplusplus)
#define UCSIM_ASSERT static_assert
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define UCSIM_ASSERT _Static_assert
#endif
#if defined(__cplusplus)
#define UCSIM_ALIGNOF alignof
#else
#define UCSIM_ALIGNOF _Alignof
#endif
#ifdef UCSIM_ASSERT
UCSIM_ASSERT(sizeof(struct UcConfig) == 128, "UcConfig size");
UCSIM_ASSERT(sizeof(struct UcSeatSpec) == 32, "UcSeatSpec size");
UCSIM_ASSERT(sizeof(struct UcGrantCommand) == 48, "UcGrantCommand size");
UCSIM_ASSERT(sizeof(struct UcGrantAdmission) == 56, "UcGrantAdmission size");
UCSIM_ASSERT(sizeof(struct UcGrantView) == 136, "UcGrantView size");
UCSIM_ASSERT(sizeof(struct UcCommandHeader) == 80, "UcCommandHeader size");
UCSIM_ASSERT(sizeof(union UcPayload) == 96, "UcPayload size");
UCSIM_ASSERT(sizeof(struct UcCommand) == 176, "UcCommand size");
UCSIM_ASSERT(offsetof(struct UcCommand, payload) == 80, "command payload");
UCSIM_ASSERT(offsetof(struct UcCreate, pos_mm) == 16, "create position");
UCSIM_ASSERT(offsetof(struct UcCreate, vel_mm_s) == 40, "create velocity");
UCSIM_ASSERT(offsetof(struct UcCreate, orientation) == 64, "create orientation");
UCSIM_ASSERT(sizeof(struct UcPilot) == 16, "UcPilot size");
UCSIM_ASSERT(sizeof(struct UcDemand) == 64, "UcDemand size");
UCSIM_ASSERT(offsetof(struct UcDemand, linear) == 16, "demand linear");
UCSIM_ASSERT(offsetof(struct UcDemand, angular) == 40, "demand angular");
UCSIM_ASSERT(offsetof(struct UcDemand, mode) == 52, "demand mode");
UCSIM_ASSERT(offsetof(struct UcDemand, hold_ticks) == 56, "demand hold");
UCSIM_ASSERT(sizeof(struct UcAdmission) == 48, "UcAdmission size");
UCSIM_ASSERT(sizeof(struct UcCursor) == 32, "UcCursor size");
UCSIM_ASSERT(sizeof(struct UcFrame) == 104, "UcFrame size");
UCSIM_ASSERT(offsetof(struct UcFrame, owner) == 24, "frame owner");
UCSIM_ASSERT(offsetof(struct UcFrame, pos_mm) == 40, "frame position");
UCSIM_ASSERT(offsetof(struct UcFrame, orientation) == 88, "frame orientation");
UCSIM_ASSERT(sizeof(struct UcEntityView) == 192, "UcEntityView size");
UCSIM_ASSERT(offsetof(struct UcEntityView, content) == 48, "entity content");
UCSIM_ASSERT(offsetof(struct UcEntityView, pos_mm) == 56, "entity position");
UCSIM_ASSERT(offsetof(struct UcEntityView, sub_mm) == 80, "entity sub-millimetre");
UCSIM_ASSERT(offsetof(struct UcEntityView, vel_mm_s) == 104, "entity velocity");
UCSIM_ASSERT(offsetof(struct UcEntityView, orientation) == 128, "entity orientation");
UCSIM_ASSERT(offsetof(struct UcEntityView, angular_velocity) == 144, "entity angular velocity");
UCSIM_ASSERT(offsetof(struct UcEntityView, seat_holder) == 168, "entity seat holder");
UCSIM_ASSERT(offsetof(struct UcEntityView, sample_tick) == 184, "entity sample tick");
UCSIM_ASSERT(sizeof(struct UcReceipt) == 56, "UcReceipt size");
UCSIM_ASSERT(offsetof(struct UcReceipt, lane) == 16, "receipt lane");
UCSIM_ASSERT(offsetof(struct UcReceipt, result) == 48, "receipt result");
UCSIM_ASSERT(sizeof(struct UcEvent) == 64, "UcEvent size");
UCSIM_ASSERT(sizeof(struct UcTombstone) == 32, "UcTombstone size");
UCSIM_ASSERT(sizeof(struct UcMotion) == 96, "UcMotion size");
UCSIM_ASSERT(offsetof(struct UcMotion, s_um3600) == 24, "motion remainder");
UCSIM_ASSERT(offsetof(struct UcMotion, vel_v) == 48, "motion velocity");
UCSIM_ASSERT(offsetof(struct UcMotion, ang_w) == 72, "motion angular velocity");
UCSIM_ASSERT(sizeof(struct UcActuation) == 88, "UcActuation size");
UCSIM_ASSERT(offsetof(struct UcActuation, mode) == 24, "actuation mode");
UCSIM_ASSERT(offsetof(struct UcActuation, demanded) == 32, "actuation demanded");
UCSIM_ASSERT(offsetof(struct UcActuation, applied) == 56, "actuation applied");
UCSIM_ASSERT(offsetof(struct UcActuation, pilot) == 80, "actuation pilot");
UCSIM_ASSERT(sizeof(struct UcPublication) == 152, "UcPublication size");
UCSIM_ASSERT(offsetof(struct UcPublication, walker_count) == 136, "publication v3.3 prefix");
UCSIM_ASSERT(offsetof(struct UcPublication, tombstone_count) == 112, "publication v3.0 prefix");
UCSIM_ASSERT(offsetof(struct UcPublication, motion_count) == 120, "publication v3.1 prefix");
UCSIM_ASSERT(offsetof(struct UcPublication, actuation_count) == 124, "publication actuation count");
UCSIM_ASSERT(offsetof(struct UcPublication, quantum_count) == 128, "publication v3.2 prefix");
UCSIM_ASSERT(sizeof(struct UcBuffers) == 184, "UcBuffers size");
UCSIM_ASSERT(offsetof(struct UcBuffers, tombstones) == 72, "buffers v3.0 prefix");
UCSIM_ASSERT(offsetof(struct UcBuffers, motions) == 88, "buffers v3.1 prefix");
UCSIM_ASSERT(offsetof(struct UcBuffers, actuations) == 104, "buffers actuations");
UCSIM_ASSERT(offsetof(struct UcBuffers, actuation_stride) == 116, "buffers actuation stride");
UCSIM_ASSERT(offsetof(struct UcBuffers, quantums) == 120, "buffers v3.2 prefix");
UCSIM_ASSERT(offsetof(struct UcBuffers, quantum_capacity) == 128, "buffers quantum capacity");
UCSIM_ASSERT(offsetof(struct UcBuffers, quantum_stride) == 132, "buffers quantum stride");
UCSIM_ASSERT(sizeof(struct UcQuantum) == 104, "UcQuantum size");
UCSIM_ASSERT(offsetof(struct UcQuantum, state) == 24, "quantum state");
UCSIM_ASSERT(offsetof(struct UcQuantum, departure_tick) == 56, "quantum departure tick");
UCSIM_ASSERT(offsetof(struct UcQuantum, travelled_mm) == 80, "quantum travelled");
UCSIM_ASSERT(offsetof(struct UcQuantum, speed_mm_s) == 96, "quantum speed");
UCSIM_ASSERT(sizeof(struct UcQuantumOrder) == 24, "UcQuantumOrder size");
UCSIM_ASSERT(sizeof(struct UcStatus) == 104, "UcStatus size");
UCSIM_ASSERT(offsetof(struct UcStatus, walk_carry_refusals) == 72, "status v3.0 prefix");
UCSIM_ASSERT(offsetof(struct UcBuffers, walkers) == 136, "buffers v3.3 prefix");
UCSIM_ASSERT(offsetof(struct UcBuffers, lifts) == 152, "buffers lifts");
UCSIM_ASSERT(offsetof(struct UcBuffers, apertures) == 168, "buffers apertures");
UCSIM_ASSERT(sizeof(struct UcWalker) == 176, "UcWalker size");
UCSIM_ASSERT(offsetof(struct UcWalker, pose_epoch) == 40, "walker pose epoch");
UCSIM_ASSERT(offsetof(struct UcWalker, jump_seq) == 64, "walker jump sequence");
UCSIM_ASSERT(sizeof(struct UcLiftState) == 80, "UcLiftState size");
UCSIM_ASSERT(offsetof(struct UcLiftState, generation) == 16, "lift generation");
UCSIM_ASSERT(offsetof(struct UcLiftState, start) == 48, "lift start");
UCSIM_ASSERT(offsetof(struct UcLiftState, vel) == 64, "lift displacement");
UCSIM_ASSERT(offsetof(struct UcLiftState, queue) == 72, "lift queue");
UCSIM_ASSERT(sizeof(struct UcAperture) == 48, "UcAperture size");
UCSIM_ASSERT(offsetof(struct UcAperture, generation) == 16, "aperture generation");
UCSIM_ASSERT(offsetof(struct UcAperture, collision_open) == 28, "aperture collision");
UCSIM_ASSERT(offsetof(struct UcAperture, credit) == 36, "aperture credit");
UCSIM_ASSERT(offsetof(struct UcAperture, since) == 40, "aperture since");
UCSIM_ASSERT(sizeof(struct UcWalk) == 72, "UcWalk size");
UCSIM_ASSERT(sizeof(struct UcDoorOrder) == 24, "UcDoorOrder size");
UCSIM_ASSERT(sizeof(struct UcLiftCall) == 24, "UcLiftCall size");
UCSIM_ASSERT((UC_CAP_FP_MODE & UC_CAP_WALK) == 0 && (UC_CAP_WALK & UC_CAP_WALK_GRANTS) == 0, "capability bits");
UCSIM_ASSERT(sizeof(struct UcSendSample) == 32, "UcSendSample size");
UCSIM_ASSERT(sizeof(struct UcCorpusTick) == 112, "UcCorpusTick size");
UCSIM_ASSERT(sizeof(struct UcCorpusCommand) == 184, "UcCorpusCommand size");
UCSIM_ASSERT(sizeof(struct UcSchedule) == 72, "UcSchedule size");
UCSIM_ASSERT(sizeof(struct UcApi) == 464, "UcApi size");
UCSIM_ASSERT(offsetof(struct UcApi, lane_receipt) == 296, "lane_receipt slot");
UCSIM_ASSERT(offsetof(struct UcApi, create_strict_with_pack) == 304, "F9 PR 1 slots after lane_receipt");
UCSIM_ASSERT(offsetof(struct UcApi, registrar_register) == 312, "registrar_register slot");
UCSIM_ASSERT(offsetof(struct UcApi, registrar_retire) == 320, "registrar_retire slot");
UCSIM_ASSERT(offsetof(struct UcApi, admitted_counts) == 328, "admitted_counts slot");
UCSIM_ASSERT(offsetof(struct UcApi, content_count) == 336, "content_count slot");
UCSIM_ASSERT(offsetof(struct UcApi, content_item) == 344, "content_item slot");
UCSIM_ASSERT(offsetof(struct UcApi, content_id) == 352, "content_id slot");
UCSIM_ASSERT(offsetof(struct UcApi, create_at) == 360, "create_at slot");
UCSIM_ASSERT(offsetof(struct UcApi, sun) == 368, "sun slot");
UCSIM_ASSERT(offsetof(struct UcApi, local_sun) == 376, "local_sun slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_open) == 384, "planet_open slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_status) == 392, "planet_status slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_cancel) == 400, "planet_cancel slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_close) == 408, "planet_close slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_body) == 416, "planet_body slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_tile) == 424, "planet_tile slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_bound) == 432, "planet_bound slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_height) == 440, "planet_height slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_map) == 448, "planet_map slot");
UCSIM_ASSERT(offsetof(struct UcApi, planet_render_height) == 456, "planet_render_height slot");
UCSIM_ASSERT(sizeof(struct UcPlanetConfig) == 72, "UcPlanetConfig size");
UCSIM_ASSERT(offsetof(struct UcPlanetConfig, bodies) == 16, "planet config bodies");
UCSIM_ASSERT(offsetof(struct UcPlanetConfig, pieces) == 40, "planet config pieces");
UCSIM_ASSERT(offsetof(struct UcPlanetConfig, cache) == 56, "planet config cache");
UCSIM_ASSERT(sizeof(struct UcPlanetBody) == 24, "UcPlanetBody size");
UCSIM_ASSERT(UCSIM_ALIGNOF(struct UcPlanetBody) == 8, "UcPlanetBody alignment");
UCSIM_ASSERT(sizeof(struct UcPlanetStatus) == 320, "UcPlanetStatus size");
UCSIM_ASSERT(offsetof(struct UcPlanetStatus, pieces_digest) == 32, "planet status pieces digest");
UCSIM_ASSERT(offsetof(struct UcPlanetStatus, map_digests) == 64, "planet status map digests");
UCSIM_ASSERT(sizeof(struct UcPlanetBodyInfo) == 72, "UcPlanetBodyInfo size");
UCSIM_ASSERT(UCSIM_ALIGNOF(struct UcPlanetBodyInfo) == 8, "UcPlanetBodyInfo alignment");
UCSIM_ASSERT(offsetof(struct UcPlanetBodyInfo, orbit_key) == 40, "planet body info orbit key");
UCSIM_ASSERT(sizeof(struct UcPlanetTile) == 144, "UcPlanetTile size");
UCSIM_ASSERT(offsetof(struct UcPlanetTile, center_mm) == 32, "planet tile centre");
UCSIM_ASSERT(offsetof(struct UcPlanetTile, axes) == 56, "planet tile axes");
UCSIM_ASSERT(offsetof(struct UcPlanetTile, height_range_mm) == 128, "planet tile range");
UCSIM_ASSERT(offsetof(struct UcPlanetTile, skirt_mm) == 136, "planet tile skirt");
UCSIM_ASSERT(sizeof(struct UcPlanetPost) == 32, "UcPlanetPost size");
UCSIM_ASSERT(UCSIM_ALIGNOF(struct UcPlanetPost) == 8, "UcPlanetPost alignment");
UCSIM_ASSERT(sizeof(struct UcPlanetTexel) == 24, "UcPlanetTexel size");
UCSIM_ASSERT(UCSIM_ALIGNOF(struct UcPlanetTexel) == 8, "UcPlanetTexel alignment");
UCSIM_ASSERT(sizeof(struct UcSkyBody) == 48, "UcSkyBody size");
UCSIM_ASSERT(offsetof(struct UcSkyBody, period_ms) == 8, "sky body period");
UCSIM_ASSERT(offsetof(struct UcSkyBody, orientation) == 16, "sky body orientation");
UCSIM_ASSERT(offsetof(struct UcSkyBody, star) == 32, "sky body star");
UCSIM_ASSERT(sizeof(struct UcSun) == 24, "UcSun size");
UCSIM_ASSERT(offsetof(struct UcSun, direction) == 8, "sun direction");
UCSIM_ASSERT(sizeof(struct UcLocalSun) == 40, "UcLocalSun size");
UCSIM_ASSERT(offsetof(struct UcLocalSun, day) == 8, "local sun day");
UCSIM_ASSERT(offsetof(struct UcLocalSun, hour_ms) == 12, "local sun hour");
UCSIM_ASSERT(offsetof(struct UcLocalSun, sin_height) == 16, "local sun height");
UCSIM_ASSERT(offsetof(struct UcLocalSun, sunrise_tick) == 24, "local sun sunrise");
UCSIM_ASSERT(offsetof(struct UcLocalSun, sunset_tick) == 32, "local sun sunset");
UCSIM_ASSERT(sizeof(struct UcShipResource) == 24, "UcShipResource size");
UCSIM_ASSERT(UCSIM_ALIGNOF(struct UcShipResource) == 8, "UcShipResource alignment");
UCSIM_ASSERT(offsetof(struct UcShipResource, kind) == 8, "ship resource kind");
UCSIM_ASSERT(offsetof(struct UcShipResource, index) == 12, "ship resource index");
UCSIM_ASSERT(offsetof(struct UcShipResource, pilot) == 16, "ship resource pilot");
UCSIM_ASSERT(sizeof(struct UcI128) == 16, "UcI128 size");
UCSIM_ASSERT(sizeof(struct UcContentItem) == 120, "UcContentItem size");
UCSIM_ASSERT(UCSIM_ALIGNOF(struct UcContentItem) == 8, "UcContentItem alignment");
UCSIM_ASSERT(offsetof(struct UcContentItem, frame) == 16, "content item frame");
UCSIM_ASSERT(offsetof(struct UcContentItem, flags) == 24, "content item flags");
UCSIM_ASSERT(offsetof(struct UcContentItem, local) == 28, "content item local");
UCSIM_ASSERT(offsetof(struct UcContentItem, resource) == 32, "content item resource");
UCSIM_ASSERT(offsetof(struct UcContentItem, value_mm) == 40, "content item values");
UCSIM_ASSERT(offsetof(struct UcContentItem, translation) == 56, "content item translation");
UCSIM_ASSERT(offsetof(struct UcContentItem, orientation) == 104, "content item orientation");
UCSIM_ASSERT(offsetof(struct UcApi, create) == 144, "bootstrap prefix");
UCSIM_ASSERT(offsetof(struct UcCommandHeader, entity) == 16, "command prefix");
UCSIM_ASSERT(((UC_QUANTUM_REFUSAL_TAG << 32) | 1) == UINT64_C(0x0000001500000001), "quantum refusal 1");
#undef UCSIM_ASSERT
#endif
#undef UCSIM_ALIGNOF
#endif
