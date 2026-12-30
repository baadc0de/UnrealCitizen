# WP-Y1: the sky trial

Steps 0 and 1 of [`docs/07-sky-and-weather.md`](../07-sky-and-weather.md) (section 12). Branch `wp/Y1-sky-trial`, board #3. It waits for nothing. The viewer's
"Outdoors" (step 2) is not released before its clouds are ready, so its release waits for this trial.
**[P]** read in a source; **[C]** calculated; **[A]** assumed.

## 1. The questions

**Step 0:** what does a turning sun cost in the valley? It takes from the same 16.7 ms as every cloud, and the shadow cache never helps it. Measured on 2026-12-30 without bones: docs/07 §10. The sun turns in steps.

**Step 1:** decision S5 of the architecture takes the engine's SkyAtmosphere at all scales and its VolumetricCloud from the ground up to a handover height. Three things can overturn it:

1. **Steps.** The cloud ray has even steps from the eye to the horizon: path / samples, 96 samples by default, 768 at most [P `VolumetricCloud.usf:681-692`, `VolumetricCloudRendering.cpp:1775`]. Level at 6 km inside a layer of 2 to 10 km that is 935 m a step, or 117 m at eight times the samples [C]. Does flight between clouds read as cloud, and at which cost? The rows are 1.5 ms on the RTX 4090 and 2.5 ms on the RTX 3070 Ti [A].
2. **Smear.** Clouds write no motion vectors, and their history is reprojected by depth only [P `VolumetricRenderTarget.usf:295-315`]. At 1,200 m/s the history of mode 0 spans 80 m at 60 fps and 160 m at 30 fps [C].
3. **Height.** Clouds vanish when the layer is entered farther away than `TracingStartMaxDistance`, 350 km by default [P `VolumetricCloud.usf:552`], and a ray at the limb is 311 km long [C]. From which height on is the shell needed?

It builds nothing that stays, except the settings it finds.

## 2. Step 0: the turning sun, first

- `game/scripts/rpc/valley-load.ps1` on a prepared valley, variants `base` (the sun turns) and `sun-rest`: all five legs at 1080p, twice each; the standing legs once at 2160p. If no valley is prepared on the machine, prepare the one scenario it needs.
- Then three new variants of that tool that end all plants at 2 km, 1 km and 500 m (`plants-2km`, `plants-1km`, `plants-500m`), sun turning, on the standing legs at 1080p; and `sun-steps`, a sun that turns 0.1° at a time.
- Report: whole frame and shadow depths, median and p99, turning against at rest, and what each tree distance saves. The plants on `main` have no bones; the same runs are repeated when that branch is merged, by whoever merges it.
- **Hand this over before step 1 is finished.** More than 1.75 ms extra (all that is left in the forest with boned plants and the sky in rain [C]) goes to the owner at once.

## 3. Step 1: what to build, and where

Game project, module `UnrealCitizen`, a new folder `SkyTrial/`, made like `ValleyLoad/`: one actor, routes `/sky/run`, `/sky/stop`, `/sky/status`. Everything is made at run time in an empty world; no prep, no new map, no editor-only code.

| Piece | Content |
|---|---|
| Planet | radius 1,000 km, centre at (0, 0, −1,000 km): the pole is under the origin, where the engine's +Z habits are right. SkyAtmosphere with the planet centre at the component; air about 60 km high [A] |
| Ground | the true sphere, made at run time: a fine grid within 50 km, coarse for the rest; grey with a 1 km checker, so speed reads in the video. Three cones of 6, 8 and 10 km near the path: mountains that stand in the cloud |
| Light | one directional light, 100,000 lux, per-pixel air transmittance on, cloud shadows on; it turns at the rate of a 7 h day (0.0143°/s [C]) in height, not only in yaw. A live sky light at the camera |
| Cloud layer | one VolumetricCloud in two shells: **high**, 2 to 10 km, and **ground**, 0 to 12 km, which the design wants for rain shafts and distant mist. Per-sample sun transmittance on. `TracingStartMaxDistance` and `TracingMaxDistance` from the altitude each frame. Cloud shadow map: half-width 30 km below 1 km of altitude, 60 km from there to the layer's top, off above; the snap length to match |
| Material | the density function of the architecture's section 7 in its simplest form: cover from the stand-in map by `normalize(position − centre)`, a height profile, one tiling 3D noise that only removes. Conservative density: the cover times a 2D noise of 200 to 500 m. Made by the materials script, as our other materials are |
| Stand-in map | a texture written by the trial from a fixed seed: a clear band, broken cloud, a closed deck, two towers 600 m apart, and three storm discs of 100 km with tops at the layer's top. It is not the canonical weather and is thrown away in step 6 |
| A ship | one prepared ship. Outside view: 300 m ahead of the camera on legs B and C, for the cut of cloud against a hull. Inside view: the camera at the pilot's eye, and in a hold with a window or an open door. Use one that is already prepared on the machine; if none is, leave it out and say so |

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
| F Slow | leg C at 100 m/s | the reference for C |

