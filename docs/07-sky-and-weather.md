# Sky and weather: the architecture

Accepted by the owner on 2026-12-30, with the nine decisions of section 15 (plan D26). It is a design: when a step of section 12 measures something else, the step's pull request changes this document. Written against project `24a753e5` and engine `f3a44774`; nothing was built or run for it. It continues `docs/06-round-planets.md` (here "docs/06").
**[M]** measured by the project; **[P]** read in a source; **[C]** calculated; **[A]** assumed, to be measured.

## 1. What it is

The sky of a body is a pure function of (manifest, place, tick). The clock gives the sun. A grid of weather nodes, 3 km apart and one keyframe a minute, gives wind, cloud cover, rain and visibility, the same bits on every machine. The picture reads the nodes as two small textures and draws them with the engine's own atmosphere and cloud layer near the camera, and with a shell from orbit. Nothing about weather is sent or stored. No rule reads the weather yet; the nodes are made so that rules can.

## 2. Requirements at the three scales

| Scale | Must show | Hard numbers |
|---|---|---|
| Orbit | whole disc, terminator, cloud fields, storms that move; the same storm that the player below stands in | from 500 km the horizon is 1,118 km away; the whole disc fits a 90° view from 1,040 km up [C]; one atmosphere and one cloud layer are drawn at a time [P `SkyAtmosphereRendering.cpp:761`, `VolumetricCloudRendering.cpp:627-638`] |
| Flight | 1,200 m/s at 200 m, under, through and above cloud, seen from outside and from a cockpit; cloud cut by ships and by mountains (relief ±10 km, docs/06 decision 7) | 20 m a frame at 60 fps, 40 m at 30; from 200 m the ground horizon is 20 km away and cloud tops at 12 km show to about 175 km [C] |
| Foot | light through a day, cloud shadows, haze, mist, rain, snow, wind in plants, night | with a 7 h day the sun moves 0.86° a minute and the sunset line runs 249 m/s at the equator [C] |

From the project: servers have no Unreal; canonical results are bit-equal on Windows and Linux; a verifier reproduces every decision from inputs and content alone, without rollback [P docs/04:114]; the smallest machine is an RTX 3080 with 10 GB, 32 GB of RAM and an NVMe drive, at 1080p and 30 fps (docs/06 decision 2).

**One cannot be met to the letter:** "weather hides you". Positions are sent by distance, not by sight, so a changed client sees through fog out to the interest range. No rule between players may rest on fog; hiding from bots in fog, which the owner wants, can (decision 7). **One is put off:** weather that is felt in flight. The reference flight model holds the velocity exactly inside its thrust limits [P `flight/reference.rs:104-141`], which is about 100 m/s of side wind [C]. Until the project's own flight model a storm is picture and sound.

## 3. Decisions that are dear to change

| # | Decision | Reason | Overturned by |
|---|---|---|---|
| S1 | The calendar is the tick: 60 a second, 1:1 with the wall clock; in an outage the tick stands still. Sun direction = the spin's rotation applied to one stored vector | The spin is already an exact function of the tick, with no state and no traffic [P `uc-rules/src/environment.rs:359`] | The owner wants a scaled calendar (then one factor in every shown time) |
| S2 | Weather is a pure integer function of (version and seed, body, node, keyframe), in `uc-planet`, outside the rules digest | A field that a server steps becomes a logged input: 3.4 GB a day at 12 km nodes, and a late or cut-off peer has no authority [C, P docs/06:166]. Bandwidth is not the reason: 0.9 kbit/s a client [C] | Weather must react to players, or conserve water |
| S3 | One node record of 24 B is all that is canonical. Single cloud shapes are picture only; the share of cover is canonical | 1.57 million nodes on the big body; a cloud map of 400 m would be 60 times that [C] | The owner wants clouds as hiding places that bots respect |
| S4 | One density function, fed by the node textures, is read by every drawn form: cloud layer, shell, cloud shadow, rain shafts, mist, wet ground, sound | The documented systems that span scales do this; two sources of cover show as a pop | — |
| S5 | The engine's SkyAtmosphere draws the air at all scales. Its VolumetricCloud draws the clouds from the ground to a handover height; above it, and on every other body, a shell does | Both are true spheres round the planet centre [P `VolumetricCloudRendering.cpp:1751-1764`, `SkyAtmosphereRendering.cpp:2449`]. A marcher of our own is a large engine task | Step 1: the steps along a ray are too coarse at a cost that fits, or smear at 1,200 m/s that no setting removes |
| S6 | Night is lifted, not physical: a moon light and a sky floor chosen by eye; the exposure chain stays | Noon to a moonless night is 27 stops; with today's constants a grey card under a real full moon shows 1 of 255 [C] | The owner wants real units (then the exposure of viewer and game is redone) |
| S7 | Wet and snowy surfaces are a function in our master materials | The engine has no wetness, rain or snow [P search of its shaders]; a screen pass would be an engine change | Too many masters to touch, or the cost when dry |
| S8 | One sky function in the shared plugin makes and owns sun, moon, sky light, air, cloud and fog; viewer and game call it | Today three worlds have three suns of 2,500, 8,000 and 100,000 lux and a yes/no for "space" [P `SCViewerSubsystem.h:568-572`] | — |

## 4. Layers

| # | Layer | Content | Who, when | Canonical |
|---|---|---|---|---|
| 0 | Manifest | per body: day length, axis, sun vector, reach of the body frame, air (height, scale heights, colours), deck heights, storm rates; weather version and seed | operator | digested |
| 1 | Clock, sun | tick → spin → sun direction in the body frame; local hour, next sunrise and sunset at a place | everybody, each tick | bit-equal |
| 2 | Climate | per node, fixed: mean rain, temperature, ground height, share of water; prevailing wind by latitude: 8 B, 13 MB [C] | from the body maps, at episode start | bit-equal |
| 3 | Weather nodes | 24 B per node and keyframe (section 6); storm records; lightning lists | everybody, on demand | bit-equal, outside the digest |
| 4 | Sample | blend of 4 nodes and 2 keyframes; wind with height, gusts | at a query; a rule only from step 8 on | bit-equal |
| 5 | Node textures | the nodes as texels, and the wetness summed from them: a whole-body set and a window round the camera | client, a keyframe a minute | derived; a test compares them with the nodes |
| 6 | Density function | cover × height profile, cut by tiling noise that keeps the mean | cloud material and its readers | picture |
| 7 | Picture, sound | air, cloud layer, shell, shadows, mist, rain, wet ground, plants, sound | client | may differ |

## 5. Clock, sun, climate

