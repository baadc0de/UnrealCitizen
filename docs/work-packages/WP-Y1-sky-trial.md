# WP-Y1: the sky trial

The owner accepted the Run 6 shape on 2026-12-31. This brief records the work on `wp/Y1-sky-trial`. The trial scene and its launcher live on that branch. Outdoors uses the shared sky in step 2 of [Sky and weather](../07-sky-and-weather.md).

Steps 0 and 1 of [`docs/07-sky-and-weather.md`](../07-sky-and-weather.md) (section 12). Branch `wp/Y1-sky-trial`, board #3. It waits for nothing. The viewer's
"Outdoors" (step 2) is not released before its clouds are ready, so its release waits for this trial.
**[P]** read in a source; **[C]** calculated; **[A]** assumed.

## 1. The questions

**Step 0:** what does a turning sun cost in the valley? It takes from the same 16.7 ms as every cloud, and the shadow cache never helps it. Measured on 2026-12-30 without bones: docs/07 §10. The sun turns in steps.

**Step 1:** decision S5 of the architecture takes the engine's SkyAtmosphere at all scales and its VolumetricCloud from the ground up to a handover height. Three things can overturn it:

1. **Steps.** The cloud ray has even steps from the eye to the horizon: path / samples, 96 samples by default, 768 at most [P `VolumetricCloud.usf:681-692`, `VolumetricCloudRendering.cpp:1775`]. Level at 6 km inside a layer of 2 to 10 km that is 935 m a step, or 117 m at eight times the samples [C]. Does flight between clouds read as cloud, and at which cost? The rows are 1.5 ms on the RTX 4090 and 2.5 ms on the RTX 3080 [A].
2. **Smear.** Clouds write no motion vectors, and their history is reprojected by depth only [P `VolumetricRenderTarget.usf:295-315`]. At 1,200 m/s the history of mode 0 spans 80 m at 60 fps and 160 m at 30 fps [C].
3. **Height.** Clouds vanish when the layer is entered farther away than `TracingStartMaxDistance`, 350 km by default [P `VolumetricCloud.usf:552`], and a ray at the limb is 311 km long [C]. From which height on is the shell needed?

It builds nothing that stays, except the settings it finds.

## 2. Step 0: the turning sun, first

- `game/scripts/rpc/valley-load.ps1` on a prepared valley, variants `base` (the sun turns) and `sun-rest`: all five legs at 1080p, twice each; the standing legs once at 2160p. If no valley is prepared on the machine, prepare the one scenario it needs.
- Then three new variants of that tool that end all plants at 2 km, 1 km and 500 m (`plants-2km`, `plants-1km`, `plants-500m`), sun turning, on the standing legs at 1080p; and `sun-steps`, a sun that turns 0.1° at a time.
- Report: whole frame and shadow depths, median and p99, turning against at rest, and what each tree distance saves. The plants on `main` have no bones; the same runs are repeated when that branch is merged, by whoever merges it.
- **Hand this over before step 1 is finished.** More than 1.75 ms extra (all that is left in the forest with boned plants and the sky in rain [C]) goes to the owner at once.

## 3. Step 1: what to build, and where

Viewer project, `viewer/Source/SCViewer/SkyTrial/`, with routes `/sky/run`, `/sky/stop`, `/sky/status` enabled by `-SCSkyTrial`. The trial builds its scene at run time and hides the studio in the viewer's startup map. The ordinary viewer has no trial UI or routes. Use the viewer because it can be packaged for a second PC.

