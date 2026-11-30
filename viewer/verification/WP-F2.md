# WP-F2 verification — typed flight data and pack schema

Brief: `docs/work-packages/WP-F2-flight-data.md`. Contract: `docs/pu/simulation-pack.md`.

## PR 1 — pack v2 container (2026-11-30)

| Check | Result |
|---|---|
| Codec (`uc-pack`) | **Pass.** Covered: round trip; CRLF-independent identity; a pinned digest; refusal of trailing bytes (resealed), flipped bytes at the magic, the version, mid-payload and the trailer, and truncation. Also refused: v1 by name, an unknown kind (99), an unknown schema (2) and a duplicate `(kind, id)`, as well as an empty pack and an empty id. The kind is part of the identity. Merge order changes the pack digest but not a section's digest. A contact lookup refuses none or several sections of a kind. |
| Session (`ucsim`) | **Pass.** `create_with_pack` takes a v2 pack under its digest. It refuses a mismatched digest, and a v1 file even under that file's own digest. The session keeps every section. |
| Consumers | **Pass.** `uc-conformance`, `uc-bot`, `scviewer-core` and `scviewer-cli` tests pass (`cargo test --locked` on the seven affected crates, no warnings). |
| Synthetic witnesses | **Re-baselined.** Only the two pack identity lines of `corpus/contact.txt` change (`contact-v1` → `contact-v2`, new digests). Every probe line is unchanged. |
| Determinism | **Pass.** `scripts/check_determinism.ps1`: Windows equals Arch on every line (identities, both contact witnesses, 22 tick witnesses, `PASS 8 cases 22 ticks`). |
| Prep | **Pass.** `-run=SCPrepare -Scenario=c2_hangar` writes v2 packs. Each grows by exactly its section header (C2: 3,073,970 → 3,074,020 bytes). The record carries the v2 digests, which the C++ check (`FUCPrepared::SimPackDigest`, magic v2) verified. |
| Contact gate | **Pass, unchanged.** `scripts/contact_gate.ps1 -Scenario c2_hangar -OutDir out\n6\gate-f2-v2` (below). |
| Merge | **Pass.** `sim-pack-merge` of the C2 and its hangar gives a two-section pack (20,132,092 bytes). `uc-bot --landing` with the merged pack as both arguments gives the same rows as the two separate packs; only the digest header differs. Merging the Golem's pack with itself is refused (`duplicate vehicle section DRAK_Golem`). |

### Contact gate on v2 packs

```
contact-gate-v1 vehicle=019f7d7e5ecad10e6d6d3a0f91fa061c9c77f966c5f0a3869313617ca258742c environment=9af03a292238e982d75c27a4acf0f7a579e53199daa9c23b5e17a65786818eff tolerance_mm=2 normal_deg=5
Vehicle | 2800 | 2774 | 26 | 1019 | 1755 | 0 | 2 | 14 | 0 | 0 (0) | 7.69/2.19 | 0.89/0.77 | 4.88/0.16 | 0.00
Environment | 540 | 540 | 0 | 302 | 238 | 0 | 0 | 0 | 0 | 10 (0) | 0.53/0.49 | 0.52/0.39 | 0.00/0.00 | 0.02
PASS
```

The figures equal N6b's (`viewer/verification/WP-N6.md`): the same queries, the same 26 uncovered, zero disagreements
and the same tolerance figures. The Windows and Arch rules outputs are byte-identical. A flipped pack is refused on both
(checksum). The session accepts both packs under their recorded digests and refuses a mismatched digest and a flipped
byte.

`scripts/contact_gate.ps1` reads the digest from `uc-bot --pack`'s new first line (`pack-v2 digest=… sections=…`). It
also resolves `-OutDir` as PowerShell does: like the Lifetime scripts (WP-N1c), it threw on its own absolute default.

## PR 2 — the flight section (2026-11-30)

