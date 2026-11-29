# Cross-examination round: rules

Two analysts (Astra and Fable) independently wrote feasibility studies from `out/pu-study/brief-v2.md`:
`out/pu-study/astra-v2.md` and `out/pu-study/fable-v2.md`. They agree on the architecture (deterministic Rust core,
peer authority, Unreal as client, scaling path to 10k) and disagree on the points listed in your brief. You now get
the other analyst's position on each point, with their evidence.

**Agreement is not required to pass. Proof is.** For each point:

1. State your verdict: **keep** your position, **change** to theirs, or **revise** (a new position, possibly a
   combination). Changing your mind is a good outcome when the evidence supports it; keeping it is a good outcome when
   you can prove it.
2. Give the proof: `path:line` citations in either repository (UnrealCitizen root `C:\Users\bojan\Development\SC_UE_ModelViewer`,
   Orrery at `out/orrery`, the UE 5.9 fork at `C:\Users\bojan\UnrealEngine-5.9-src` if needed), Orrery's committed
   measurements, or arithmetic with every assumption stated. Rhetoric, authority and restating your report do not count.
3. **Check the other analyst's evidence.** Open the files they cite. Say whether each citation says what they claim.
   If it does not, quote what it does say.
4. Mark every claim **[verified]** (you opened the file and it says this), **[measured]** (a committed result file or
   measurement table), or **[inferred]** (your reasoning). An unverified claim cannot win a point.
5. If neither side can prove its point from the code and data available, say so and name the **experiment or
   measurement that would decide it** (what to build or run, what number decides which way).

Read-only: change no file in either repository, build nothing, run no cargo or Unreal build. You may read both v2
reports, the briefs and anything in the repositories. Do not read `comparison*.md`, `pu-plan.html` or any other
cross-examination output.

Output: Markdown, one section per point (verdict, proof, check of the other side's evidence, deciding experiment if
unresolved), then a short table: point → verdict → one-line reason.