- **Sun.** Bodies do not orbit in an episode, so the direction to the star is constant in the system frame. Store it once, three `i32` scaled by 2³⁰. In the body frame it is the inverse of the body's rotation applied to it (`ucsim/src/sky.rs`); `sin(height) = s · up` [C]. North is the body's +Z, so the sun rises in the east. Nobody reads a local clock while a session runs.
- **Start hour.** Started at tick 0, every launch would show one hour and one storm. So a session is created with a start label (`uc_create_at`; the other creates start at 0): spin, sun and weather follow together, and no digest moves with the hour. Offline the label comes from the wall clock, 60 ticks a second since 1970 (`UCSim::StartLabel`), on a shard from the shard; tests and pictures pass their own (`-UCStartTick=<n>`). With a library that lacks `UC_CAP_SKY` the game starts at 0 and warns once. A restored session goes on at its stored tick. The registrar's clock counts the ticks since the label, not the label.
- **Day length** on the big body [C]. 7 h: 7 minutes of dusk (0° to −6°), a sunset line of 249 m/s at the equator, and a speed change of 499 m/s for a ship that crosses a frame border at 2,000 km. 24 h: 24 minutes, 73 and 145 m/s. 2.48 h: 2.5 minutes, 704 and 1,408 m/s. A day that divides 24 h gives an evening player the same hour for the whole episode. Rule: the fraction of 24/D stays 0.07 away from 0, ½ and 1. Proposal: 5 to 11 h, drawn from the seed (decision 2).
- **Reach of the body frame.** Inside it the ball stands still in Unreal; beyond it the anchor changes and the ball turns [P WP-F5 §2.5, WP-F9 §16.1]. The manifest names the reach, above the highest orbit view: 2,000 km from the centre, 1,000 km of altitude, on the big body [A].
- **No seasons, no phases** [C]. The sun stands over one latitude for the episode; with a tilt one pole is dark throughout. A moon keeps its phase and rises at the same local hour daily. So tilt (10° or less [A]) and the moon of the nights are placement choices of the generator.
- **The moon of the nights** stands nearly opposite the star, but outside the planet's shadow, or it is eclipsed all episode. It must be off the line by atan((R + r + 0.0047 d) / d): 14.8° for a 300 km moon at 5,000 km, 7.7° at 10,000 km [C, a star of 0.27° half angle, A]. The generator checks it, and the same on the sun's side, where a moon would eclipse the sun daily.
- **Climate** comes from the body maps of docs/06 layer 1. The rules turn the body by −θ about +Z, so at body +X the surface normal rotates toward −Y and dawn arrives from that side. The tropical surface wind flows away from that sunrise direction. The map maker and the weather take the prevailing wind from one place, `uc_planet::climate::winds`, so the trades, the jet, the tracks of the storms and the maps' rain agree. A low turns in the sense in which the body turns the ground under it, on both hemispheres. The weather's own rain and temperature still come from the latitude. The maps keep one rain byte per 4 × 4 texels in steps of 1/16 mm per day. Temperature follows latitude and falls by 6.5 °C per kilometre above sea level.

## 6. Canonical weather

**Nodes** lie on the lattice every 4,096 cells, the corners of the *ground* key cells: 3.1 km apart, 1,572,866 on the big body, 24,578 on a 100 km moon; every fourth for the whole-body view: 12.3 km, 98,306 [C]. An edge node belongs to the lower face, as a post does. **Keyframes** every 3,600 ticks. The blend is bilinear in the face's indexes and linear in time, in integers.

**A node has a level**, as a post has: it leaves out noise finer than its spacing, and takes a storm by the share of its cell that the storm covers. A point sample at 12.3 km would miss a storm of 5 km radius in 48 % of places [C], and the storm would blink as it drifts.

**How a node is made**, in the crate's hash and integer noise. (1) Climate and prevailing wind. (2) Fair weather: noise that travels with the wind, in two copies that are reborn from a new hash every few hours and fade into each other, with the rain map as threshold, so the mean over weeks follows it. The copies stand half a life apart and weigh the sine and the cosine of one angle, so a² + b² = 1; with weights that sum to 1 cover of 30 % would fall to 23 % halfway [C]. The time of rebirth shifts with the place, else the whole planet pulses. A copy goes as a whole with the wind at the height of its clouds, 1,500 m for the low deck: at 50 degrees of latitude 90 km in two hours and 320 km in a day of 7 h [M]. On the big body the cells of 131 km and more live 26 h, the finer ones 4.3 h, a smaller body's shorter. The noise is laid aslant to the body's axes, else clouds end in straight lines along the meridians, and its finest cell is 2.5 nodes wide, else the grid of the nodes shows. **The clouds are long bands:** noise squeezed three times along one axis lies in sheets, and the ball cuts them into filaments about 40 km wide, side by side. The place is bent twice before the noise is read, so they curve together and hook round at their ends. They are not even: a second noise pushes the sheets together and apart, a third makes one flank of a band flat until two become one, and a fourth sets them in groups with open areas between; finer noise breaks them up into clumps of 10 to 40 km. **Their flanks are wide and thin:** the cover falls over 15 km in the middle of the cases (9 to 25 km for half of them), not over one node; near its edge a band is torn by noise in sheets of its own direction and by its clumps, and a veil lies round it. So 34 % of the ground has thin cover (between 0.05 and 0.6), 31 % none, and the mean stays 0.40; with a hard step it was 12 %, 49 % and 6 km [M, `bands_have_thin_flanks`]. The streaks of the high deck lie across the bands. Of three axes another one rules from region to region, so bands of different weather meet at angles; two broad octaves (524 and 262 km) under them make closed decks, ribbed inside, and wide clear regions. Of the cloud in the middles of the faces 46 to 48 % lies in filaments at most 50 km wide and at least four times as long; without the bands it was 16 to 18 % [M, `clouds_are_bands`]. Nodes 12 km apart still show the bands; a coarser level leaves them out and widens its steps, so that cover and rain stay. (3) Storms: body and time are cut into birth cells, each draws records `{kind, birth tick, life, place, course, radius, strength}`; the place at a tick is a closed form and the strength a curve from 0 to 0, so a storm moves, grows and ends without memory. The thunder of one birth cell and hour stands along a line, and only under thick broad cloud: this makes clusters. A higher rate adds storms and keeps the ones that were there. (4) Slopes: wind against rising ground adds cloud and rain; not built, it waits for the ground heights of the body maps. With the rates below a mean place has bad weather (rain from 0.5 mm/h on, or a storm) 10 % of the time, the wettest belt 20 %, the dry belts 1 % [M, 2,000 h]; at half the rates a mean place has 8 %, at double 15 % [M, 400 h]. The owner took the rates as they stand: decision 6.

| Storm kind [A] | Radius, life, speed | Births, at most | Live, share of the big body [M] | A node alone tests at most [C] |
|---|---|---|---|---|
| Low with its cloud band; dust on dry bodies | 100-250 km, 20-60 h, 5-15 m/s | 4 per 10 h and body | 12; 8 % | 28 records |
| Thunder cell | 7-14 km, 30-90 min, 5-20 m/s | 7 per hour and birth cell of about 100 km, under the thickest cloud | 980; 2.3 % | the draws of the birth cells within 330 km, 900 records; fewer than one of them touches it on average |