## 5. What to measure, and how

In four rounds, each with the best setting of the one before. RTX 4090, 1080p, DLAA and TSR where it says so.

1. **Steps.** Legs A to E, mode 0, both shells: `ViewSampleCountScale` 1, 2, 4, 8, and 4 with `TracingMaxDistance` 40 km. `r.VolumetricCloud.StepSizeOnZeroConservativeDensity` 1, 2, 4 on leg C. Each row of the table: samples, longest step in metres, ms, and a still. Mark the lowest row that still reads as cloud.
2. **Smear.** Legs C and F with DLAA and with TSR, uncapped at 60 and capped to 30 fps: mode 0; mode 1; mode 0 with `r.VolumetricRenderTarget.MinimumDistanceKmToEnableReprojection` 4; and the same at 1,000, which is mode 0 without history [P `VolumetricRenderTarget.usf:311-313, 514-521`]: look there for a wobble. One run each with `.MinimumDistanceKmToDisableDisoclusion` 0 and `.ReprojectionBoxConstraint` 1.
3. **Shadow map.** Legs A and B at 512, 1024 and 2048 texels: ms and a still of an edge on the ground.
4. **Sizes.** Legs B, C and E at 1080p from 720p, and at 4K from 1080p, if the capture path can do it; if not, say so.

**Cost.** The GPU capture that `/valley/run` writes, one CSV a run: median and p99 of the whole frame, and the passes of the cloud layer, its reconstruction, the cloud shadow map, the air's tables and its apply, the sky capture, the sun's shadow depths. Video memory at the end of each leg. Each run twice; a run beside another build counts for nothing.

**Smear, as a number.** For 20 poses of leg C, with cloud time and exposure frozen. Reference: the same pose in mode 3 (full resolution, no history), 64 frames averaged. Two differences of luminance to it, as a share of the reference's mean: the frame as flown, and the same mode held still, which is noise alone. Print mean and 99th percentile over the pixels that are cloud in the reference, and the same for a band of 16 pixels round hull and cone. The number ranks the settings; the owner's eye on the video decides.

**Pictures and video.** A video of every leg in the best setting found and in mode 0 as it comes, at 60 fps; leg C also at 30 fps and from the cockpit. Stills: leg A with low sun, leg C between the towers, leg E straight down and at the limb. Picture quality, not session quality.

**Machines.** None of the RTX 3070 Ti's class is at hand (2026-12-30). When one can be rented, the same script runs there unchanged and its table stands beside; the trial needs no game data but the ship, which is left out there. Do not scale one card's numbers to the other.

## 6. What the numbers decide

| Result | Then |
|---|---|
| A step that reads as cloud on every leg, at most 1.5 ms on the RTX 4090 | the cloud row of section 10 becomes [M] for that card, with samples, step and the accepted still. S5 stays open until a card of the RTX 3070 Ti's class shows it at 3 ms or less |
| It needs 1.5 to 3 ms | show both pictures; the owner chooses, and the row moves |
| It needs more than 3 ms on the RTX 4090, or no sample count reads as cloud between the towers | say so first, before anything else is tuned. Then in this order: the layer to 40 km with the shell beyond, engine task E5 (steps that grow with distance), a marcher of our own |
| The ground shell costs clearly more than the high one, or looks worse | rain shafts and distant mist become a drawn form of their own; section 7 of the architecture changes |
| The owner accepts leg C in mode 0 | mode 0 for flight |
| Mode 0 smears, mode 0 without history or mode 1 does not, and it fits the row | the mode follows the speed |
| All smear or shimmer | first the DLSS mask fed with the cloud's coverage, a patch to the plugin; then a brief for E6 |
| Leg E | the lowest height with streaks or holes is the upper end of the handover. The shell is built in any case, for the other bodies |

## 7. Tests

Each under a second, in `scripts/ue_tests.ps1 -Project game -Filter`:

- the tracing distances for altitudes 2 m, 200 m, 40 km and 1,000 km are never shorter than the way to the layer at the horizon [C: sqrt(2Rh + h²)], and the shadow half-width is what section 3 says;
- the stand-in map from one seed has one hash; a leg's path gives the same pose for the same time, twice;
- the smear number of two equal frames is 0, and the mean of a frame against black is 1;
- `/sky/run` with an unknown leg refuses in one line; after a tree distance variant of `/valley/run` the next variant has its own distance again.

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
- No packaging, no change to the viewer, to the prepared valley or to the shared plugin. `SCSky` is step 2.
- No run while the nightly run or a cost measurement is going; one Unreal build at a time; start the game from the repository root.
- A finding that is not about these questions is a line in the report, not work.