| Check | Result |
|---|---|
| Archive test | **Pass.** `cargo test --locked -p scviewer-core --test flight_data -- --ignored --nocapture` reproduces the WP-N3 §1–2 witnesses for the C2, Golem and Gladius **exactly**: each fixed-point value equals N3's printed value converted as the writer converts. It covers hull mass and bounding box; the IFCS speeds, both angular-rate sets, the motion limits and the positive afterburner multipliers; every thruster item type with its count, group, both capacities, directions and retro / main-rear tags (28, 22 and 12 ports); the aerodynamic coefficients, the eight surfaces and the horizontal fuselage; both quantum profiles, the disconnect range and the tank. It leaves out N3's quantum fuel and range rows, which decision 6 keeps out of the section. **Per port**, an independent reimplementation of N3's Appendix A join (XML `ItemPort/Types/Type`, top-level loadout entry, `SCItemThrusterParams`, its own token parser) gives the section's thrusters port for port: port, item, group, both capacities, raw flags, axes and tags. Each section round-trips through the codec. |
| Codec (`uc-pack`) | **Pass.** A synthetic ship pack (vehicle then flight under one id) round-trips. The flight section is not a contact frame, so the vehicle lookup is unchanged. A repeated thruster port or zero mass is refused on write; a flight payload one byte longer (resealed) is refused on read. |
| Cross-target | **Pass.** `uc-bot --pack` on the three ship packs prints identical section lines on Windows and in Arch (`out/f2/cross-target.txt`): flight section digests C2 `b51301d5…`, Golem `0c5c0e18…`, Gladius `7394fe29…`. The writer reads the archive, so it runs at prep, on Windows. Arch decodes each Windows-written pack and re-encodes every section to the same digest. Extraction itself is not run on Linux, and nothing claims it is. |
| Prep and contact gate | **Pass.** Prep writes the C2's two-section pack, byte-identical to the CLI's (3,080,576 bytes, `27415aac…`). `scripts/contact_gate.ps1 -Scenario c2_hangar -OutDir out\n6\gate-f2-flight3` gives N6b's figures again (2,800 / 540 queries, 26 uncovered, zero disagreements). |
| Tests | **Pass.** `cargo test --locked` on `uc-pack`, `ucsim`, `uc-conformance`, `uc-bot`, `scviewer-core` and `scviewer-cli`, no warnings. |

**Found by the archive test.** The C2 authors its flag tokens in lower case (`-y retro uneditable`); the Golem and the
Gladius in upper case. The first extraction read only upper case and gave the C2's retro ports no direction; tokens are
now read in either case.

**Join.** Roles come from each fitted item's authored `AttachDef.Type` (`FlightController`, `QuantumDrive`,
`QuantumFuelTank`). Thrusters are joined exactly as N3's Appendix A: each port the vehicle XML types as a thruster, its
top-level default loadout entry, and that item's `SCItemThrusterParams`. A fitted item on a thruster-typed port without
thruster parameters is an error. The Golem's pilot dashboard (`hardpoint_dashboard_pilot`) exceeds the record reader's
size limit. A failed read is passed over only when the vehicle XML declares the port for item types that are none of
the roles' (here `SeatDashboard`); anywhere else it is an error, so a controller, drive, tank or thruster cannot go
unseen, and a second fitted one is still detected.

### Review fixes (Terra, `out/review/f2b-terra.md`)

1. **Frame.**
   - Aero-surface offsets are now in the pack frame.
   - The bounding box stays in record order: its convention is not established. Beside the contact hulls' extents
     (C2 94.35 × 70.40 × 23.08 m, Golem 15.40 × 7.46 × 4.29 m, Gladius 19.67 × 17.40 × 5.14 m), the C2's and the
     Golem's boxes resemble forward-first and the Gladius's right-first; that is suggestive only (Terra r2).
   - The orientation angles stay in record order, because their rotation order is not established.
   - The brief and the contract state these exceptions.
2. **Afterburner.** Both sets now carry the linear speed multipliers (each sign) and the angular acceleration and
   velocity multipliers, beside the linear acceleration ones. After r2, also the linear and angular time-to-full-acceleration
   multipliers: all eight multiplier triples of each set.
3. **Strict reads.** The rule is the one above: a failed read is skipped only on a port declared for other item types,
   and an item without thruster parameters on a thruster port is an error.
4. **Per-port test.** Added the independent Appendix A join. N3 records the join's procedure, not its per-port output,
   so the reimplementation is the independent witness.
5. **Exact values.** The half-quantum tolerance is gone; every compared value is exact.
6. **Cross-target wording.** The exit check now says what is compared: decoding and re-encoding on both targets, with
   extraction on Windows at prep.

**R5 under the brief's declared port assignment** (the reference values in the brief's §3, approved by the owner as provisional on 2026-11-30, D21):

```
CRUS_Starlifter_C2 R5 PosX: 159142146 N / 2339240.06 kg = 68.0316 m/s^2
CRUS_Starlifter_C2 R5 NegX: 13394246 N / 2339240.06 kg = 5.7259 m/s^2
CRUS_Starlifter_C2 R5 PosY/NegY: 97458126 N = 41.6623 m/s^2; PosZ 103493296 N = 44.2423; NegZ 80165556 N = 34.2699
DRAK_Golem R5 PosX 7462000 N = 107.8059; NegX 3370000 N = 48.6875; PosY/NegY 4506000 N = 65.0996; PosZ 5240000 N = 75.7039; NegZ 3140000 N = 45.3646
AEGS_Gladius R5 PosX 4648004 N = 95.7324; NegX 192000 N = 3.9545; PosY/NegY 5250000 N = 108.1314; PosZ 3250000 N = 66.9385; NegZ 5250000 N = 108.1314
```

`scripts/check_determinism.ps1` after PR 2: Windows equals Arch on every line (exit 0).
