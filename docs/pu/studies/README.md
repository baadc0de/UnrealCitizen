# Persistent-universe studies (2026-11-29)

The analysis behind D20 and `docs/04-persistent-universe.md`. Read-only studies; nothing was built or run.

| File | What |
| --- | --- |
| `brief-v2.md` | The study brief with the 10k-per-shard constraint |
| `astra-v2.md`, `fable-v2.md` | Two independent feasibility studies (Codex Astra, Fable) |
| `cross-common.md`, `cross-for-astra.md`, `cross-for-fable.md` | The cross-examination rules and briefs |
| `astra-cross.md`, `fable-cross.md` | Each analyst's answers to the other's positions |
| `ffi-review-brief.md`, `astra-ffi-review.md` | The Rust ↔ Unreal boundary design and Astra's review ("amend") |

Orrery paths in these files (`out/orrery/...`, `O/...`, `orrery:...`) refer to a local clone at commit `afc8eef`:

```
git clone https://github.com/baadc0de/orrery out/orrery
git -C out/orrery checkout afc8eef
```

`out/` is gitignored. Later decisions by the owner supersede parts of these studies (for example three NVMe servers
instead of two, FoundationDB from Phase 2); `docs/04-persistent-universe.md` is the current record.
