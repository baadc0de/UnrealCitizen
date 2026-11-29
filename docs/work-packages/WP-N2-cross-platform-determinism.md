# WP-N2 — Windows/Linux determinism and the Linux build

**Goal:** the canonical crates (`uc-protocol`, `uc-core`, `uc-rules`) produce identical state hashes and receipts on
`x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu`, checked by a conformance corpus that runs on both. Phase 0 of
D20; gate **Replay** (`docs/04-persistent-universe.md` §6), together with WP-N1.

## Inputs

- `docs/04-persistent-universe.md` §3 ("Lifetime, failure, versions, build") and §4.
- Orrery: `crates/orrery_conformance` (corpus and strict comparator, `src/compare.rs`), `docs/adr/0043-determinism-envelope-and-gate-replacement.md`,
  `rust-toolchain.toml`, `Cargo.toml` profiles (overflow checks), `.github/workflows/ci.yml` (its four-platform matrix).
- Linux: WSL2 distribution `archlinux` (`wsl -d archlinux`), Rust 1.100.0 via rustup, `base-devel`, `clang`.

## Scope

1. Pin the toolchain for the workspace (`rust-toolchain.toml`, 1.100.0 unless a reason is recorded), target triples,
   Cargo features, lockfile, overflow behaviour (`overflow-checks` in both profiles for canonical crates) and CPU
   baseline. Canonical crates: no `-C target-cpu=native`, no `f64::mul_add` or FMA contraction without a recorded
   decision, transcendental maths through the pure-Rust `libm`.
2. A Linux build script (`scripts/build_linux.ps1` or `.sh`) that copies or mounts the workspace into the distribution's
   own filesystem and builds with a Linux `CARGO_TARGET_DIR` there (not `./target`, not `/mnt/c` for the target dir).
3. A UnrealCitizen conformance corpus for the toy ruleset of WP-N1, growing with every rule: input logs and expected
   per-tick hashes; a comparator that names the first divergent entity, field, tick, build and flags.
4. `crates/uc-bot`: the **offline bot**, a headless Rust binary that runs the corpus through the same canonical crates
   with an injected clock, on both targets. (The real-time bot that speaks the network path comes in Phase 3.)
5. A local check that runs the corpus on Windows and in Arch and compares (`scripts/check_determinism.ps1`). CI is not
   required in Phase 0; record what a CI job would need.

Dependencies: steps 1–2 start at once; the corpus (3–5) needs WP-N1's toy ruleset in `uc-rules`.

## Verification (paste in the PR)

- `cargo test` for the canonical crates on Windows and in Arch.
- The determinism check: identical hashes for every corpus case on both targets, including a deliberately perturbed
  case that the comparator must catch and name.
- Rejection of an incompatible rules or content identity before play.

## Out of scope

Networking, persistence, Unreal (WP-N1 runs the DLL half of the Replay gate, editor then packaged).
