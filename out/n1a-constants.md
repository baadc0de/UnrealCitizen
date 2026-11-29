# WP-N1a Orrery constants

Source revision `afc8eef55fb90493b631c410c2027776caccf1b2`. The owner accepted provisional use for Phase 0. Final disposition belongs to the exit review in `docs/04-persistent-universe.md` §4 and §6.

| Name or encoding | Value | UnrealCitizen file |
| --- | --- | --- |
| `POS_QUANTA_PER_METRE` | 1,000, or 1 mm per signed 64-bit axis | `crates/uc-core/src/quantize.rs` |
| `VEL_QUANTA_PER_METRE_PER_SEC` | 1,000, or 1 mm/s per signed 64-bit axis | `crates/uc-core/src/quantize.rs` |
| `quantum` rounding | Nearest lattice point, half away from zero using `libm::round` | `crates/uc-core/src/quantize.rs` |
| `TICK_HZ` | 60 ticks/s | `crates/uc-core/src/executor.rs` |
| `TICK_NANOS` | `1_000_000_000 / 60` = 16,666,666 ns (integer division) | `crates/uc-core/src/executor.rs` |
| Loopback `SEND_INTERVAL` | 50 ms, or 20 Hz | `crates/ucsim/src/session.rs` |
| `GridId::ROOT`, `GridId` | 0, unsigned 32-bit frame ID | `crates/uc-protocol/src/grid.rs` |
| `PersistId`, `Tick` | Two distinct unsigned 64-bit scalars | `crates/uc-protocol/src/persist.rs` |
| `RulesetId` | Unsigned 32-bit version and 32-byte digest | `crates/uc-protocol/src/verifiable.rs` |
| `UniverseSeed` | 32-byte key | `crates/uc-protocol/src/verifiable.rs` |
| `tick_seed`, `TickRng` | BLAKE3 keyed hash of a 16-byte preimage, 8-byte little-endian entity then 8-byte little-endian tick. The 32-byte result seeds ChaCha8 (8 rounds). | `crates/uc-core/src/rng.rs` |
| `state_hash` | BLAKE3, 32 bytes over canonical state | `crates/uc-core/src/ruleset.rs` |

The copied seed-vector test pins zero seed/entity/tick to `bcfda2fee62626a31fe2ce5833bce96a47e4ab4668e27b2ac686980b6748f51c`. Other numeric inputs in the copied RNG and quantization tests are test vectors.

## N1a fixture and host choices

The two synthetic body IDs are 1 and 2. Both begin at the origin and move at +60 and −60 mm/s respectively. Body 1 holds the only seat. Serialized per-actor source sequences and request IDs start at 1. The initial frame, generation and authority epochs are 1. These values belong to the fixture.

The host admits 128 queued commands, retains 32 publications and buffers 32 complete loopback messages. A wake can run up to four late ticks before rebasing its deadline. A live thrust sample expires after 100 ms and can affect only its specified tick. These are N1a choices for measurement.
