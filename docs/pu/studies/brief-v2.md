# Feasibility study: reusing parts of Orrery to pivot UnrealCitizen to a multiplayer persistent universe

You are one of two independent analysts. Work alone. In `out/pu-study/` read only `brief-v2.md`: do not read any other file there (earlier reports and other analysts' work).
This is a **read-only study**: change no source file in either repository, build nothing, run no cargo or Unreal build.

## The two codebases

1. **UnrealCitizen** — repository root `C:\Users\bojan\Development\SC_UE_ModelViewer`. Unreal Engine 5.9 (a source
   fork) plus Rust. Today it is a single-player game/viewer built on assets read from Star Citizen's game archive
   (Data.p4k) through the vendored StarBreaker toolkit. Start with `AGENTS.md`, `docs/02-implementation-plan.md`,
   `docs/work-packages/README.md` and the WP briefs relevant to ships, player, seats, doors, collision, cargo,
   mobiGlas/Ship Link/Garage (`WP-P*`, `WP-K*`, `WP-M*`, `WP-O1`), then the code: `game/` (module `UnrealCitizen`),
   `plugins/SCBridge/` (runtime: ships, player, HUD, RPC harness, viewer shell), `plugins/SCBridgeImport/`,
   `crates/` (`scviewer-core`, `scviewer-cli`, `scbridge-ffi`).
2. **Orrery** — an older repository by the same owner, a shallow clone at
   `C:\Users\bojan\Development\SC_UE_ModelViewer\out\orrery` (upstream `github.com/baadc0de/orrery`). A Rust
   workspace for a peer-to-peer multiplayer / persistent-universe backend, originally for Bevy, with crates whose
   names suggest Unreal integration (`orrery_unreal_host`, `orrery_unreal_direct`, `orrery_unreal_observer`,
   `orrery_unreal_interiors`). Start with `README.md`, `AGENTS.md`, `docs/00-overview.md` … `docs/15-*.md`,
   `docs/DECISIONS.md` and `docs/adr/`, then `crates/`, `game/`, `clients/`. Verify claims in its docs against its
   code — say where they disagree.

## The question

The owner is considering pivoting UnrealCitizen to a **multiplayer, persistent-universe (PU) model of gameplay**, by
applying **certain (not all!) code from Orrery**. Decide what is worth taking, what is not, and what it would cost.

### The first slice (scope of this study)

- Ships that can be **spawned on a space station** (e.g. at a hangar / landing pad).
- **Flight**: a flight model for **space** and for **atmosphere**.
- An **FTL mode** (quantum-travel style) to traverse from the station to the vicinity of a planet or moon.
- **Landing** on a planet or moon.
- **Multiplayer**: several players see and interact with each other in this slice.
- **Persistence (the PU aspect)**: logging off and logging back in restores the character's and the ship's position
  and state.

Anything beyond this slice (economy, cargo trading, combat, missions) matters only insofar as it constrains
decisions for the slice.

### The trajectory constraint (binding on the architecture)

UnrealCitizen must **eventually** support **10,000 concurrent players per shard**, and must work **largely without
dedicated server infrastructure**. The infrastructure budget is fixed and small:

- at most **6 dedicated Hetzner servers**, each an Intel Core Ultra 7 265 (20 cores: 8 P + 12 E, no SMT) with
  **64 GB RAM**;
- **2** of the 6 may have datacenter-class NVMe;
- **10 Gbit** networking.

The first slice does **not** have to reach this scale (it may run with a handful of players). But the architecture you
recommend for the slice must **acknowledge the trajectory**: at minimum as a planned, described pivot (what changes,
what is thrown away, what the slice's design must not foreclose); preferably as a design whose capacity grows by
scaling changes rather than by a rewrite. Say explicitly which of the two your recommendation is.

Therefore also deliver, as its own section (call it **5b. Capacity and the road to 10k**):

- **Capacity arithmetic** for 10k players on the 6-server budget: bandwidth (per player up/down, server egress/ingress
  totals against 10 Gbit), CPU (simulation, physics, replication/relevancy per tick against the cores available),
  memory, and persistence write rate and storage (against the two NVMe machines). State your assumptions (tick rate,
  update sizes, interest radius, players per area, entities per player). Show where a server-authoritative Unreal
  design breaks, and by how much.
- What therefore has to run **on players' machines** (simulation authority, relay, interest management, persistence
  caching, witnessing/validation), what stays on the 6 servers (coordination, durable storage, arbitration, relays,
  matchmaking…), and what the trust and cheating consequences are.
- Re-evaluate Orrery in this light: its P2P transport, per-entity authority and leases, witnessing, spatial cells,
  persistence cluster and capacity docs (`docs/14-capacity.md` and related) were designed for this kind of target —
  verify how far its measured results actually go, and which of the pieces you might otherwise leave out become
  necessary on the trajectory.
- How Unreal 5.9 fits a mostly peer-authoritative world (Unreal's networking is client–server; what replaces or
  bypasses its NetDriver/replication, and what that does to the existing UnrealCitizen first-person, seat, door and
  collision code).

## What to deliver

Write your report as Markdown (your final answer is saved as the report). Be concrete: cite files as
`path:line` in either repository. Structure:

1. **Executive verdict** — feasible / feasible with caveats / not advisable, in a few sentences, with the main reason.
2. **What UnrealCitizen has today** relevant to the slice (ships, player, seats, flight, worlds/planets, networking,
   save state) and what is missing. Note any existing assumptions that are single-player only.
3. **What Orrery has** relevant to the slice: architecture in brief, maturity of each relevant crate (built? tested?
   gated? used by a real client?), the Unreal integration crates in particular — how they bind to Unreal, which UE
   version, whether they work.
4. **Candidate reuse map** — a table: Orrery component → slice need it serves → take as-is / adapt / reimplement the
   idea / leave → effort (S/M/L/XL) → risk. Include the things you would deliberately *not* take and why (e.g. parts
   whose complexity exceeds the slice's needs, or that conflict with Unreal's own networking).
5. **Integration architecture options** — at least two, e.g. (a) Unreal's native replication / dedicated server with
   an Orrery-derived persistence service, (b) Orrery as the authoritative simulation/network layer with Unreal as a
   rendering/input client, (c) other. For each: how flight physics authority, prediction, large-world coordinates
   (planet scale, LWC/origin rebasing), FTL travel, landing and the station interior/exterior handoff would work; what
   UE 5.9 features it relies on or fights (replication, Iris, Chaos physics, World Partition, Mover/network prediction).
   Recommend one.
6. **Persistence design for the slice** — what state is saved (character, ship, location frame: station / space /
   planet surface), when, where, and how Orrery's persistence pieces (journal, cell actors, FoundationDB, etc.) map
   onto it, or why something simpler suffices for the slice.
7. **Gaps independent of Orrery** — what the slice needs that neither codebase has (planet/moon terrain and
   atmosphere rendering from game data, a flight model derived from the game's DataCore ship parameters, quantum
   travel data, station-to-space transitions…), with a note on whether StarBreaker/DataCore can supply the data
   (the project rule: game values are derived from DataCore / P4k, never hard-coded).
8. **Phased plan** — work packages in order for the first slice, each with a one-line goal, rough size, and the
   verification that proves it; then the later phases on the road to 10k, with the measurement that gates each step
   up in scale.
9. **Risks and open questions** for the owner, ranked.

Be honest about uncertainty: mark anything you inferred rather than verified in code.
