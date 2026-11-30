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
