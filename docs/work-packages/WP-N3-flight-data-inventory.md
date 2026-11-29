# WP-N3 — Flight, quantum and frame data inventory

**Goal:** a written inventory of where Star Citizen LIVE 4.10.2 keeps the data the PU slice needs, with record paths,
fields, units and example values for three ships, one station and one planet or moon; a proposal of the slice's
station, body and ships for the owner to choose; and the data half of the review of the provisional Orrery values.
Phase 0 of D20. Research only: no production code, no constants committed.

## Inputs

- `docs/04-persistent-universe.md` §4 (the assumptions register) and §7 (what bots need).
- StarBreaker: `vendor/StarBreaker/crates/starbreaker-datacore` (`examples/query_showcase.rs` already queries
  `SCItemQuantumDriveParams.quantumFuelRequirement`, `jumpRange`, `params.spoolUpTime`), `starbreaker-3d`
  (`pipeline/seat_controls.rs`, `pipeline/vehicle.rs`, `socpak.rs`), `crates/scviewer-cli` (raw DataCore record
  queries), `crates/scviewer-core/src/thrusters.rs` (`SCItemThrusterParams` for VFX today).
- Prepared scenarios: `game/Config/Scenarios/c2_hangar.json` (CRUS_Starlifter_C2), `golem_showcase.json` (DRAK_Golem).

## Questions to answer, each with record path, field, unit and provenance

1. Ship flight: mass, centre of mass, inertia if present; per-thruster force, direction and group; flight-controller
   limits (SCM and boost speeds, linear and angular acceleration, angular rate limits); atmosphere and aerodynamic terms.
2. Quantum: drive speed and acceleration profile, spool, cooldown, fuel, range; how destinations and markers are recorded.
3. Frames: the system object-container tree; station and body positions, radii, rotation, gravity, atmosphere; landing
   areas and pads (`LandingArea` is skipped by the socpak reader today, `socpak.rs:1410`).
4. Which fields are missing, ambiguous or unit-unclear, and what that means for the slice.

## Deliverables

- `docs/pu/data-inventory.md`: the answers above, with values for three ships (C2, Golem and one more the data
  suggests), one station and one body; game-derived numbers in the document are allowed as citations of record
  values, not as constants for code.
- A recommendation of station, body and ships for the slice, with reasons; **the owner chooses**.
- Register review (input to the Phase 0 exit review, `docs/04-persistent-universe.md` §6): for each provisional Orrery value (1 mm, 1 mm/s, 60 Hz / 20 Hz, 128 m cells), what the data implies
  (for example the time a ship at SCM, boost and quantum speed takes to cross a 128 m cell). The owner expects the cell
  size to be the hardest fit; propose per-frame-kind or per-speed-band alternatives.

## Verification

Every value traces to a DataCore record or p4k path that a reviewer can query with the commands given in the document.
