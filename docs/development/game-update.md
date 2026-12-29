# When the game gets a new version

For the task that takes the project to a new version of Star Citizen. The version that the project is made for is in `scripts/game_pin.json` (branch, version, change, as the
installed game's `build_manifest.id` has them); only LIVE counts. The nightly run's gate `game` fails when the installed game is another one, and then the failures of the gates that
read the archive are the update's. The first task of this kind was PIPE-8 (4.10.2 to 5.0, 2026-12-29).

**Before the launcher updates**, when there is notice: `out/game-<version>/` has to hold what the new version is compared with. The list, the DataCore and the catalogue are there from the
update before. Copy the current exporter to `bin/scviewer.exe`, and let `scripts/game_update/fleet.py` export the whole catalogue (some hours, beside other work). Without it the old
version is gone: the launcher keeps none.

**After it:**

1. **The first look:** `bash scripts/game_update/first_look.sh out/game-<old version>`, some minutes: the archive's list, the structs of the DataCore that our code reads, and one of each kind
   (ship, hangar, box, weapon, contact pack) with the old exporter. A container, a DataCore or a chunk that our StarBreaker does not know shows here and is repaired there first.
2. **The ships:** `fleet.py` with a dozen of them that stand for the rest, and all that are new, then `python -I scripts/game_update/compare.py <old> <new> <report>`: which values,
   files and log lines are gone. A value that is gone for every ship is a format that has changed (in 5.0 the impulse responses); one that is gone for one ship is mostly the ship. The
   rest of the fleet can follow at night.
3. **The renderer:** `python scripts/verify_star_engine_render.py` against the installed game: constants, configuration and the hashes of the functions that we port. A new version of the
   shader cache shifts the numbers of the built-in names (`INSERTED` there, and StarBreaker's reader).
4. **The client's laws:** what a rule cites (`StarCitizen.exe <version> sub_…`) stays as it is until a value of the data asks for more: 5.0 set a planet's `t` to 0.5 where the rules had
   admitted only 0. The archive tests say so.
5. **The tests that read the archive:** `scripts/test.ps1 -Package scviewer-core -Profile archive -Pass '--run-ignored only --no-fail-fast'`. A number that the game has changed is changed in the
   test, with the old one beside it.
6. **The formats:** packages and levels are kept per version of the game, so they are all made anew by themselves; `CACHE_FORMAT_VERSION` and `FUCPrepared::StampFormat` move only when the exporter
   changed too.
7. **The pin** in `scripts/game_pin.json`, and the line in `AGENTS.md`. The nightly run then prepares every scenario from the new version.

What the documents say about an older version stays: a study names the version that it read.
