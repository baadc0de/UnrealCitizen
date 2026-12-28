# WP-D1 — Docs upkeep and upstream PRs

**Agent:** Opus 5.5. **Depends on:** WP-R2, WP-R3 landed. **Build lock:** no.

## Goal
Keep this repo's docs truthful and push submodule patches upstream so we stop
carrying them.

## Tasks
- For each `scviewer/*` branch in `vendor/StarBreaker`: squash to a reviewable
  commit series following `vendor/StarBreaker/AGENTS.md` (no trailers, `//!`
  headers, tests first), open a PR on `diogotr7/StarBreaker` from the fork that is
  the submodule's `origin` (`baadc0de/StarBreaker`), link it in
  `docs/01-starbreaker-analysis.md` under a new "Upstream status" table.
- Update `docs/02-implementation-plan.md` milestone table with actual dates and
  any decision changes; record every decision reversal with the reason.
- Keep `docs/03-unreal-export-design.md` in sync with what WP-U1..U3 actually built
  (the "open questions" section must end up answered).
- User guide: done (`docs/viewer/USER_GUIDE.md`, WP-S1).

## The StarBreaker sync: an agent's task

One agent keeps the fork `baadc0de/StarBreaker` level with `diogotr7/StarBreaker` in both directions. The owner's choice
for it (2026-12-27) is Codex Sol with high effort. It works in a clone of this repository that is its own, never in a
checkout that somebody uses, and starts from this section and a note with the facts of the day:

```
codex exec -m gpt-6.2-sol -c model_reasoning_effort=high --approve-for-me -o <report> - < <note>
```

It is a task for judgement, not for a script: read what upstream did and why before deciding anything.

### Stage 1: upstream's changes come to us

1. **Compare.** What upstream has and we do not, and the reverse, by change, not by commit: a squash merge of ours upstream
   has another hash and the same content. When upstream's squash and the commit that it was made from have the same tree,
   record it as merged first (`git merge -s ours <squash>`), so that git compares from there.
2. **Merge**, on a new branch `scviewer/upstream-<date>` from the pin. Never a rebase, never a forced push: the pins of
   older commits must stay reachable.
3. **Decide each overlap by what the change is for.** That holds for every file that both sides changed, also where git
   reports no conflict.
   - Upstream has its own solution for something of ours: take upstream's and move our side to it. Keep ours only where the
     game's data show that it is more right, and say with which data.
   - The two do different things: both stay, and both are tested.
   - Upstream deleted or replaced what we had changed: bring the purpose of our change to the replacement, or drop it with
     the reason.
   - Upstream switched on something that costs our exports time or space and that we do not read: an export option whose
     default is upstream's behaviour, off for us. Say what it cost, and what we could use it for.
4. **Our side follows**: the crates of this repository that use StarBreaker, and the importer where a field, a path or a
   name of the export contract changed.
5. **Check.** Upstream's own test commands; `scripts/test.ps1` for our crates; and the same exports before and after (a
   small ship, a large one with an interior, a hangar, the female and male player kits, the audio). Compare package
   paths and asset hashes as well as the structure of the JSON. Explain differences where the evidence allows it
   and record each unexplained difference as an open point with its witness.
   For an exporter option's cost, compare two exports from the same merged binary with that option off and on. Use the
   same archive and importer settings, with caching disabled and separate output roots. Keep the pre-merge binary as
   evidence for regressions. For Blender's stub suite, use the Python version and dependencies from upstream CI
   with UTF-8 enabled. Keep scratch fixtures and locally provisioned tools such as `jq` under the sync's output directory.
6. **Record and publish.** Keep the overlap decisions, test results and export comparison under `out/sync/`.
   Push the tested StarBreaker branch to the fork and commit its pin and the consumer changes in this repository.
   The handoff identifies any Unreal checks the owner still needs to run.

### Stage 2: our changes go upstream

1. **What is left** is the difference between upstream's `main` and the merged branch, not our list of commits. Divide it into
   subjects that a stranger can review one at a time, each on a branch from upstream's `main` that builds and passes its
   tests alone. Where one needs another, say so in both. Prefer few and whole over many and tangled.
2. **Generalise.** Nothing in it may be about our viewer or our game: no names of our projects or work packages, no rule that
   only our reader needs, no value or asset name in the code. What only we need becomes an export option that is off, or
   stays here. Where the Blender add-on, the command line or the MCP server can use it, they do. The export contract says it.
3. **Upstream's rules** (`AGENTS.md` and `docs/agents/` there) hold: test first, `//!` headers, small files, no trailers in
   commits, no personal names, no paths of one machine, no content of the game (textures, meshes, sounds, decoded shaders).
   Each fixture's origin is stated.
4. **The text of a pull request** says what was wrong or missing, how the game does it and how that is known, what changes
   for those who use the export, and what was run. It is written for the people there.
5. A pull request is opened when another model has reviewed it, and is entered in "Upstream status"
   (`docs/01-starbreaker-analysis.md`). Comments there are answered; what upstream does not want stays on our branch, and the
   table says so.

### Limits

- It pushes new branches to our fork only, opens pull requests only in stage 2, and merges none.
- It changes no other checkout, no settings of the machine, and deletes nothing outside its clone.
- At most two cargo builds at a time on the machine (`AGENTS.md`, "Building"), none while the nightly run is going.
- It stops and asks when a choice takes something away that we use, when upstream's licence changed, or when it would have to
  publish something whose origin is not clear. New working rules of upstream are no such case: they are followed for work that
  goes there. A question about one part does not stop the others.

## Done criteria
- PR links recorded; submodule pointer moves to an upstream commit once merged.
- No doc references a file or command that does not exist (grep-check script in
  `scripts/check_docs.py`).
