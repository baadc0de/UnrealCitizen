# WP-H1 — RPC harness and state log (hardening)

The running viewer is driven over a localhost HTTP/JSON API so that incremental scene changes (ships, cargo,
transfers, grids, camera) can be scripted and explored for stability, and it writes a state log that says when the
scene is idle and settled, so a driver continues as soon as it can instead of sleeping.

Code: `USCRpcSubsystem` (`Public/SCRpcSubsystem.h`, `Private/SCRpcSubsystem.cpp`; who may call it and how:
`Private/SCRpcPolicy.h`), the cargo side in `game/Source/UnrealCitizen/Private/Cargo/SCCargoRpc.cpp`, JSON helpers in
`Public/SCRpcJson.h`. Client: `viewer/scripts/rpc/SCRpc.psm1`; the exploratory driver `game/scripts/rpc/explore.ps1`.

## Switches

| Switch | Meaning |
|---|---|
| `-SCRpc` / `-SCRpc=<port>` | HTTP server on `127.0.0.1:<port>` (8770 by default). Turns the state log on. |
| `-SCStateLog` / `-SCStateLog=<path>` | State log without the server; default `Saved/Logs/SCState.ndjson`. |
| `-SCStateLogMaxMB=<n>` | Size at which the log rotates (64). |
| `-SCStateLogFiles=<n>` | Files kept: `SCState.ndjson`, `SCState.1.ndjson` … (4). The previous run's log becomes `.1` at start; when somebody is reading it (or one behind it), so that it cannot be moved, it is continued instead. A run that ended in the middle of moving them leaves `SCState.ndjson.rotating`, which the next one puts in its place. A log that cannot be written, because another session or process is writing it or somebody reads it without letting others write (.NET's `File.OpenRead`), is left alone, and the run has none (`RPC_STATE_LOG ... ok=0`). |
| `-SCStateLogHz=<n>` | State records per second while anything happens (2); one every 10 s once settled. |

| `-SCFfmpeg=<exe>` | ffmpeg for `/record` (default: `ffmpeg` on PATH). |

Built only for desktop targets that are not Shipping (`SC_WITH_RPC`); Shipping packages have neither.

**No window.** `Start-SCViewer` (SCRpc.psm1) launches with `-RenderOffScreen -unattended` (UE 5.9's `-AgentMode`, which
implied them, is not on ue6-main): the viewer renders off screen and answers modal dialogs with their default, so
nothing takes focus; screenshots and video still capture the viewport. `-Visible` shows the window instead. It also passes the ffmpeg it
finds (PATH, or a winget install) as `-SCFfmpeg`.

## Who may call it

The server runs console commands, quits the app and writes files, so it answers only this machine and never a web
page (VIEW-1; `SCRpcPolicy.h`, tests `SCBridge.Rpc.Policy` and `SCBridge.Rpc.Server`):

- The server pins its listener to 127.0.0.1: it puts `(Port=<port>,BindAddress=127.0.0.1)` in front of
  `[HTTPServer.Listeners] ListenerOverrides` in the running process's engine configuration, so neither
  `DefaultBindAddress` nor any other entry for the port decides the address. What else an entry for the port sets (TLS
  files, buffer sizes) is kept in the pin. Without the pin the server does not start (`RPC_SERVER not started`, an
  error). The entry is in the configuration only while the listener starts, and leaves no trace there: no later save writes it to
  the user's ini. The engine's HTTP server keeps what it read until a change of that section is announced; when somebody else
  announces one (a hotfix), the harness opens its port anew on its next tick, pinned again, and calls that wait for an answer at
  that moment lose their connection.
- The port is the harness's own. When another program has it on 127.0.0.1, or another module's listener of the engine's HTTP server
  has it open on whatever address, the harness does not start, and writes no state log: that listener stays where it is, with its callers. (A listener which
  another module has closed is opened, and closed again when it answers one of the harness's paths. What Windows lets stand side by
  side is not noticed: beside a program that listens on every address, 0.0.0.0, the harness starts, and callers of 127.0.0.1 reach the
  harness. Nor is a request preprocessor that another module has registered with a listener it then closed: the engine tells nobody whether there is one,
  and leaves it to the callers of its HTTP server to agree about ports. No module that either project loads registers one.) A process has one harness: that of a second play
  session of one editor does not start, whatever its port, and writes no state log; the first one goes on undisturbed. The port
  is closed when the session ends, also to callers that still wait for an answer; one that is open when a harness starts is therefore somebody
  else's. The engine has no call that removes a listener: a closed one of an ended session, or one that could not open its port (for want of
  its TLS files, say), stays registered, and when another module calls `StartAllListeners` it opens, without a route, where the ini has it. The
  harness then finds the port in use until the process ends.