| Field of a node, 24 B | Type | Read by |
|---|---|---|
| Wind at 10 m and at 8 km, body axes | cm/s, 3 × `i16` each | cloud drift, plants, rain slant, sound; later ships and people |
| Cover of the low and the high deck | 2 × `u8` | the picture |
| Base and top of the low deck | 64 m steps from −2,048 m, 2 × `u8`: to 14.3 km | the picture; visibility |
| Precipitation rate, steps of 0.25 mm/h; kind (water, dust, ash) | `u8`, `u8` | rain, wetness, sound; snow or rain follows from the temperature |
| Visibility below the base | logarithmic, 50 m to 100 km, `u8` | haze and mist; later sensors and bots |
| Temperature at sea level, 0.01 °C; storminess | `i16`; `u8` | snow line; gusts |
| Reserved | 2 B | |

**Derived at a query:** wind with height, where both heights count from the climate's ground height, blended between nodes; below 10 m the lower wind holds, above 8 km the upper one, also for a camera 3,000 km up. The true ground would cost a post, 0.52 to 0.81 µs [M on the prototype, WP-W7 §8]; so the floor of a narrow valley gets the wind of the ground around it. Gusts from two octaves of noise, 256 and 64 m, that travel with the wind; their share of it falls by half up to 8 km. With them it changes by at most 0.1 m/s a tick and 0.3 m/s a metre [M: 0.08 and 0.15, at 3,000 places, half of them under storms, across keyframes, and where storms are born and end, `tests/sky.rs`]. Lightning, per storm and minute a hashed list `{tick, place, strength}`, so everybody sees the same flash. **Gates** and what one thread of the development machine needs [M, `sky cost`, medians]: a node in a batch, where the storm records are shared, 5 µs: 1.3 to 1.4 µs; one cold node alone 20 µs: 7.4 to 7.9 µs (one in twenty takes longer than 19 to 21 µs); a sample from its eight nodes 0.2 µs: 0.11 µs. So a client in orbit pays 0.13 s of one thread a minute, the window of 256² nodes 0.09 s, and later a verifier at most 0.21 µs a tick for an entity at 1,200 m/s, which needs two new nodes at two keyframes every 154 ticks [C].

**Versions, operator storms.** Version and seed are in the manifest, so they are part of the world's identity: another version in mid-episode would void every checkpoint and tile cache [P docs/06 §8, `ucsim/src/checkpoint.rs:112-117`]. A fix waits for the next episode. A change within an episode, or a storm that an operator declares, needs an ordered record with an effective tick and a list head in the state hash: it can come after docs/06 step 7, blended over an hour. Version 1 has neither, and the owner has not asked for an operator's storms.

**In the rules, from step 8 on** (decision 7): mean wind and gusts together with the project's own flight model, with shelter in hangars and holds, because today's air passes through content links and carriers unshielded [P WP-F5 §4.4]. Then the two that the owner wants: fog that hides from bots, by the node's visibility, and solar power, by the sun's height and the cover. Then push on people, their temperature and wetness.

## 7. Cloud density: one function

`coverAtHeight = profile(deck, h) × cover(warp(dir(p), h, t), t)`.
Remap the broad 3D noise from `1 − coverAtHeight` to full density, then erode it with finer noise.

- `cover` and all that varies with the place come from the **node textures**, two keyframes blended. Three RGBA8 texels a node: cover of both decks, base, top; rain, visibility, temperature, wetness; wind aloft, storminess. A whole-body set of 6 × 128² (2.4 MB), and a window of 256² fine nodes, 794 km across, that follows the camera (1.6 MB) [C]. The body's centre is the world origin, so `dir(p) = normalize(p)` and our cube mapping reads the face.
- **Wetness** is summed at 12 km nodes, in steps of 10 minutes over the last 6 h: 0.8 s of one thread for the whole window, once [C]. So a late joiner sees the same wet ground. Lasting snow follows from climate and temperature in closed form, never from a sum over the episode.
- `profile` is a small table by deck type and height. It tapers coverage at both ends of a deck and keeps the base flat. A height-dependent 3D offset bends the cover contour through the deck. Tiling noise follows the node's wind in two phases that fade into each other. Preserve the node's mean cover and fade the finest erosion by viewing distance.
- **Empty space.** The material's conservative density is the engine's only way to skip [P `VolumetricCloud.usf:813-828`]. Bound the warped coverage and the height profile before sampling the finer noise. Try the step over empty samples at 2 and 4, with 1 as the default.

## 8. Drawing

**Air.** One SkyAtmosphere on the anchor body, planet centre at the component (docs/06 §10). Its parameters come from the manifest; the importer reads air colours from the game's data as it reads heights today. Above the air the engine marches every pixel by itself. The aerial perspective volume ends at 96 km [P `SkyAtmosphereRendering.cpp:203`], enough up to 4.6 km of altitude [C]; above, its depth rises with altitude. With Earth's air on 1,000 km the air mass at the horizon is 0.40 of Earth's and twilight 2.5 times wider [C]: density and colours are set by eye.

**The bottom sphere** ends the sun for every lit pixel, cloud and fog. A point below it gets no sun even at noon [P `SkyAtmosphereCommon.ush:262-266`]. A lower sphere can let the sun through after sunset, by about 1.1° for 200 m or 5.7° for 5 km on a 1,000 km body [C]. It lies 200 m below the sea surface, or 200 m below the lowest ground on a dry body. Terrain casts shadows above that sphere. E1 and E3 test against the ground height at the camera instead.

**The drawn forms of cloud.**

| Form | Where | How | Does not hold |
|---|---|---|---|
| Near: mist | on foot and in slow flight, to 160 m; in fog to twice the sight | volumetric fog, fed by a volume material that reads radial height and the node textures; local fog volumes for a few banks | the engine's height fog uses world Z [P `HeightFogCommon.ush:250-330`]. It must exist for volumetric fog to run, and with density 0 it is removed [P `FogRendering.cpp:452-455`]: so a density just over the threshold and falloff 0 |
| Middle: the cloud layer | anchor body, from the ground to the handover height | VolumetricCloud with our material; mode 0 (trace at a quarter, history of 4 frames), which cuts against ships and mountains; per-sample sun transmittance on; tracing distances set from the altitude | even steps along the ray (below); no motion vectors, history reprojected by depth only [P `VolumetricRenderTarget.usf:295-315`]: 80 to 160 m of flight in the history [C]. Ambient light is taken at the +Z pole [P `SkyAtmosphere.usf:1446-1450`] |
| Far: the shell | every body with clouds: the anchor above the handover height, the others always | a sphere at deck height with the same cover, lit by the sun's angle and shadowed by reading the textures towards the sun | no depth at the limb or from below |

**Even steps.** A step is path / samples, the same from the eye to the horizon; 96 samples by default, 768 at most [P `VolumetricCloud.usf:681-692`, `VolumetricCloudRendering.cpp:1775`]. This is the first thing that can overturn S5 [C]:

| Samples a ray | Level flight at 6 km, clouds at 2-10 km | From the ground, a layer of 0-12 km | Marched to 40 km only | Limb from orbit |
|---|---|---|---|---|
| 96 | 935 m | 1.6 km | 417 m | 3.2 km |
| 384 | 234 m | 405 m | 104 m | 809 m |
| 768 | 117 m | 202 m | 52 m | 405 m |

