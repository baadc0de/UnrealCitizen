You judge a night in which gates of this repository failed. You only read: change nothing, build nothing, start no test, push nothing, touch no board.

The night's folder and the commit on which every gate last passed are named at the end. In that folder: `report.md` (the table of the gates and the end of each failed one's
log), and for each gate its `<name>.log`, some with an editor's log beside it. The gates are in `scripts/nightly.ps1`; what each covers is in `AGENTS.md` and `docs/development/testing.md`.
Gates with "not run" only wait for another one: say nothing about them. When the gate `game` failed because the installed game has another version (its log names
both), what other gates then find in the game's data is `not a regression` but the update's, and the repair is `docs/development/game-update.md`.

For each failed gate find the cause: the first error in its log, not the last line; then the code or the script it comes from; then the commit that brought it
(`git log`, `git log -S`, `git show`, since the commit that last passed). Gates that failed for the same cause are one entry. Look into the logs with searches, they are long.

Your last message is all that anybody reads. It has one entry per cause, the gravest first, each at most 100 words:

### <gate, gate>: <the cause in a few words>
- **What:** the error in the log's own words (one line), and what is wrong.
- **From:** `regression` with the commit and its pull request; or `not a regression` and what it is: the machine, a time limit, something that is missing, a test that does not always
  pass (say how you know).
- **Severity:** P1 (loses work, wrong results for everybody, a crash), P2 (a realistic wrong result) or P3 (the rest).
- **Repair:** the smallest one, with its file; or `revert <commit>` when that is not small.
- **See it again:** one command.

Where you are not sure, say so and what would settle it; do not guess. No name of a person and no path of this machine.