- A request whose caller is not a loopback address, or is unknown, is refused as well (403).
- Routes that change state accept POST with a JSON body only; `/health`, `/state` and `/catalog` also answer GET.
  Anything else is refused with 405 and runs nothing. Every route an application registers (`SCRpcExtension.h`:
  `/cargo/*`, `/ship/*`, `/garage/*`, `/sim/*` ...) is a route that changes state, those that only read included.
- A request with an `Origin` header is refused (403): a browser sends it with every cross-origin POST. So is one
  whose `Host` header is not `127.0.0.1`, `localhost` or `[::1]` (a page whose name was re-pointed at this machine).
- A request with an `X-SC-Process` header is meant for the process with that id. Any other harness refuses it (409), whatever the route:
  the port can have come to it after the caller chose whom it calls.
- A refusal is logged (`RPC_REFUSED path=... code=...`) and written to the state log as `rpc_refused`.

`Invoke-SC` (SCRpc.psm1) posts JSON, and the scripts' only GET is `/health` while they wait for a start.

**One viewer to a port, for the scripts too.** `Start-SCViewer`, and `Start-SCProcess` for a package, start nothing when a process already
listens on the port, whether it answers or is still loading; when another one gets the port while theirs comes up, theirs is ended and
the other left alone. A viewer that does not come up in time is ended too. (The harness keeps what the engine ini sets for its port beside the address, TLS files too, but
the scripts speak plain HTTP: they cannot use a port that has them, and say so when they give up.) `Invoke-SC` calls the viewer that was started last (after a start
that failed, the one before it), and nobody else once that one has ended. A viewer that somebody else started is called only on purpose,
after `Set-SCRpcPort <port>`: nobody has the default port by right. It is then the process that has the port at that moment, as long as it
lives (when nobody has it yet, the first one that a later call finds there; until then nothing is sent; nor when Windows does not let the session hold the one that has it, another user's or one with more rights: then nobody is called until the port is chosen again). Before each request `Invoke-SC` asks Windows whether that process
still has the port, and sends nothing when it has not. It also names the process in the request (`X-SC-Process`), because the port can change hands in between: another viewer
does nothing for it then (a package built before that header does not look at it). The scripts that attach (`c2-*`, `interaction-feedback`, `garage`, `ship-link`,
`render_check`) do that with their `-Port`. Without either `Invoke-SC` sends nothing and answers `ok: false`. `Stop-SCViewer` sends `/quit` to
the port its process was started with, and only when Windows says that this one has the port; it ends nothing but that
process (and the game that a package's bootstrap executable started, also when only the bootstrap has ended), and leaves the port that
`Invoke-SC` calls as its caller has set it.

## Idle and settled

- **Idle**: nothing loads (ship, environment, archive, player body), no vehicle instance is spawning, no box package is loading, the
  cargo scenario has been placed, no job is active, no grid is extending or retracting, every drone is docked, no box
  is off its grid, and no RPC answer is pending (waits aside). The causes are the `reasons` keys: `loading`,
  `vehicle_spawning`, `environment`, `archive`, `player_kit`, `cargo_packages`, `cargo_scenario`, `cargo_jobs`,
  `cargo_grid_access`, `cargo_drones`, `cargo_boxes_moving`, `cargo_boxes_settling` (loose boxes falling or coming to rest, WP-K2), `planet`, `rpc:<path>`.
- **Settled**: idle, and for 0.5 s nothing has moved faster than 1 cm/s (simulated boxes, drones, vehicles, the
  first-person pawn) and nothing is left to stream or compile (`unsettled` keys: `moving`, `camera` (it moved more than 0.5 cm or 0.05° in the last frame), `streaming`, `shaders`,
  `assets`). Screenshots after a settled wait show the final scene.

## API

Every route takes `POST` with a JSON object as its body (or no body); `/health`, `/state` and `/catalog` also take
`GET`, whose `?key=value` query parameters are read as string fields (a POST's query string is ignored). Answers are
JSON objects with `ok` (HTTP 200) or `ok: false` and `error` (HTTP 400; 403, 405 and 409 for a refused request, see
"Who may call it"). Positions are world metres, rotations `[pitch, yaw, roll]` degrees, forces newtons.

| Route | Body | Answer |
|---|---|---|
| `/health` | | `port`, `pid`, `log`, `idle`, `settled`, `reasons`, `anomalies_total`, `frame` |
| `/state` | | The state record (below) |
| `/catalog` | | Box `packages` (entity, state, scu, mass, size), stored `commodities`, `environments` |
| `/wait` | `until`: `idle` \| `settled` \| `job` (+ `job`) \| `lift_idle` (+ `lift`, default every lift; WP-P5; WP-N5b: no lift grant pending or held, no lift release undecided), `timeout_s` (120), `min_s` | Answers once the condition holds on a frame after the request: `waited_s`, `reasons`, `unsettled`, `anomalies` (`lift_idle`: and `lifts[]`); `ok: false` on timeout |
| `/mark` | `note` | Writes a `mark` record (a driver's step marker) |
| `/console` | `cmd` | Runs a console command; `lines`: what it logged (verification hooks: `sc.Cargo.LoseDrone busy`, `sc.Cargo.Interrupt [job]`) |
| `/animation` (viewer) | `op`: `open`, `back`, `state`, `list`, `filter` (+ `query`), `select` (+ `clip` index, optional `add`), `play`, `pause`, `stop`, `first`, `last`, `reset`, `seek` (+ frame `value`), `step` (+ `value` ±1), `loop` (+ `value` 0 once, 1 loop, 2 ping-pong), `speed` (+ `value` 0.25–2), `skeleton` (+ bool `show`) | The panel's controls and selection. `list` also returns the loaded catalogue with playable indices. |
| `/load`, `/unload` | `entity` | Loads / unloads the main vehicle (instance 0) |
| `/environment` | `folder` | Sets the hangar (object container path) |
| `/ship/spawn` | `entity` (`loaded`), `x_m`, `y_m`, [`z_m`], [`yaw`]; or none of them: free floor beside the ship; `wait` | `id`; with `wait`, answers when the instance is ready or returns its refusal, such as a vehicle or solid geometry overlapping the requested pose |
| `/ship/state` | — | `ship.pairings`, `ship.doors`, `ship.lights`; also present in `/state` and the state log |
| `/ship/door` | `ship` (instance id, default 0), `door` id or `group` name, `action` (open/close/lock/unlock), optional `as` actor and `local` | Per-door `pending` / refusal. `local: true` uses the actual first-person location for owner egress. In UnrealCitizen an order waits one round trip for its door grant (WP-N5b): `pending` covers that wait, and `/ship/state` doors carry `grant_pending`. |
| `/ship/secure` | `ship`, optional `as` actor | Close exterior doors and lock after playback. Per-door outcomes. |
| `/ship/lights` | `ship`, `group` id or `all: true`, `mode` (authored state or `toggle` for all), optional `as` actor | Apply through each group's interaction. All-group orders report skipped ids. |
| `/ship/locate` | `ship` | Toggles the paired ship's world marker and returns `locating`. |
| `/ship/despawn` | `id` | Removes an extra instance (its grids, boxes, docks and drones go; jobs touching them fail) |
| `/garage/fleet` | Optional `entity` filter | `garage.fleet` with vehicle catalogue entries, placement state, progress and live paint |
| `/garage/retrieve` | `entity`, optional `at` (`bay` or `floor`) and `confirm_store` | Starts retrieval. If the bay holds a paired ship, returns its `occupant` and asks for `confirm_store`. WP-N5b: `grant_pending` while the fleet, bay and occupant grants are requested; the row is `Retrieving` meanwhile, and a denial lands in its `reason` (`This ship is out in another session`, `The bay is reserved in another session`). A row out with another actor is `Unavailable` with `held_by`. |
| `/garage/store` | `ship` instance id | Removes the paired ship if no player or cargo transfer depends on it. |
| `/garage/paint` | `ship` or `entity`, `paint` palette id or `default` | Applies and remembers the chosen paint for the retrieved ship. |
| `/cargo/package` | `entity` | Answers when the box entity's package is exported and imported |
| `/cargo/spawn` | `grid` (id or selector: `ship`, `elevator`, label text), `entity`, `count`, `commodity`, `label`, `owner`; or loose (WP-K2): `at` ([x, y, z] m, `yaw`) or `random` (`seed`: free floor spots near the ship with room above for a pick) | `boxes`: ids placed (best fit); `warning` when not all fit. Waits for the package. Loose boxes fall, come to rest and join or found a beacon. |
| `/cargo/remove` | `box` \| `grid` \| `all`, `force` | `removed`, `refused`. A box a job holds is refused unless `force`: that job is abandoned (drones let go and fly home) and its boxes in the air go too. |
| `/cargo/dock` | `grid`, `drones` | A drone dock on the grid |
| `/cargo/transfer` | `from`, `to` (selectors: grids, or for `from` a beacon id or name, `beacon` / `loose` for all), `commodity`, `scu`, `owner`, `preview` | `job` (or `error`), `planned_scu`, `moves`, `refusals` |
| `/cargo/cancel` | `job` | |
| `/cargo/access` | `grid`, `open` | Extends / retracts a grid's mechanism |
| `/camera` | `mode` (`fly`, `orbit`, `first`); `at` + `look_at` or `rot` (a pose: the fly camera unless `mode` says otherwise); or `focus`: vehicle id or `all` (the orbit camera frames it) | `mode` |
| `/screenshot` | `name` or `path`, `ui`, `quality`, `settle_frames` | Answers when the PNG is written: `path`, `bytes` (directory: `-SCShotDir` or `Saved/Screenshots/rpc`). Taken at picture quality: reflections lit at the hit, MegaLights at full resolution (`SCLook::FPictureQuality`), after `settle_frames` frames (64) when that changes the session's settings. `quality: 'session'` takes the picture as the session runs, without that wait (8 frames where dynamic resolution was changing the resolution): for comparing settings and for a moment of a movement. One at a time: a second request is refused |
| `/render` | Fixed-step camera path, dimensions, output formats and frame count, or `action: status` | Frame sequence, per-frame camera and timing sidecar, optional encode. See [WP-H2](WP-H2-offline-render.md). |
| `/record` | `action`: `start` (`name` or `path`, `fps` 30, `max_s` 300, `width`, `keep_frames`) \| `stop` \| `status` | 8-bit preview video (`source_format` identifies the viewport texture): frames grabbed off the back buffer (no stall), JPEGs written off the game thread with their capture times, encoded by a hidden ffmpeg to H.264 MP4 that plays in real time. `stop` answers when the file is written: `path`, `frames`, `dropped`, `seconds`, `bytes`. `max_s` is capped at 4 h; a recording still running when the app closes is finished (encoded) during shutdown. Directory: `-SCShotDir` or `Saved/Videos/rpc`. ffmpeg: `-SCFfmpeg=<exe>` or on PATH; without it the frames and their timing list are kept. |
| `/walkspike/start` | WP-N4 spike (UnrealCitizen, refused unless `uc.WalkSpike.Enable` 1 or `-UCWalkSpike`): `mode` (`control` \| `control_terrain` \| `space` \| `terrain`), `seconds`, `label`, `out`, `waypoints` (`x,y[,r][,j];…` ship-relative cm), `floor`, `shots`, `burst`, `burst_ticks`, `fps` (60; 0 real time), `seed`, `terrain_collision` (1/0/true/false), `terrain_n`, `t0`, `freeze_step`, `shot_ticks` (`first-last`), `inject` (`transform|order@<tick>`) | Spawns the TEST FIXTURE (a synthetic universe under a moving root, the ship held still) and starts the run; `walk_spike` status. `/wait until=walk_spike_done` (+ `label`) answers with the run's summary. See `viewer/verification/WP-N4.md`. |
| `/walkspike/stop`, `/walkspike/status` | — | Ends the run (results written) / its status; the state record carries `walk_spike` while one runs |
| `/sim/state` | WP-N1b (UnrealCitizen): the game instance's ucsim session | `generation`, `epoch`, `revision`, `serial`, `tick`, `state_hash`, `event_watermark`, `bodies` (entity, x_mm, vx_mm_s, seat_owner, sample_tick), `status` (uc_status), `pose` (the local pawn's frame-relative sample, mm), `process` (live_sessions, threads, ucsim_threads, used / peak MB), `schedule` (uc_schedule: sealed / next tick, next deadline, origin, debt resets), `requests_retained`, `torn`, `resyncs`, `terminal_error`, `build`. The state record carries `sim` (epoch, tick, serial, state_hash, torn, resyncs); anomalies `sim_torn_view`, `sim_terminal_error` |
| `/sim/submit` | `kind` (`thrust` \| `claim` \| `release`), `entity` (`"1"` \| `"2"`: ids are decimal strings, WP-F1), `delta` (mm/s, thrust), `target_tick` (default: the next tick that cannot be sealed) | The admission receipt: `request_id`, `generation`, `admission` (`accepted`, `late`, `stale`, …), `admission_tick`, `admitted_ns`, `target_tick` (default: from uc_schedule; a late admission is retargeted at most twice, before any later command of the actor); `uc_submit returned busy` while the actor has an older command kept from a busy frame (no id is taken); `ok: false` unless accepted; `uc_submit returned history_full` when the request history holds only unresolved requests |
| `/sim/wait` | `request` (+ `entity`) or `tick`, `timeout_s` (10) | The request is pinned (not evicted) until this answers. Answers when the request's terminal receipt (`terminal`: `applied`, `granted`, `denied`, `superseded`, …, `terminal_tick`) or the tick has been latched: `waited_ms`, `tick`, `state_hash`; `ok: false` if the session was restarted meanwhile (generation), or with `terminal: outcome_unknown` when the receipt fell out of the publication history (a resync) |
| `/sim/driver` | `on` | The Scheduling gate's input driver: one thrust sample per tick for body 1 |
| `/sim/stall` | `ms`, `count`, `every_s` | Game-thread-only stalls (a sleep on the core ticker) |
| `/sim/metrics` | `action`: `reset` \| report | Since the reset: p50/p95/p99/max of `tick_lateness_ms`, `send_interval_ms`, `bridge_ms` (game-thread cost per frame), `latch_ms`, `sample_ms`, `frame_ms`, `input_to_admission_ms`, `input_to_publication_ms`, `input_to_latch_ms`, `input_to_frame_end_ms`, `stall_ms`; `counts`, `dispositions`. See `viewer/verification/WP-N1.md` |
| `/sim/debug` | `on`, `at` ([x, y, z] m), `scale` | The toy bodies drawn from the latched publications (interpolated at display time) |
| `/sim/restart` | — | Destroys and recreates the session (lifetime checks) |
| `/sim/corpus` | `dir` (default: `ucsim-corpus` beside the binaries) | The WP-N2 / WP-N5 replay corpus through ucsim.dll: `pass`, `lines` (uc-bot's format), `errors`, `perturbed`, `cases`, `ticks`, `build`. `game/scripts/rpc/sim-corpus.ps1` compares them with uc-bot |
| `/grants/state` | WP-N5b (UnrealCitizen): the game instance's arbiter | `actor`, `registrar` (token), `registrar_users`, `tick`, `pose_epoch`, `queued`, `in_flight`, `counts` (submitted, admitted, granted, denied, duplicate_terminals, busy, full, invalid, dropped_acks, retried_same, retried_differ, renewals, renew_denied, lost, pose_samples, pose_granted, stale_samples_dropped, stale_samples_denied, remote_doors, seats_registered, superseded, abandoned, unknown, release_retries, remote_lifts, open_failures, registrar_releases, releases_not_held, session_failures), `open`, `failed` (the session did not open: fail closed), `held` (kind, id, epoch, expires), `recent` (the last 64 decided requests: id, kind, resource, op, epoch, admission_tick, due_tick, terminal, terminal_epoch, effective_tick, terminals, submits, drop_ack, latency_ms), `seat` (the first person's seat grant: held, seat, pilot, pose_epoch, flight_ship, flight_epoch, claims, denials, losses, focused). The state record carries `grants` (actor, tick, granted, denied, duplicate_terminals); anomalies `grant_duplicate_terminal`, `grant_session_failed` |
| `/grants/view` | `kind` (`seat` \| `door` \| `pad` \| `garage` \| `lift`), `id` (16 hex digits) | The registrar's view of the resource and this actor's pose: tick, holder, epoch, expires, value, seat, pose_epoch, movement, x_mm |
| `/grants/keys` | optional `entity` | The scene's persistent ids as this game instance derives them: `fleet` (for `entity`), `bay`, `ships` (instance, entity, ship, doors) |
| `/grants/submit` | `kind`, `id`, `op` (`claim` \| `release` \| `use` \| `renew` \| `set`), optional `epoch` (default: observed), `value`, `wait` | A raw request (tests, e.g. an old-epoch command after a handoff): `request_id`, `admitted`, `admission_tick`, `due_tick`, `terminal`, `terminal_epoch`, `effective_tick`, `holder`; with `wait` the answer waits for the terminal (10 s) |
| `/grants/drop_ack` | `count` (1) | The next admissions are treated as lost and the same command is retried (the gate's dropped acknowledgement) |
| `/planet/load` | WP-W9 J2/L/M (UnrealCitizen, refused unless `uc.Planet.Enable` 1 or `-UCPlanet`): `radius_m` (or `body` object/id), `seed`, `pieces` folder (or `corpus: true`), `relief` (0..1), optional `sea_m`/`sea_mm`, `draw_sea`, `threads`, `cache` (`"none"` to disable), `airless`, `plain_workers`, `nanite_workers`, `check_launch_settings` | Reads back WP-W9 §5.4 launch settings (`r.Nanite.Streaming.NumInitialRootPages`, `r.Nanite.MaxNodes`, `r.Shadow.Virtual.MaxPhysicalPages`) and refuses in one line when missing in rendering runs; answers at once while the bake runs and returns planet status (`phase`, `progress`, `tiles_*`, `digests`, `handles`) |
| `/planet/status` | — | `loaded`, `phase` (`none` \| `maps` \| `orbit` \| `ready` \| `failed` \| `cancelled`), `progress`, `tiles_wanted`, `tiles_drawn`, `tiles_drawn_plain`, `tiles_drawn_nanite`, `plain_share`, `plain_share_mean`, `tiles_built`, `tiles_waiting`, `tiles_failed` (given up after back-off), `plain_rate_tiles_s`, `nanite_rate_tiles_s`, `camera_speed_mps`, `finest_allowed_level`, `queues` (`plain_requests`, `plain_in_flight`, `plain_pending_install`, `nanite_queued`, `nanite_in_flight`, `nanite_pending_install`, `nanite_workers`, `nanite_dropped_unwanted`, `nanite_skipped_short_life`, `install_refusals`, `nanite_pages_used`, `nanite_meshes_released`), `pipelines_warm`, `active_swaps`, `double_draw_frames`, `double_draw_max_frames`, `holes_seen`, `level_jump_violations`, `late_tiles`, `late_tiles_pending`, `max_request_to_draw_ms`, `mean_request_to_draw_ms`, `gt_ms_per_tile`, `gt_ms_per_plain_tile`, `gt_ms_per_nanite_tile`, `gt_install_worst_tick_ms`, `gt_install_worst_tile_ms`, `plain_build_ms_mean`, `nanite_build_ms_mean`, `launch_settings`, `overflow_count`, `overflow_warnings`, `leg_playing`, `leg_time_s`, `leg_end_s`, `ground_material` (`none` \| `pending` \| `planet_ground_body` \| `planet_ground` \| `fallback`), `orbit_maps_matched`, `settled`, `min_height_m`, `max_height_m`, `digests` (`pieces`, `map`, `orbit_key`, `generator_version`), `camera`, `sun`, `first_full_s`, `frame_ms`, `handles` |
| `/planet/pose` | `lat`/`latitude`, `lon`/`longitude`, `height`/`altitude_m`, `heading`, `pitch`, `roll`, optional `fov`, or `leg` + `t` (evaluated through `UCPlanet::PoseAt`); `play` (real-time leg playback), `linear` (constant-speed interpolation), `reset_stats`, `wait` (bool), `timeout_s` | Moves or flies the planet camera; with `wait: true`, answers for its own load and pose once settled (or once `play` finishes) with `waited_s`, or refuses in one line if superseded by a newer pose, unloaded, or replaced by a new load |
| `/planet/sun` | `elevation`/`elevation_deg`, `azimuth`/`azimuth_deg` (at current pose), or body-frame `direction` `[x, y, z]`, optional `lux` and `airless` | Updates the planet sun and atmosphere; returns planet status |
| `/planet/unload` | — | Cancels bake/workers, closes the planet handle, frees all tiles and restores the world/sky/camera (`loaded: false`, `handles: 0`) |
| `/quit` | `code` | Exits |

## State log (NDJSON)

One JSON object per line; every record has `ev`, `t` (world seconds), `wall` (UTC ISO 8601) and `frame`.

| `ev` | Fields |
|---|---|
| `start` / `stop` | `cmd`, `pid`, `port` |
| `idle` / `busy` / `activity` | `reasons` (activity: the busy reasons changed) |
| `settled` / `unsettled` | `idle_for_s` / `why` |
| `state` | `idle`, `settled`, `reasons`, `unsettled`, `frame_ms`, `speed_ms`, `world` (map; id `<name>#<object index>.<serial>`: changes with every world, a travel to the same map included, since the serial number is never reused), `anomalies`, `load` (entity, pending, phase, archive, environment: the request, environment_ready: that hangar loaded, space), `vehicles` (id, entity, state, pos, rot, error), `camera` (mode, pos, rot), `cargo`: `grids` (id, kind, vehicle, owner, group, label, access, used / reserved / capacity SCU, boxes, pos), `boxes` (id, entity, scu, commodity, owner, state, grid, job, actor, pos, rot, sim, vel, ang_vel, slot_err_cm), `drones` (id, state, owner, dock, job, move, carrying, pos, vel, beam_force_n, beam_rest_m, beam_len_m, blocked, in_move), `docks`, `beacons` (id, name, origin, origin_label, owner, scu, boxes, pos, accepts_drops), `jobs` (id, state, owner, moves, moves_done, summary, reason, age_s); boxes also carry `beacon` and `origin` |
| `rpc` / `rpc_done` | `id`, `path`, `body` / `ok`, `ms`, `error` |
| `rpc_refused` | `path`, `code` (403, 405, 409), `error`: a request that was not allowed and ran nothing |
| `log` | `level`, `cat`, `msg`: warnings, errors, and job / scene lines (`CARGO_JOB`, `CARGO_DRONE_OVERLAP`, `VEHICLE_`, …) |
| `anomaly` / `anomaly_cleared` | `key`: `nan:<kind>:<id>`, `fell:<kind>:<id>` (below −10 m), `box_no_actor`, `box_off_slot` (a stored box > 5 cm from its slot), `box_simulated_on_grid`, `box_stored_without_grid`, `box_reserved_nowhere`, `box_unbeaconed` (loose and at rest but in no beacon), `drone_orphaned` (out of its bay in no move that has not ended) |
| `mark` | `note` |

## Exploratory testing

`explore.ps1 -Scenario <c2_hangar|hull_a_hangar|hull_a_multi> -Steps N -Seed S` starts the viewer, waits until the
scenario settles, then picks seeded random actions among those that make sense in the current state (ship spawn /
despawn, cargo spawn / remove, loose boxes put down at random reachable spots and carried from their beacons, removal of a box in the air, a load in flight interrupted or left with too few drones, transfer, cancel, grid access); about half are followed by
a settled wait, the rest run back to back. After each step it checks that the viewer is alive and answering, and logs
the step to `steps.ndjson`; at the end it requires the scene to settle with no active job, no drone away and no
anomaly, every loose box in a beacon and every beacon's members loose, and reads the game log for crashes and ensures (it counts re-targeted loads and boxes let down). Output: `out/h1/explore-…/report.json`, `steps.ndjson`,
the state log, screenshots.