Remedies in order: more samples inside the row; the layer marched to 40 km and the shell beyond it; steps that grow with distance (E5). Rain shafts and mist from afar want the layer to start at the ground, which doubles the path under a deck; if step 1 finds that too dear, shafts become a drawn form of their own.

**Handover.** Layer to shell: cross-faded over a range of altitude that ends below the reach of the body frame, so the layer never has to turn; both read one cover. The air stays on that body until another becomes the anchor. One public planet project hands over at 130 km because its marched layer streaks from higher up; ours is found by eye in step 7. **Inside ships.** The cloud march and the fog start at the camera and end at the first opaque surface, so in cloud every cabin would fill. While the camera is in a room volume that we import, both start distances are the ship's radius: nearer surfaces get none [P `VolumetricCloud.usf:681-683`].

**Sight.** What is drawn hides as much as the node's visibility says. Up to 1 km the fog does it, its range set to twice the sight. Above, the haze (the Mie term, one value for the planet) follows the camera's node while the camera is below the deck, and the aerial perspective's depth is cut to 8 times the sight. Its density counts from the bottom sphere [P `SkyAtmosphereCommon.ush:331-333`], so it is scaled to the camera's height and cannot be made a thin layer. At 1 km of sight that haze leaves 3 % of a high sun [C: e^−3.6]: right under a rain deck, wrong for shallow mist, which stays with the fog. In the game cloud and mist get cheaper on low settings, never off; the engine's low levels switch them off [P `BaseScalability.ini:143, 184, 863`].

**Light and shadow of clouds.**

| Receiver | What does it [P] | Missing |
|---|---|---|
| Ground, ships, MegaLights, fog, while the camera is below the deck | the engine's cloud shadow map round the camera: 30 km half-width on foot, 60 km in flight, 1024 texels, halved by its filter (`VolumetricCloudRendering.cpp:2035`): 117 and 234 m a texel [C]; the snap length to match | edges soft, never sharp; water and forward-lit glass have switches of their own, measured before they are set. Not wider: its depth is an 11-bit float in km, 4 km a step at 150 km half-width, 16 km at 1,000 [C] |
| Ground, while the camera is above the deck | the ground material reads the cover towards the sun, as the shell does; the map fades out | darkens the sky's light with the sun's |
| Sky light on surfaces | the live sky capture holds the clouds; carried with the camera, lower hemisphere off (docs/06 §5); a full refresh takes 16 frames [C] | lags a flash |
| Lumen | missed rays read the captured sky, so an overcast sky lights right | the World Cache takes the sun without air or cloud: E1 |
| Clouds' own ambient | the distant sky light | one value, at the pole: E2; from orbit the night side glows: E4 |

**God rays (`SCSkyRays.cpp`).** Outdoors combines three engine paths scaled by weather and sun elevation. It releases its fog host request and restores its overrides on the light and air on leaving, at sunset (0° or below) and in clear noon light (above 42°). `sc.Sky.Rays 0` disables the rays. The shared `USCVolumetricFog` keeps the renderer settings while any world still needs the host for rays or authored haze. During sky fog the host takes precedence over height fog from the level.
- *Cloud shafts:* in Broken and Deck at Default quality, `SCSky` traces the sky per pixel (`r.SkyAtmosphere.FastSkyLUT` 0, `r.SkyAtmosphere.AerialPerspectiveLUT.FastApplyOnOpaque` 0, 6 to 20 samples over 20 km) with `r.VolumetricCloud.HighQualityAerialPerspective` 1, lifted Mie haze (`0.028`–`0.032` at low sun, `0.011`–`0.013` high, anisotropy `0.85`) and `CloudShadowOnAtmosphereStrength` 1. `bCastShadowsOnAtmosphere` stays off because ship shadows do not resolve across kilometre steps. Storm keeps the LUT sky and `CloudShadowOnAtmosphereStrength` 1 so the solid deck darkens the air beneath without bright rim noise at the distant march cutoff.
- *Near-ship and open-hold sun shafts:* at Default quality below 42° sun, a transient `AExponentialHeightFog` anchored to ground height runs volumetric fog over 100 m (`r.VolumetricFog.GridPixelSize` 8, `GridSizeZ` 64, `HistoryWeight` 0.9, `DepthDistributionScale` 32, height falloff `0.30`–`0.38`, density `0.004`–`0.009`, phase `0.65`–`0.72`) with the sun's `VolumetricScatteringIntensity` raised (`8`–`9`; `2.5` in Storm). Analytical height fog is suppressed (`FogMaxOpacity` `0.0001` to pass the engine's fog threshold, `FogCutoffDistance` 1 cm) and ambient sky-atmosphere fog scattering is black, so closed cabins and holds stay dark and hulls keep no grey veil.
- *Edge glow and Low quality:* subtle screen-space `LightShaftBloom` (threshold 10, scale up to `0.05`, max brightness `4.0`–`4.5`, warm tint, occlusion off) adds a soft glow behind edges at low sun. When `low_cloud_quality` is set, per-pixel sky tracing, lifted Mie haze and volumetric fog stay off, leaving `LightShaftBloom` and the cloudy presets' `CloudShadowOnAtmosphereStrength` 1.