| Piece | Content |
|---|---|
| Planet | radius 1,000 km, centre at (0, 0, −1,000 km): the pole is under the origin, where the engine's +Z habits are right. SkyAtmosphere with the planet centre at the component; air about 60 km high [A] |
| Ground | the true sphere, made at run time: a fine grid within 50 km, coarse for the rest; grey with a 1 km checker, so speed reads in the video. Three cones of 6, 8 and 10 km near the path: mountains that stand in the cloud |
| Light | one directional light, 100,000 lux, per-pixel air transmittance on, cloud shadows on; it turns at the rate of a 7 h day (0.0143°/s [C]) in height, not only in yaw. A live sky light at the camera |
| Cloud layer | one VolumetricCloud in two shells: **high**, 2 to 10 km, and **ground**, 0 to 12 km, which the design wants for rain shafts and distant mist. Per-sample sun transmittance on. `TracingStartMaxDistance` and `TracingMaxDistance` from the altitude each frame. Cloud shadow map: half-width 30 km below 1 km of altitude, 60 km from there to the layer's top, off above; the snap length to match |
| Material | the stand-in map supplies cover, base and top for all clouds. Overlapping weather cells form the towers and leave 700 m between their footprints. A height profile brings in density over 200 m and tapers the tops. The tileable 128³ Perlin and cellular field shapes density at 4.7 km, with erosion at 1.3 km and 330 m. A cover and height test rejects empty samples. The density model follows [Schneider 2015](https://advances.realtimerendering.com/s2015/The%20Real-time%20Volumetric%20Cloudscapes%20of%20Horizon%20-%20Zero%20Dawn%20-%20ARTR.pdf) and [Schneider and Vos 2017](https://d3d3g8mu99pzk9.cloudfront.net/AndrewSchneider/Nubis-Authoring-Realtime-Volumetric-Cloudscapes-with-the-Decima-Engine-Final.pdf) |
| Stand-in map | one texture from a fixed seed with a detailed polar tile and a coarse projection of the north hemisphere. It holds the clear band, broken cloud, the closed deck and three storm discs. The material draws the towers in the detailed tile |
| A ship | one ship the viewer already loads from the local cache, for the RTX 4090 runs of B and C. Place the ship 300 m ahead of the outside camera to see the cloud cut against the hull. Place the inside camera at the pilot's eye and in a hold with a window or an open door. The run for a second PC has no ship |

Settings to start from [P, the engine's defaults and cvars]: `r.VolumetricRenderTarget.Mode` 0; `r.VolumetricCloud.HighQualityAerialPerspective` 1 above 5 km; the aerial perspective depth raised with altitude above 5 km; `r.Shadow.Virtual.Cache.ForceInvalidateDirectional` 1, which is the dear case, a frame after a step of the sun. Inside view: `TracingStartDistanceFromCamera` = the ship's radius; without it cloud fills the cabin [P `VolumetricCloud.usf:681-683`]. One picture with 0 shows the difference.

## 4. The legs

Each leg is a fixed camera path from a fixed seed, 30 s long, replayed exactly.

| Leg | Path | Looks for |
|---|---|---|
| A Foot | standing at 2 m under broken cloud, then walking pace for 100 m; the sun low, then high | cloud shadows moving over the ground, their edges, the sky capture following |
| B Low | 1,200 m/s at 200 m, straight for 36 km, from clear into the closed deck and under a storm | cost under cloud; shadow map snapping and stale shadows |
| C Through | 1,200 m/s: climb through the deck, skim 100 m over the tops, pass between the towers at 300 m, pass a cone at 500 m, turn 90° in 3 s inside cloud; outside view, then the pilot's eye | coarse steps, smear, noise; the cut against cone and hull; a cabin free of cloud |
| D High | 40 km up, 1,200 m/s, looking ahead and down | the deck to the horizon; air on far cloud |
| E Orbit | 300, 1,000 and 3,000 km up: straight down, to the limb, and with the sun at the horizon of the place below. The whole disc fits a 90° view from 1,040 km on [C] | clouds present to the limb, streaks, the cost of the disc |
| F Slow | 30 seconds at 100 m/s centred on C's tower pass | the reference for C |

## 5. What to measure, and how

In four rounds, each with the best setting of the one before. RTX 4090, 1080p, DLAA and TSR where it says so.

1. **Steps.** Legs A to E, mode 0, both shells: `ViewSampleCountScale` 1, 2, 4, 8, and 4 with `TracingMaxDistance` 40 km. `r.VolumetricCloud.StepSizeOnZeroConservativeDensity` 1, 2, 4 on leg C. Each row of the table: samples, longest step in metres, ms, and a still. Mark the lowest row that still reads as cloud.
2. **Smear.** Legs C and F with DLAA and with TSR, uncapped at 60 and capped to 30 fps: mode 0; mode 1; mode 0 with `r.VolumetricRenderTarget.MinimumDistanceKmToEnableReprojection` 4; and the same at 1,000, which is mode 0 without history [P `VolumetricRenderTarget.usf:311-313, 514-521`]: look there for a wobble. One run each with `.MinimumDistanceKmToDisableDisoclusion` 0 and `.ReprojectionBoxConstraint` 1.
3. **Shadow map.** Legs A and B at 512, 1024 and 2048 texels: ms and a still of an edge on the ground.
4. **Sizes.** Legs B, C and E at 1080p from 720p, and at 4K from 1080p if the capture path can do it. Omit 4K when the first three rounds take more than half of the night's free time, and record the reason.

**Cost.** The GPU capture that `/valley/run` writes, one CSV a run: median and p99 of the whole frame, and the passes of the cloud layer, its reconstruction, the cloud shadow map, the air's tables and its apply, the sky capture, the sun's shadow depths. Video memory at the end of each leg. Each run twice; a run beside another build counts for nothing.

**Smear, as a number.** For 20 poses of leg C, with cloud time and exposure frozen. Reference: the same pose in mode 3 (full resolution, no history), 64 frames averaged. Two differences of luminance to it, as a share of the reference's mean: the frame as flown, and the same mode held still, which is noise alone. Print mean and 99th percentile over the pixels that are cloud in the reference, and the same for a band of 16 pixels round hull and cone. The number ranks the settings; the owner's eye on the video decides.

**Pictures and video.** A video of every leg in the best setting found and in mode 0 as it comes, at 60 fps; leg C also at 30 fps and from the cockpit. Stills: leg A with low sun, leg C between the towers, leg E straight down and at the limb. Picture quality, not session quality.

**First look.** Run A and C at 1080p before measuring. Hand over five stills showing foot, below the deck, between the towers, above the deck, and orbit straight down. Inspect a contact sheet before recording video. Set `r.HDR.EnableHDROutput 0` for all stills and video. Use the exclusive reservation script for GPU timing in portions of at most 25 minutes.

At the tower pose, mode 0 showed clear air and mode 3 showed the deck and towers. The first-look stills use mode 3. This comparison has no timings.

The trial fixes EV100 at 10.75 for A, 11 for B and 13.5 for the other legs. The material uses two multiple-scattering octaves and light reflected from the ground. Compare the orbital pose with `stock_start` (350 km) and the altitude-derived start. The normal march limit is measured from layer entry. `trace_from_camera` instead measures it from the eye for the horizon comparison.

On a cold start with fresh trial shaders, the held tower pose showed clear air at first and rendered clouds 38 seconds later, with mode 0 and DLAA held throughout. Warm the trial scene in mode 0 before recording. The screenshot path reads the current game viewport.

At 1,000 km altitude, the 350 km start omits the deck and storms. A start of 1,874 km and a march of 284 km show both. Measuring the 4× march from the eye left the above-deck horizon seam. With 8× samples measured from layer entry, the seam is less prominent.

**Current material on the RTX 4090.** The five mode 0 poses passed the visual check at 384 samples and a 40 km march. A 0.75 cover trial lowered the apparent tower tops and left the nearby faces smooth. The timings use the accepted cover. The ground-to-deck video starts C at 2 m and rejoins the usual path at five seconds.

**Round 1 [M].** Mode 0, high layer, 1080p DLAA, two exclusive repeats. Cells show cloud GPU median/p99 in ms. The geometric ceilings give the longest step for A/C/D/E in metres.

| Samples | March from layer entry | Step ceilings | A | C | D | E |
|---:|---|---|---:|---:|---:|---:|
| 192 | 40 km | 208/208/208/208 | 0.92/1.05 | 0.67/1.15 | 1.63/1.92 | 0.78/1.20 |
| 192 | Adaptive, uncapped | 409/1110/1322/1322 | 0.73/0.85 | 0.65/1.08 | 1.63/1.93 | 0.78/1.20 |
| 384 | 40 km | 104/104/104/104 | 1.74/2.03 | 1.20/2.19 | 3.16/3.77 | 1.48/2.35 |
| 384 | Adaptive, uncapped | 204/555/661/661 | 1.38/1.62 | 1.18/2.06 | 3.17/3.76 | 1.48/2.35 |

192 samples with a 40 km march retain the deck and towers with some grain on near walls. 384 smooth out that grain. The flight comparison and full CSVs are in `out/sky-trial/run3/round1`. Use 192/40 for the remaining rounds. Leg D puts the selected setting in the 1.5–3 ms decision row. E5 stays deferred. Local clouds remain visible from orbit, with the highest pass showing the storm cells. The handover altitude remains open.

**Round 2 GPU [M].** 192 samples, 40 km, high layer, 1080p native. The ranges cover DLAA and TSR at 60 and 30 fps. Figures are sums of the separate cloud and reconstruction pass medians, in ms. The two additional variants run on C at 60 fps with DLAA.

| Reprojection setting | C | F |
|---|---:|---:|
| Mode 0 | 0.91–1.59 | 1.07–1.89 |
| Mode 1 | 1.28–2.03 | 1.68–2.72 |
| Mode 0, history from 4 km | 0.91–1.54 | 1.07–1.87 |
| Mode 0, history from 1,000 km | 0.91–1.56 | 1.07–1.86 |
| Mode 0, disocclusion distance 0 | 0.90 | — |
| Mode 0, box constraint | 0.91 | — |

Mode 1 costs more throughout this matrix. Mode 0's distance controls retain its cost range. The 66 captures are under `out/sky-trial/run3/round2`.

**Round 2 moving images [M].** The reserved window covered seven C approach poses from 0.75 to 9.75 seconds, using native DLAA at 60 fps. Wind and sun use C at 18 seconds. Each mode 3 reference averages 64 frames. The masks use clear and cloud captures and a 16-pixel band round cone silhouettes. Cells show mean/p99 absolute luminance difference as a percentage of the reference mean.

| Setting | Cloud moving | Cloud held | Cone moving | Cone held |
|---|---:|---:|---:|---:|
| Mode 0 | 5.12/39.75 | 1.86/11.44 | 4.15/27.73 | 2.41/19.56 |
| Mode 1 | 2.57/13.89 | 1.55/8.42 | 3.66/18.96 | 2.09/17.88 |
| Mode 0, history from 4 km | 2.61/16.30 | 1.64/9.21 | 3.46/20.00 | 2.31/19.39 |
| Mode 0, history from 1,000 km | 2.50/16.44 | 1.73/10.95 | 3.58/21.37 | 2.44/19.93 |

On the approach, the 4 km setting lowers moving cloud error from 5.12% to 2.61% at mode 0 cost. The GPU reservation window elapsed at seven poses. A follow-up reservation missed its start deadline. The remaining poses and AA and frame-rate combinations still need the same comparison before a flight setting is chosen.

**Round 3 [M].** Mode 0, 192/40, 1080p DLAA, two exclusive repeats. Cells show cloud shadow pass median/p99 in ms.

| Texels | A | B |
|---:|---:|---:|
| 512 | 0.21/0.32 | 0.32/0.35 |
| 1024 | 0.56/0.77 | 0.82/0.88 |
| 2048 | 1.43/2.24 | 2.35/2.52 |

The checker dominates the ground edges in these stills. The comparison under `out/sky-trial/run3/round3` leaves shadow-edge quality unresolved. The videos use 512 because it has the lowest measured cost.

**Videos.** `out/sky-trial/video` contains `C-towers-and-deck.mp4`, `A-low-sun.mp4` and `C-ground-to-above.mp4`. They use mode 0 with default history, 192/40 and 512 shadows, at 1080p60 in SDR H.264 `yuv420p`. The low-sun sheet shows stable openings under the cloud. The close tower sequence shows grain changing on the left wall and soft near edges. The climb shows dense cloud during passage and a clear exit above the deck. The sampled frames show no abrupt holes or pops. Leg C logged 74 capture drops. The encode uses the recorded timestamps and holds frames over gaps.

**Near-cloud follow-up.** The material adds 110 m and 35 m erosion at the edge, with the scales gone by 3.6 km and 1 km. A small height-dependent map displacement breaks up the nearby columns. The scattering uses two multiple-scattering terms plus direct scattering. Height-dependent diffuse fill lifts the interior while the reduced sky term keeps the shaded face closer to neutral. At C 14.5 s, the same shaded patch moved from 13% to 29% of the lit patch in linear luminance. At the held interior pose, the measured patch rose from 0.10 to 0.66. The sheet is `out/sky-trial/run5/comparison.jpg`.

The fixed C pose lost most of its grain when the view cap doubled from 192 to 384. The two-step light march flattened the cloud, and permitting history within 4 km left the grain visible. The follow-up keeps the 4 km history threshold and the default light march.

`/sky/run` accepts `frame_sequence` with a capture directory and a start and end time. The actor advances by 1/60 s after each screenshot request completes. `low_sun` on A holds the sun at 6°, walks at 1.5 m/s, drifts cloud at 15 m/s and sweeps the sun's azimuth by 20.25° over the shot.

`out/sky-trial/video/run5-C-ground-to-towers.mp4` has 1,500 consecutive frames. The exit sheet shows a brief grain flash before the sky clears. `out/sky-trial/video/run5-A-six-degree-sun.mp4` has 900 consecutive source frames and 900 distinct decoded frames. Long warm bands cross the checker when the sun clears the cloud edge, and the foreground falls back into shadow near the end. Both films are 1920×1080 at 60 fps, SDR H.264 `yuv420p` with BT.709 tags.

**Film material sample sweep [M].** RTX 4090, 1080p DLAA, mode 0, high layer, 40 km march, history from 4 km and 512 shadow texels. Cloud pass median/p99 in ms, one full run of each leg at each cap.

| View sample cap | A, low sun | C, through | D, above |
|---:|---:|---:|---:|
| 192 | 1.03/1.12 | 0.78/1.36 | 1.70/1.96 |
| 288 | 1.52/1.64 | 1.10/1.98 | 2.49/2.87 |
| 384 | 2.00/2.14 | 1.42/2.57 | 3.30/3.81 |

C fits the 2.0 ms median limit at 384. D needs 192 in this sweep. The CSVs are in `out/sky-trial/run6/cost`.

**Rounded coverage [M].** The layer's middle profile held the coverage threshold steady with height, extruding the sharp contours of the filtered weather map. Coverage now tapers at the base and top, and a 3D offset bends its contour through the layer. The 330, 110 and 35 m erosion breaks up the flanks, with stronger erosion aloft. The paired A 5 s and C 14.5 and 16.2 s views are in `out/sky-trial/run6/comparison.jpg`.

The revised material uses the same timing setup. The ramp is the ray length that reaches the sample cap. The combined median includes reconstruction and compositing with the cloud pass. Shadow maps have their own budget. The CSVs are in `out/sky-trial/run6/shape/cost`.

| Leg | Cap | Ramp (km) | Cloud median/p99 (ms) | Combined median (ms) |
|---|---:|---:|---:|---:|
| C | 384 | 15 | 2.259/4.688 | 2.298 |
| C | 288 | 15 | 1.768/3.560 | 1.807 |
| C | 192 | 15 | 1.268/2.444 | 1.306 |
| C | 192 | 8 | 1.465/2.461 | 1.503 |
| A | 192 | 15 | 1.944/2.050 | 1.979 |
| D | 384 | 15 | 3.887/4.765 | 3.923 |
| D | 192 | 15 | 1.986/2.459 | 2.022 |
| D | 160 | 15 | 1.664/2.045 | 1.700 |

The 8 km ramp still leaves visible stipple on C's lit flank at 192. The film settings use 288 for passage and 192 for foot. Above the deck, 160 leaves the deck intact and makes the existing rows at its left edge more visible. The selected costs fall in the 1.5 to 3 ms row of section 6. These 40 km measurements leave E5 for longer rays or a failure to meet the flight budget in the real scenes.

`out/sky-trial/run6/run6-C-ground-to-towers.mp4` and `run6-A-six-degree-sun.mp4` contain 1,500 and 900 frames at 1080p60 in SDR H.264. The contact sheets show the frayed tower rims and the warm shadow sweep on foot. C still shows strong stipple on emerging from the deck at 10 s.

The production material needs local incident sky and ground light. The trial uses a tuned emissive fill for the interior. Select budgets by viewing distance and projected cloud coverage. Check history rejection and near-ray quality at cloud exits, then verify the result with TSR and a ship in Outdoors.

**Second PC.** `Start-SkyTrial.bat` starts the packaged viewer with `-SCSkyTrial=all`. It runs a fixed list in at most 15 minutes using TSR at 1080p native and from 720p, the setting from rounds 1 to 3 with one step below and above, and shadows at 512 and 1024. It needs no game data or RPC connection. It shows progress and the final ZIP location. Escape ends the run and preserves completed results. The dated result folder is beside the program, with a fallback in the user's folder. It holds CSVs, stills and a summary and is packed into one ZIP. Record GPU, dedicated video memory, driver, CPU, system memory, Windows build, resolution and refresh rate. Include power and clocks only when available from the engine. Record exhausted video memory as a result. The bundle contains no personal identifiers or paths and stays on the PC.

**Machines.** None of the RTX 3080's class is at hand (2026-12-30). The standalone run can also be used for the requested RTX 3070 comparison. Run the same list on each card and report its own results. Recommend a viewer setting for one ship on the ground at noon and sunset, with its measured TSR cost.

## 6. What the numbers decide

| Result | Then |
|---|---|
| A step that reads as cloud on every leg, at most 1.5 ms on the RTX 4090 | the cloud row of section 10 becomes [M] for that card, with samples, step and the accepted still. S5 stays open until a card of the RTX 3080's class shows it at 3 ms or less |
| It needs 1.5 to 3 ms | show both pictures; the owner chooses, and the row moves |
| It needs more than 3 ms on the RTX 4090, or no sample count reads as cloud between the towers | say so first, before anything else is tuned. Then in this order: the layer to 40 km with the shell beyond, engine task E5 (steps that grow with distance), a marcher of our own |
| The ground shell costs clearly more than the high one, or looks worse | rain shafts and distant mist become a drawn form of their own; section 7 of the architecture changes |
| The owner accepts leg C in mode 0 | mode 0 for flight |
| Mode 0 smears, mode 0 without history or mode 1 does not, and it fits the row | the mode follows the speed |
| All smear or shimmer | first the DLSS mask fed with the cloud's coverage, a patch to the plugin; then a brief for E6 |
| Leg E | the lowest height with streaks or holes is the upper end of the handover. The shell is built in any case, for the other bodies |

## 7. Tests

Each under a second, in `scripts/ue_tests.ps1 -Project viewer -Filter SCBridge.SkyTrial` for step 1:

- the tracing distances for altitudes 2 m, 200 m, 40 km and 1,000 km are never shorter than the way to the layer at the horizon [C: sqrt(2Rh + h²)], and the shadow half-width is what section 3 says;
- the stand-in map from one seed has one hash; a leg's path gives the same pose for the same time, twice;
- the smear number of two equal frames is 0, and the mean of a frame against black is 1;
- `/sky/run` refuses an unknown leg, and none of the bundle files names the user or PC.
- For step 0, after a tree distance variant of `/valley/run` the next variant has its own distance again.

The runs themselves are not tests and do not go on the nightly list.

## 8. Done means

- Two tables, step 0 and section 5, from CSVs named in the report, with the commit; one paragraph for each row of section 6 that came, and what follows.
- The videos and stills, in `out/` (not in git), listed in the report.
- In the same pull request: section 10 of `docs/07-sky-and-weather.md` with [M] in place of [A] where measured, its section 8 with the settings found, and risks 1 and 2 rewritten.
- A report of at most 300 words; one review by another model.

## 9. What not to do

- No engine change. The pole habits (E2 to E4) cannot be seen from the pole; do not go looking for them.
- No Rust, no canonical weather, no node textures, no shell: the stand-in map is enough to cost a cloud.
- No rain, mist, wetness, lightning, moon, stars or night look. Night on leg E is only the sun below the horizon.
- No tuning for beauty beyond clouds that read as clouds. The look comes in step 6.
- Packaging is the coordinator's task. The prepared valley and shared plugin are outside step 1. `SCSky` is step 2.
- Run outside the nightly and cost measurement windows. One Unreal build at a time. Start the viewer from the repository root.
- A finding that is not about these questions is a line in the report, not work.