**Sun, moon, night.** The sun is docs/06's one light, never dimmed. Every sun, moon and flash sets lighting channels 0, 1 and 2, or ship rooms stay dark [P `SCLightAreas.cpp:360, 472-491`; no picture yet]. Fills and flashes switch `bAtmosphereSunLight` off.
- When the sun sinks below the camera's horizon, the far shadow and the forward-shading priority go to the moon. Fog and canopies take only one directional light, by priority, then by brightness [P `LightGridInjection.cpp:2012-2014`], and the undimmed sun would keep the place all night.
- When it is 30° down (35 minutes after sunset at 7 h [C]) and the last lit air is nearly gone, the two swap their atmosphere index and the moon lights the clouds; above the air they never swap. So clouds have one light and one shadow map at any time; the variant with two is dear [P `SkyAtmosphereRendering.cpp:897-916`].
- Night is lifted (S6): moon and sky floor are set so that a grey card reads about 25 of 255 [A, the owner's eye in step 4]. Cached lighting covers EV −8 to 12 by default; noon is about 15, so `SCSky` sets `r.EyeAdaptation.CachedLightingPreExposure` 8, EV −4 to 16 [P `PostProcessEyeAdaptation.cpp:209-215`], while it is installed, and puts the default back: the hangars stay as they are. By day the two ranges give the same picture [M].
- Stars and the two discs are a sky material times the air's transmittance. "Space" stops being a yes/no: the state carries the air's density at the camera, and one sun brightness holds outside and inside the air.

**Precipitation.** Storm shafts sample the cloud weather map and drift along depth-clipped rays. Density fades into the uneven cloud base and breaks up in the wind. Shafts attenuate the sky behind them. Rain adds distance haze beyond 100 m along the visible path below the cloud base. Near rain and snow share a camera-wrapped field. Each displaced pixel checks shelter and the current pose of the occupied room and any rooms connected by open doors. Rain glow is spread along flight streaks, and airborne rain fades away from 60 to 150 m/s. Exposed glass uses generated lens and run textures fixed to the pane. Runs sweep small beads aside and their tracks fill in as more drops land. TSR and DLSS use the opaque depth behind the precipitation.

**Wet and snowy surfaces.** The ground reads wetness and temperature from the node textures at its own place, so a rain cell has its own wet ground and nothing changes when the camera enters it. Darker, smoother, puddles where the surface faces up, snow by slope and height. Hulls take the sample at the ship on the path that pushes dirt to outer hull parts today, so interiors stay dry. First version: no shelter map; ground under a roof is wet.

**Wind in plants.** The sample at the camera drives it. Before that, the plant wind must take a new heading without a jump and speeds above 10 m/s; today a heading change loops over all instances and poses jump [P branch `wp/W6-wind`]. **Water** stays at docs/06's level tiles, with wind for its waves and rain for its ripples ([WP-W12](work-packages/WP-W12-living-sea.md)). **Sound:** a rain bed by rate and by the room's interiority, wind beds by speed, thunder late by distance / 343 m/s. The game's weather sounds are not imported yet.

## 9. Interfaces

```rust
// uc-planet, sky::v1, outside the rules digest. Level 0 = 3 km nodes, 2 = 12 km.
pub trait Sky: Send + Sync {
    fn node(&self, n: SkyNode, level: u8, keyframe: u32) -> Node;   // 24 B
    fn storms(&self, body: u8, keyframe: u32, out: &mut Vec<Storm>);
    fn strikes(&self, storm: StormId, minute: u32, out: &mut Vec<Strike>);
}
```

| Part | Offers |
|---|---|
| `uc-planet` | built: `sky::v1` with this trait, a rectangle of nodes in one call, the spot under a place, the sample, the climate of a node (from latitude alone). The example `sky`: a node, the storms, a storm's passport, means by latitude, the cost, a picture and a film of the whole body, and keyframes of all nodes as files for a picture made elsewhere |
| `ucsim` | built (`UC_CAP_SKY`): a session's start label (`uc_create_at`), and calls without a session that take the body with them: `uc_sun` (from the rules' own spin) and `uc_local_sun` (hour, next sunrise and sunset at a place). To come, on a planet handle: nodes of a rectangle, storms, sample. No command, no event, no encoding; numbers in `docs/pu/allocations.md` |
| `uc-rules` | nothing before step 8, so no digest moves; then `Sky` beside `Ground`, wind in `World::atmosphere`, shelter |
| Shared plugin, Runtime: `SCSky` | `Install(World)` takes over or makes the sun, sky light and air. `Apply(State)` sets their orientation and, for cloudy weather, owns one cloud layer. `InstallBody` makes a round body's sky, `SetBody` updates its air and `ApplyBody` moves the sky light to the camera and applies the sun. The cloud state carries weather, seed and wind offset. The material reads one coverage, base and top texture, which node textures can supply in step 6. |
| Game module `Planet/Sky` | fills the state from `ucsim` each frame, the textures each keyframe; a **stand-in body** for the valley, which has no body of its own [P `uc-valley/src/lib.rs:293-298`]: radius 1,000 km, 7 h, the vertical and the heading of the valley's origin at 35° north (at a pole the sun never climbs). Built: the stand-in and the questions to `ucsim` (`Planet/UCSky.h`) |
| mobiGlas; the viewer | local hour, next sunrise and sunset, a short forecast, because with a day that is not 24 h nobody can guess dusk; the viewer fills the state from a preset of hour, heading and one of a few weathers |
| Importer | air colours, cloud profile table, noise volumes, rain textures from the game's data |

A prepared level holds the sun, sky light and air as actors, and a test demands exactly one of each [P `SCPrepareValleyTests.cpp:387-392`]. `Install` takes those over. Cloud state defaults to clear, and prepared hangars have no cloud layer. Outdoors sets `clear`, `broken`, `deck`, `storm`, `snow` and `blizzard` in the Sun panel, through `/sky`, or with `sc.Weather`. The Sun panel and `low_cloud_quality` select the lower cloud budget. Snow uses the baked deck map, and blizzard uses the storm map with denser ground haze. `/sky` with `instant: true` or `sc.Weather <weather> instant` applies the surface end state for a shot.

**Tests that stay** (those of the crate: `crates/uc-planet/tests/sky.rs`): one witness of nodes, storm lists and strikes on both systems, pinned there and a line of `uc-bot`; the sun directions in `ucsim/tests/sky.rs`; a node alone equals the same node of a batch and from both faces of an edge; late join; a storm's passport equal in Rust, in the window and in the whole-body set within a texel; cover per hour over 48 h stays level; the clouds are bands, in every direction, with thin flanks, and travel with the wind; the mean wind is the maps' (`climate::winds`), storms go with it and lows turn with the body; mean rain over 2,000 h follows the climate (`mean_rain_follows_the_climate`, one to two minutes, so it is `#[ignore]`d); wind changes by at most a stated amount a tick and a metre.

## 10. Budgets

docs/06 §10 has one row "sky and water": 1.2 ms on the RTX 4090, 2 ms on the RTX 3080. Clouds have no row. Published clouds one can fly through cost 2.1 to 4 ms at 960×540 on a console that is near the RTX 3070 [A] (Nubis Cubed, SIGGRAPH 2023). So the row is split and raised:

| GPU ms | RTX 4090, 60 fps | RTX 3080, 30 fps | Basis |
|---|---|---|---|
| Air: tables, aerial perspective | 0.2 | 0.4 | 0.05 ms in the valley on the 4090 [M]; 0.31 ms on a GTX 1080 at 720p (EGSR 2020 sky paper) |
| Cloud layer | 1.5 target. 1.27–1.37 in Outdoors | 2.5 [A] | RTX 4090 [M], 1080p native TSR, mode 0. Includes reconstruction and compositing. The table below includes the shadow map. [WP-Y1](work-packages/WP-Y1-sky-trial.md) has the 40 km trial. |
| Cloud shadow map, 1024 and 512 texels | 0.18–0.28 at 512 [M] | 0.3 [A] | The 1024-texel budget is 0.4 [A]. Outdoors Low costs 0.10–0.14 at 256 on this RTX 4090 [M]. |
| Sky capture with clouds; mist | 0.2; 0.3 | 0.3; 0.5 | [A] |
| **Sky, clear or cloudy** | **2.6** | **4.0** | [C] |
| Rain or snow, wet surfaces | 0.4 | 1.0 | [A]; 2.8 ms on a PS3 for a full rain |
| **Sky in rain** | **3.0** | **5.0** | [C] |

Outdoors marches up to 26 km with 192 samples at Default and about 62 at Low. The ray-length ramp reaches the cap at 5 km, with a minimum of 12 samples. Mode 0 starts history at 4 km. Cloud shadows blend to a uniform shadow layer by the configured extent less one snap (9 km by default). Its optical depth comes from the weather's mean transmitted sunlight, baked by marching slanted rays through the tile. The same optical depth fits into the top quarter of the layer to hold the full shadow farther toward the sun. The shadow rays start above the shell at low sun and keep their sample count as the sun turns. Sky-light occlusion and the view pass use the original density. The deck and storm use exposure biases of −0.65 and −1.65 stops under cover. The weather grid blends each bias out as the overhead cover thins on the climb. At dusk Outdoors reduces exposure and lifts local shadows as the last daylight fades.

**Sunward limit.** The current renderer clamps the shadow texel at the map border but still measures receiver depth along the receiver's own ray. Toward the sun that depth eventually reaches the clamped texel's cloud front, leaving no cloud shadow. With an unsnapped camera and level ground, the limit is approximately `half_width / sin(sun_height) + cloud_top / (sin(sun_height) × cos(sun_height))`. The fork projects a 24 km half-width from the 12 km component setting. At 55° the full mean shadow lasts to about 40 km and fades out by 43 km, or about 48 and 50 km at 40°. Snapping, curvature and discrete samples shift these distances. The proposed engine fix evaluates an outside receiver on the border ray at its own height above the planet, which removes this depth cutoff while preserving the unshadowed air above the clouds.

**Outdoors [M].** RTX 4090, one Gladius, native TSR, 40° sun. Each cell gives the median cloud and whole-frame GPU times in ms. Cloud time sums tracing, reconstruction, compositing and the shadow map per frame. Sky-light capture is part of the whole frame. Clear and 2160p are the Run 8 reference. The updated 1080p weather CSVs are in `out/outdoors-clouds/run9-cost`.

| Viewport and lighting | Clear | Broken | Deck | Storm |
|---|---:|---:|---:|---:|
| 1080p ray tracing | 0.00 / 5.56 | 1.55 / 7.06 | 1.54 / 7.03 | 1.56 / 7.05 |
| 1080p Basic | 0.00 / 5.18 | 1.53 / 6.80 | 1.54 / 6.80 | 1.56 / 6.82 |
| 1080p ray tracing, Low | — | 0.64 / 6.15 | 0.62 / 6.11 | 0.63 / 6.12 |
| 1080p Basic, Low | — | 0.64 / 5.88 | 0.62 / 5.85 | 0.63 / 5.87 |
| 2160p ray tracing (Run 8) | 0.00 / 12.28 | 2.80 / 14.90 | 2.28 / 14.33 | 2.55 / 14.58 |
| 2160p Basic (Run 8) | 0.00 / 10.23 | 2.73 / 13.02 | 2.28 / 12.50 | 2.56 / 12.78 |

Default fits the 2 ms limit at 1080p. Low fits 1 ms in every preset. The ray march drops from 1.24–1.34 ms to 0.46–0.50 ms. Reconstruction and compositing together cost about 0.03 ms on both levels. The RTX 3080 remains to be measured.

**God rays in Outdoors [M].** RTX 4090, the machine reserved, one Gladius, 1080p native TSR (`-dpcvars=r.NGX.DLSS.Enable=0`), ray tracing, the camera looking past the ship toward a low sun so that all ray passes run at full strength. `sc.Sky.Rays` 0 against 1, legs of 5 s, medians of the GPU frame. The target is +0.5 ms (at most +0.8 ms) at Default and +0.2 ms at Low; both hold.

| Preset and quality | Rays off (ms) | Rays on (ms) | Delta (ms) | Main pass deltas (ms) |
|---|---:|---:|---:|---|
| Broken 12°, Default | 7.71 | 8.12 | +0.41 | VolumetricFog +0.18, SkyAtmosphere +0.11, MegaLights +0.05, Fog +0.03, VolumetricCloud +0.02 |
| Broken 12°, Low | 6.53 | 6.60 | +0.06 | in no named pass |
| Deck 14°, Default | 7.46 | 7.93 | +0.47 | VolumetricFog +0.18, SkyAtmosphere +0.11, MegaLights +0.05, Fog +0.03, VolumetricCloud +0.03 |
| Storm 12°, Default | 7.64 | 7.90 | +0.26 | VolumetricFog +0.18, MegaLights +0.05, Fog +0.03 |
| Clear 12°, Default | 5.80 | 6.01 | +0.21 | VolumetricFog +0.18, MegaLights +0.05, Fog +0.03 |
| Clear 55°, Default | 5.78 | 5.78 | 0.00 | none |

The RTX 3080 and 2160p remain to be measured.

One 2160p ray-traced Broken Cloud warm-up hit `DXGI_ERROR_DEVICE_HUNG` with Substrate classification and stochastic lighting active. The log shows 7.9 GB used against a 23.4 GB VRAM budget. Three identical launches and captures completed. A Run 9 ray-traced 1080p launch also hung in the same stages before the first timed preset. The retry completed.

At night the same rows hold: one light for the clouds, the moon's shadow in place of the sun's [A, step 4]. Water keeps 0.4 and 0.6 ms [A].

**The frame of the RTX 4090**, from whole frames measured in the valley at 1080p, sun at rest, no ship:

| ms | Forest, plants with bones | Forest, plants without |
|---|---|---|
| Whole frame today, with Lumen, lighting, post-processing [M] | 12.0 | 8.3 |
| Less today's sky, 0.05 [M], plus the sky in rain, 3.0 [A] | 14.95 | 11.25 |
| **Left of 16.7** | **1.75** | **5.45** |

**The smallest machine** is the RTX 3080 with 10 GB (the owner, 2026-12-30, because the memory is the tighter limit; before, the RTX 3070 with 8 GB, for which these rows were set). The rows stay as they are, and what the faster card gives is reserve until something is measured on it. What a plain RTX 3070 holds, it holds too; what fails there by a little has to be tried on an RTX 3080.

**Plainly:** what is left must hold the planet's tiles, water, a ship and the step to 4K, none of them measured, and the turning sun, which is small in steps (below). The RTX 4090 is tight or over without a ship too. Counted the other way, docs/06's rows plus a large ship's whole frame (8.5 to 8.95 ms [M]) are 20.4 to 20.85 ms in rain, with shared passes counted twice. For the RTX 3080 there is no sum: 5.0 of 33 ms are the sky's, and nothing else was ever measured on it. If it is 2.5 times slower [A], the forest above alone takes 30 ms there: it must draw fewer trees and fewer pixels, as docs/06 plans. **What gives way**, in this order: tree distance 4 km to 2 km, then the far shadow levels (both docs/06 decision 8), though the first saves only in open views (below); the cloud layer's samples and the mist's grid; dynamic resolution. In rain and fog trees could end at the canonical visibility; that too saves only where the view is open.

**The turning sun** [M, 2026-12-30, step 0: `valley-load.ps1`, the valley's plants without bones, 1080p DLSS, median GPU ms of a leg, one to three runs that differ by at most 0.02. The whole frames above are from another view in the forest, which costs more; only the differences carry over]:

| Leg | Turns every frame | At rest | In steps of 0.1° | Step frames (99th percentile) |
|---|---|---|---|---|
| Forest | 7.13 | 5.20 | 5.21 | 7.7 |
| Edge of the forest | 8.38 | 6.16 | 6.22 | 9.2 |
| Walk | 7.83 | 6.15 | 6.30 | 10.3 (at rest 7.3) |
| Far view | 4.77 | 3.86 | 3.87 | 5.1 |
| Forest at 2160p | 16.42 | 13.66 | 13.76 | 17.4 |
| Edge at 2160p | 19.88 | 15.82 | 15.96 | 21.3 |

A sun that turns in every frame costs 0.9 to 2.2 ms at 1080p and 2.8 to 4.1 ms at 2160p, because every shadow is drawn again each time. In steps it costs up to 0.15 ms; the four or five frames after a step cost 1.2 ms (far view) to 4 ms more, at 2160p up to 5.4 ms. With a day of 5 to 11 h a step of 0.1° comes every 5 to 11 s [C]. **So the sun turns in steps.** Trees that end at 2 km, 1 km or 500 m change nothing in the forest or at its edge; in the far view, 1 km before the forest, 2 km saves 0.3 ms, and with no tree left at all it is 1.1 ms.

The runtime sky holds the last drawn sun direction until the request is 0.1° away. Above 0.2° per real second it also updates when holding would leave a ten-metre caster's shadow tip 10 cm behind. Each update uses the requested direction, and a stopped clock settles to its last request.

Open: how a step looks at a low sun. The tip of a 20 m tree's shadow moves 7 cm at 45° and 1.2 m at 10°, where the edge of that shadow is about 6 m wide [C]. Step 4 shows it; smaller steps cost the same for each step. And the shadow map needs room: at 2160p the engine's 2,048 pages are too few, 4,096 are too few at the edge with steps, 8,192 suffice; its 2,097,152 Nanite nodes are too few at that edge.

**A ship outdoors** [M, 2026-12-30, WP-Y3: Cutlass Black, RTX 4090, 1080p with DLSS, noon, clear sky, median GPU ms of 8 s, in brackets the 99th percentile; repeated legs differ by at most 0.01]. The sun takes two steps a second, far more than a day needs:

| Leg | Sun at rest | In steps of 0.1° | The same view in the ship's hangar |
|---|---|---|---|
| Ray tracing, from outside | 5.31 (5.38) | 5.32 (5.92) | 7.43 |
| Ray tracing, from outside, TSR | 5.61 (5.68) | 5.61 (6.28) | 7.71 |
| Ray tracing, in the cockpit | 6.37 (6.45) | 6.36 (7.25) | 7.73 |
| Basic lighting, from outside | 5.34 (5.44) | 5.34 (6.05) | 8.64 |
| Basic lighting, from outside, TSR | 5.57 (5.66) | 5.57 (6.30) | 8.89 |
| Basic lighting, in the cockpit | 5.67 (5.78) | 5.68 (6.40) | 7.93 |

**Video memory** at 1080p [C; the shadow map and the sky capture A]: node textures 4 MB; two noise volumes of 128³ RGBA8 with mips 19; nine cloud targets of mode 0 28; sky capture 8; cloud shadow map 2 on the RTX 3080 and 6 on the RTX 4090; fog volumes, at least four, 17 at 16 px and 64 slices on the RTX 3080 and 133 at 8 px and 128 slices on the RTX 4090. Sum: about 80 MB on the RTX 3080, where docs/06's 6.7 of 10 GB becomes 6.8, and about 200 MB on the RTX 4090. **Main memory:** climate 13 MB, nodes in use under 10 [C].

## 11. Engine changes, smallest first

Each is a task with a review before it is built (WP-E1). None is needed for step 1.

| # | Change | Where | Needed for |
|---|---|---|---|
| E1 (built, WP-E1 row E1-12) | World Cache: the sun's sample times the air's transmittance and the cloud shadow. Extends docs/06's task (a) | `LumenWorldCacheDirectLighting.usf:70-76` | no bounced sun at night or under cloud |
| E2 | Distant sky light at the camera's up, not at +Z | `SkyAtmosphere.usf:1450`, one parameter | cloud ambient right away from the pole |
| E3 (built, WP-E1 row E1-12) | Fog and forward-lit translucency: the sun factor at the camera, not at the pole, and once, not twice. Extends task (b) | `LightGridInjection.cpp:2023-2028`, `BasePassPixelShader.usf:1531-1547` | canopies and mist at night |
| E4 | Cloud ambient times a sun factor per sample | `VolumetricCloud.usf:894` | the night side below the handover |
| E5 | Only if step 1 asks for it: cloud steps that grow with distance. Little code, its look uncertain | `VolumetricCloud.usf:681-692, 805-828` | near cloud in flight at a cost that fits |
| E6 | Only if step 1 asks for it: motion vectors for clouds, medium, uncertain. Mode 0 without history exists already, by a distance setting; it lacks a correction of the pixel offset that mode 2 has: a few lines | `VolumetricRenderTarget.cpp`; `.usf:311-313, 368-375, 514-521` | flight at 1,200 m/s |
| E7 | Optional: radial height in volumetric fog | `VolumetricFog.usf:140-141` | only if fog materials are not enough |

**Not possible without large work:** two atmospheres or two cloud layers at once; a third atmosphere light; sharp cloud shadows on foot; local haze values in the air.

## 12. Order of building

| Step | Shows | The number that changes the plan | Waits for |
|---|---|---|---|
| 0 Turning sun | the valley's load run as it is on `main`, sun turning against at rest; then with trees ended at 2 km, 1 km and 500 m; again with boned plants when they are merged | measured without bones (section 10): 0.9 to 2.2 ms when it turns every frame, up to 0.15 ms in steps of 0.1°. The sun turns in steps | the boned plants, for the second half |
| 1 Trial | the engine's clouds and air on a 1,000 km sphere in a flat trial world: on foot, 1,200 m/s under, through and over a deck, from a cockpit, from 300 to 3,000 km; videos | RTX 4090 [M]. The rounded material costs 1.81 ms through at 288 samples, 1.98 ms on foot at 192 and 1.70 ms above at 160. The march is 40 km. Starting mode 0 history at 4 km cut mean moving cloud error from 5.12% to 2.61% on seven approach poses with DLAA at 60 fps on the earlier material. S5 stays open until a card of the RTX 3080's class runs the trial. | nothing |
| 2 Outdoors (WP-Y3) | Shared `SCSky` with a movable sun from noon (55°) to sunset, clear, broken cloud, closed deck and storm. Clouds cast sun shadows on the ground and the ship and contribute to the sky-light capture. The viewer's menu lists Outdoors. | The layer with shadows peaks at 1.56 ms at Default and 0.64 ms at Low at 1080p [M] (section 10). `out/outdoors-clouds/video/ship.mp4` shows the moving shadow and four presets. `climb.mp4` shows the brighter crests and shaded valleys. | Released on 2027-01-01: the owner accepted the films (decision 8), and the lost device is repaired in the engine (WP-U6 section 7.3). |
| 2b Rain and snow in Outdoors ([WP-Y6](work-packages/WP-Y6-rain-and-snow.md)) | The shelter height map gates near precipitation and wet or snowy surfaces. Canopy drops use the matching opaque-only depth. Snow accumulates on upward surfaces under open sky and melts when the weather changes. Storm rain runs across exposed glass and forms distant shafts under the moving clouds. | Budget of 0.4 ms on the RTX 4090 and 1.0 ms on the RTX 3080 at 1080p (section 10) | step 2 |
| 3 Clock (built, WP-Y2) | Rust: the start label, sun and local hour as read calls, the capability bit; the stand-in body; the same sun on two machines | the sun is the same to the bit on Windows and Linux (`ucsim/tests/sky.rs`) | nothing |
| 4 A day in the valley | the sun by the clock over the forest, dusk, lifted night, moon handover, stars | whole frame at noon, dusk and night against step 0; the grey card at night that the owner accepts | steps 2 and 3; E1 and E3 for the night |
| 5 Weather in Rust (built, WP-Y5) | `sky::v1`: nodes, storms, witness on both systems; films of the whole body over three of its days at half, once and twice the storm rates; its cloud bands from orbit over one day | 1.3 to 1.4 µs a node in a batch, 7.4 to 7.9 µs cold, 0.11 µs a sample (section 6): all under the gates, so keyframes and storms stay as they are | step 3; uses latitude climate, with body-map climate available for a follow-up |
| 6 Weather drawn | in the valley: node textures, cloud shadows, haze, mist, step 2b's rain, snow and wet/snowy surfaces driven by the nodes, wind in plants, a rain bed; hour and forecast in mobiGlas. A dark board at half the visibility is seen and at twice it is not, at 100 m, 300 m, 1 km and 3 km, on every setting | bad-weather sky ms against the row; the sights that no form can draw | steps 1, 2b, 4, 5; the plant wind without jumps |
| 7 Ball | on docs/06's step 2: terminator on clouds, storms from orbit, the shell, the handover, a flight across the border of the body frame; the same storm from above and below. **What the shell has to match**, tried with the marched layer on these nodes, sun 7° high: from 520 km bands with torn, half-transparent edges, lit crests, long shadows and dark sea between them; from 60 km towers and veils. It needs about 200 samples a ray over 30 km of path: at 64 the thin edges turn to grain. On the RTX 4090 at 1080p that is 20 ms from 520 km and 33 ms from 60 km at full resolution, 5.5 and 6.1 ms traced at a quarter [M]; the row allows 1.5 ms | handover height; whole-body set at 12 or 6 km | docs/06 step 2; step 6; E2, E4 |
| 8 Weather in the rules | mean wind, gusts and shelter for ships; bots that do not see through fog; solar power; flight-through and late-join tests | replay cost per entity-tick with weather | step 5; the project's own flight model |
| 9 Later | deep snow drifts and tracks (thin lying snow moved to step 2b), dust, lightning that harms (its target from the live state, not from the seed alone), push on people | each its own brief | damage and shelter rules |

## 13. Risks

1. The cloud layer's even steps are too coarse in flight, or it smears at 1,200 m/s. Nobody has published one system for orbit, fast flight and foot with its cost.
2. The frame has no room: 1.75 ms are left on the RTX 4090 before the planet's tiles, a ship and 4K, and the frames after a step of the sun already take more than that; nothing at all is known of the RTX 3080.
3. Section 10 measures the cloud layer and shadows in Outdoors on the RTX 4090. The RTX 3080 budget and the combined planet, cloud and mist budget are still estimates.
4. Shell, layer and mist disagree in brightness or cover, and the handover shows.
5. Sight between 160 m and about 3 km has no proven form.
6. Bright sky, dark ship: a sun of 8,000 lux already clipped white from inside a hold; in Basic lighting a bright sky may leak into closed ships [A].
7. The pole habits of the engine (E2 to E4) show only away from the pole, so step 1 cannot see them.

**We give this up** if no setting at 3 ms or less on a card of the RTX 3080's class shows cloud in flight that the owner accepts (then a marcher of our own in one pass with air and rain, a large engine task); or if a node cannot be bit-equal below 20 µs in a batch (then keyframes every 10 minutes and 12 km nodes only). **Given up from the start:** clouds as cover that the rules know shape by shape; flowing weather that reacts to players; a second cloud layer or a moon's own air beside the planet's; sharp cloud shadows on foot; seasons and moon phases within an episode; fog as a rule between players; real light levels at night.

## 14. What can start now, and what waits

**Now:** step 1, whose sphere has the pole under the camera, where the engine's +Z habits are right; steps 2 and 3 side by side (step 2 waited for its clouds and is released since 2027-01-01), then 4, with E1 and E3, which are small and wanted by docs/06 anyway. Step 5's weather runs with latitude climate and can later read the body maps. **Waits:** step 0's second half, for the merge of the boned plants; the terminator on clouds, E2 and E4, the shell, the handover and node textures across real face edges, for docs/06 step 2.

## 15. Decisions of the owner, 2026-12-30

All nine as recommended, with two changes: "Outdoors" is not released before its clouds are ready (8), and of the three uses in the rules two are wanted (7).

| # | Decision | Rests on it |
|---|---|---|
| 1 | The calendar runs 1:1 with the wall clock; in an outage the world stands still | S1 |
| 2 | The big body's day is 5 to 11 h, from the seed, never a divisor of 24 h; tilt at most 10°; one moon stands nearly opposite the star, 8° to 15° off the line, and lights the nights | section 5; the generator's placement |
| 3 | Night is lifted, set by the owner's eye in step 4, once for viewer and game | S6 |
| 4 | The sky may take 2.6 ms on the RTX 4090 and 4.0 ms on the RTX 3080, 3.0 and 5.0 in rain; trees give way first. A card of the RTX 3080's class is not at hand; somebody who has one will run the package of step 1, and until then its numbers are paper | section 10; S5 |
| 5 | Everybody may forecast the weather to the last day; single clouds are picture, not hiding places. A key per day can hide the future later | S2, S3 |
| 6 | Bad weather a tenth of the time at a mean place, more in wet lands. Chosen on 2026-12-30 from the films of step 5: the rates of section 6 as they stand, neither half nor double | storm rates |
| 7 | No rule reads the weather until the project's own flight model. Wanted then: solar power, and hiding from bots in fog. Not wanted for now: storms that an operator calls | step 8 |
| 8 | "Outdoors", a place with a movable sun, comes to the public viewer **when its clouds are ready, not before**. The place may be built earlier; no package shows it until then | the release of step 2 waits for step 1 and the clouds |
| 9 | The body maps are corrected after the planet probe's PR 3 and before docs/06 step 5: tropical wind from the sunrise side, rain kept, temperature. A change of its own, with new pictures for the owner | section 5; climate |
| 10 | On 2026-12-31: "Outdoors" gets six weathers in one list (clear, broken, deck, storm, snow, blizzard); lying snow begins as a thin layer without tracks; on slower cards the reflections in puddles give way before the rain does | step 2b, `docs/work-packages/WP-Y6-rain-and-snow.md` |
