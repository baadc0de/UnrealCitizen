# Round, generated planets: the architecture

Accepted by the owner on 2026-12-29, with the nine decisions of section 15 (plan D25). It is a design: when a step of
section 13 measures something else, the step's pull request changes this document. Written against project `da3d149b` and
engine `f3a44774`; nothing was built or run for it.
**[P]** read in the code; **[C]** calculated; **[A]** assumed, to be measured.

## 1. What it is

A place on a body is an integer address on a cube-sphere lattice with posts 0.4 to 0.9 m apart. The ground there is a pure integer function of (manifest, address), then site stamps, then edits; Unreal draws the same posts.

## 2. Requirements

From the project [P docs/04:96-98, 352-359]: servers without Unreal or archive; binary64, pinned libm, no FMA; full replay only at 3 µs per entity-tick, else sampled; walker 25 µs p99.

**One cannot be met to the letter:** "sites hidden until surveyed". A client that computes contact must know a site's ground and walls before it touches them (decision 5).

**One is put off:** driving. There is no wheel rule yet, so ground vehicles come last (step 9, decision 9).

## 3. Decisions that are dear to change

| # | Decision | Reason | Overturned by |
|---|---|---|---|
| D1 | Cube sphere; `u = tan(π/4·s)` in binary64 through `libm` 0.2.16; 2^k cells a side; a shared edge belongs to the lower face | The rules already cross both systems with `libm` (`uc-rules/src/terrain.rs:16-17` [P]). A tile is an address prefix. | A witness of 10⁶ addresses differs between the systems |
| D2 | Ground = posts, one height, one diagonal, `i32` mm; order: generated, stamps, edits | The drawn mesh can equal it; an edit has a definition | The owner wants overhangs everywhere |
| D3 | Generator outside the rules digest, frozen per version | A tuning edit inside the digest voids every checkpoint (`uc-rules/build.rs:29` [P]) | Bit-equal baking cannot be held |
| D4 | Patch frames derived from the address: no registry entry, not hashed | Content frames: 65,536, fixed at creation, hashed each tick (`registry.rs:24` [P]); a body needs 1.6 million [C] | A step above 1 cm at a switch |
| D5 | Blocker shapes frozen in a kit pack, named by digest | Servers have no meshes; a game update must not move the world | Decision 1 |
| D6 | Secrets: a key per place and tier, a Merkle root in the manifest | A key holder computes alone and checks the key at once | Hand-out too slow; decision 5 |
| D7 | Edits: operations in one order, stored per edit tile, folded when long | 32 B each, checkable against limits; a raster alone is not | Battles outrun the arbiter |
| D8 | Unreal world body-fixed; up is a vector; Lumen's World Cache on | Section 5 | Section 5's two measurements |
| D9 | One quadtree; a tile is a plain mesh first, then its Nanite build | Stands with any Nanite build time | Neither holds the shadow budget |

## 4. Layers, and one post

| # | Layer | Content | Who, when | Canonical |
|---|---|---|---|---|
| 0 | Manifest | seed, generator version, bodies (R, spin, sea level, k, climate, relief range), kit and map digests, probe hash, error table, site reach (horizontal H, vertical), key root | operator | digested |
| 1 | Body maps | per face 2^(k−10) + 1 texels a side, on lattice lines 1,024 cells apart (430 to 920 m [C]), edge rows shared, read with a ring of the neighbours: height, drainage, lake depth, relief and piece choices. At 4×4 texels: rain, rock kind, sediment and coast distance | everybody, at episode start | bit-equal, checked |
| 2 | Relief, below a texel | eroded pieces of our own making, 36 sheets, 100 MB [M]; the beds of the maps' rivers; one octave of noise. Behind `post()` (WP-W7 sections 4 and 4a) | on demand | bit-equal |
| 3 | Site stamps | level, hole, exclusion | key holders | bit-equal |
| 4 | Edits | stamps, removed blockers | arbiter orders, all apply | state |
| 5 | Fields, placement | slope, soil, light, surface; one candidate per cell | on demand | blockers bit-equal |
| 6 | Chunk | 16 x 16 cells: triangles and blockers in mm | on demand, cached | derived |
| 7 | Picture | tile meshes, weights, instances, sky, water | client; disk cache 2 GB | may differ |

The four coarse grids use one byte each per four by four texels, 6.3 MB at k = 21. Rain uses steps of 1/16 mm per day. Paint derives temperature, soil depth, waterlogging and permanent snow or ice at each post. Upwind samples use the body-frame wind bands in docs/07 §5 and read the ocean surface at sea level.

**One post.** 16 texels of layer 1 through a curve that stays between its two nearest texels, the pieces over them, the rivers within reach, one octave of 3D integer noise at the post's place on the reference sphere; then stamps, then edits. A coarse post leaves out what is finer than its spacing; the manifest gives the greatest difference per level.

**Low shores and dry relief.** Generator 5 gives exposed rock joints and coves from kilometres to tens of metres. Sandy shores keep the broad beach profile and sheltered bars. The coastal pass keeps the profile around river outlets. A radial cubic fit reads the shore heights. Offshore grades vary at broader scales
than coves. The shore, streams and surface fields share an irregular body-frame lookup. Resistant outcrops survive in patches off exposed headlands,
with shoals around them. Near the ground, dune crests shorten and lower at sediment margins. Limestone
has thick risers separated by thin beds, with scree covering the feet and gullies breaking the benches.
Risers and dune lee faces widen with the tile's post spacing. Unresolved thin beds and crests fade out, and eroded pieces use smoothed sheets on coarser tiles.
Granite makes rounded shoulders. Paint 6 gives moist, gentle slopes patches of vegetation at 128 m and kilometre scales with the existing atlas layers.
The dune-supply grid is rebuilt from the stored fields and uses 1.6 MB of memory at k = 21.
The eroded pieces supply the finest relief. The remaining generic roughness has a 32 m wavelength. Deep seabed uses the map fit.

**Lakes.** The floods remember crust and terrain depressions while eroding a downhill surface. Rain and catchment flow fill eligible basins to their lowest rim. A drier basin may keep a dry pan. A radial fit rounds shallow banks, and diagonally adjacent lakebeds leave a dry sill. Lakebed texels carry the depth in place of their unused river room and stamp amplitude, so the body file stays the same size. `water_at()` and tiles give the standing water surface in millimetres.

**Marshes.** On wet, gentle banks the water stage anchors a low surface with branching creeks, pools and hummocks. Marsh strength fades with the slope, rain and sediment. The same strength wets the existing paint layers. Short unsupported cuts into larger rivers are left out of the detailed terrain.

**Sea ice.** Cold ocean patches carry ice 0.3 to 2 m above sea level away from their rims. Leads widen towards the patch margin, and pressure ridges rise along them. The rim slopes by distance from the contour and widens with post spacing. Tiles sample cover and standing water at fixed detail 16. Orbit maps use the finest ice height and normal. The ground mesh lifts submerged lead edges to within 120 mm of the water where the ice meets the lead. Ground height queries give the seabed in open water. Ships riding the sea and the shore chart use the drawn bed for wave depth. Raised lead beds are tagged on the sea mesh so their water reflects the sky with short ripples and no breaking surf. The painter uses the existing snow layer.

**Face edges.** A face reads its own map and a ring beyond each edge. Each face continues its line into its neighbour and averages both slopes at the edge. Past a corner the ghost texel extrapolates the edge line. A post shifts its place on the sphere and samples the face that holds the shifted point. Both addresses of an edge post therefore produce the same height. Erosion uses 3D Delaunay cotangent creep weights (with an isotropic 9-point interior blend) and Voronoi-flux receiver routing from true neighbour distances and dual areas, and pieces and wall slope use the face's spherical metric at each piece centre, so ridge directions do not flip across slanted face edges. The largest single-cell step across an edge stays below the ground's own change beside it [M].

A post on a shared edge or corner is still stamped, edited and hashed only under its address on the lowest face; so are its plant candidate and its edit tile.

## 5. Sphere, addresses, frames, the Unreal world

**Lattice.** `k` is the smallest with a cell of at most 1 m at the face centre: 21 at 1,000 km, 19 at 300 km, 18 at 100 km [C]. Direction = (1, u, v) / sqrt(1 + (u² + v²)), with `u` set to exactly ±1 on the edge lines: `libm`'s `tan(π/4)` gives 0.9999999999999999 [P]. Then a shared edge has one direction from either face [C; witness].

| Unit | Cells | 1,000 km | 100 km |
|---|---|---|---|
| Cell: post spacing, widest at the face centre [C] | 1 | 0.53-0.75 m | 0.42-0.60 m |
| Chunk: contact | 16 | 12 m | 9.6 m |
| Edit tile: one durable list | 256 | 192 m | 153 m |
| Patch, level 9: walker frame | 2^(k−9) | 3.07 km | 307 m |
| Key cell: tier *ground* | 4,096 | 3.07 km | 2.46 km |
| Region: tier *ore* | 16,384 | 12.3 km | 9.8 km |

Address: body 8 bits, face 3, level 5, i and j 24 each: one `u64`.

**Frames.**

| Who | Frame | Why |
|---|---|---|
| Ships, ground vehicles | body frame (`i64` µm, spins) [P]; on a pad the site's frame, as in WP-F7 | the ground rests in it |
| Walkers | patch frame: origin at the patch centre on a height rung, +Z radial | the motor needs ±4,194 m on all three axes and up = +Z (`walk/mod.rs:14`, `walk/motor.rs:210-250` [P]); up is off by at most 0.18° [C] |
| Sites, bases, wrecks | site frame, made by a durable record | authored floors are flat |

- **Patch frame id:** a `u32`: top bit, body 8, face 3, rung 2, i and j 9 each. Parent and transform are computed; only an entity's frame reference is hashed.
- **Rungs:** origins at −6,144, −2,048, +2,048 and +6,144 m; a walker changes rung when more than 3,072 m from its origin. They reach ±10.3 km [C]. A seat left above that keeps the walker in the ship's frame [A] (decision 7).
- **Switch:** in stage 6 [P], when the walker is more than 5/8 of a patch edge from the patch centre, counted in lattice cells in i or j. Each patch so reaches 1/8 of an edge past its border: 384 m, 38 m on the small moon. A trunk there has one identity, its cell address.
- **Neighbourhood: one rule for walkers, ships, vehicles and rays.** The contact set is the entity's own frame and everything of the same body whose reach box meets its query box in the body frame: ground, site shells and ships; a ship on a pad hangs under the site. Each is seen through a carrier over the nearest common frame, at most two links up and two down. Today a walker sees only ships under its own frame (`world_walk.rs:249-276` [P]). Doors, ramp lifts and seat exits use this set; an exit goes to the frame under the feet.
- **Site and patch.** A walker enters a site's frame inside its flat radius and leaves it for the patch 10 m beyond. Up differs there by at most 0.14° [C].
- **Landing on open ground.** WP-F7 leaves it out; its rest is rigid, without tilt (`WP-F7-landing.md:3115`, `:2964` [P]). Here the ship stays in the body frame. At touchdown the rules fit a plane to the ground under the gear points, raise it until no gear or hull point is below ground, and turn the ship onto it. It is Landed if three gear points then bear within the gear's tolerance, the centre of mass is over their triangle and the tilt is within the ship's limit [A: ship data]; else it stays Flying. The latch names the edit tile heads under the ship.
- **Loose bodies and creatures** have no shape, contact or gravity in the rules today (`lib.rs:216` [P]); walkers do not touch each other [P].

**The Unreal world: body-fixed, up is a vector.** The anchor is the body frame for the whole stay; patch frames are skipped as ship frames are (WP-F9 §16.1 [P]). A moving Z-up anchor would turn 2° every 29 s at 1,200 m/s [C]; each re-anchor moves 600 tiles and a million instances and invalidates their shadow pages (`VirtualShadowMapCacheManager.cpp:2151` [P]; cost [A]).

| Engine feature [P] | On a body |
|---|---|
| Kill plane at Z = −10.5 km: destroys actors on 49.5 % of the big body (`WorldSettings.cpp:109, 126`, `Actor.cpp:2418`) | bounds check off; cargo's lost-box test (`SCCargoBeacons.cpp:215-229`) by distance from the body |
| Sky light: lower hemisphere black, captured at the component (`SkyLightComponent.cpp:280, 502`) | off; carried with the camera |
| Lumen: with the World Cache no cards, integer cells from a double camera. Without it card origins are single floats, 8 cm steps at 10⁸ cm (`LumenSceneRendering.cpp:2242-2255`, `LumenCardCommon.ush:103`) | World Cache required, both machines |
| Our 97 `UpVector` uses | `UCPresent::Up(position)` |

**Overturned by** step 2: (1) at 10⁸ cm a standing camera sees 1 mm of jitter, or a lit ship interior differs as a picture from the same at the origin; (2) a full re-pose costs under 4 ms with no flash in shadows or Lumen.

## 6. Contact and queries

```rust
// Declared in uc-rules, implemented by uc-planet. Heights: i32 mm above the
// reference sphere. Chunks: i32 mm in the named patch frame.
pub trait Ground: Send + Sync {
    fn bound(&self, n: Node, o: &Overlay) -> (i32, i32);
    fn post(&self, a: PostAddr, level: u8, o: &Overlay) -> Post;
    fn blockers(&self, n: Node, o: &Overlay) -> Blockers;
    fn chunk(&self, f: PatchFrame, c: ChunkAddr, o: &Overlay) -> Arc<Chunk>;
    fn prefetch(&self, f: PatchFrame, at: PostAddr, radius_m: u32);
    fn water(&self, a: PostAddr) -> Option<i32>;
}
```

- `Overlay`: the session's edit tile heads, known stamps and held keys, from step 3 on.
- `bound` adds edit reach only where the node has edits or a tile whose head the peer lacks, and vertical site reach only where it has known stamps or lacks a key (section 8).
- A ship or a ray goes down `bound`, then coarse posts ± their level's error, then single posts and `blockers`. Only walkers build chunks. The nominal omission envelope from finest to coarsest is 0, 16, 20, 32, 47, 52, 101, 115, 170, 180, 180 and 180 m, then 2 km at map-only levels. Scale it by body relief and allow another 2 m for ice at coarser details. The ground pin checks the envelope on steep limestone at every detail.
- **Who caches:** the implementation, by (world identity, body, kind, patch frame, chunk, heads of the edit tiles it touches, digest of the known site stamps it touches). A key without a site changes no content; authority is asked of the held keys, never of the cache. The rules cache nothing.

| Asker | Path | Gate [A] |
|---|---|---|
| Walker | chunks under its box, through today's triangle path | 25 µs p99 with chunks present; a chunk 0.3-0.6 ms |
| Ship low or landing | hull box and gear against posts, blockers, and the shells and ships of the neighbourhood; a resting ship is latched | 30 µs p99 for a C2 (94 x 70 m [P]) at 300 m/s, 20 m up |
| Shot; HUD; bots | `ray`, over the same neighbourhood; `height`; bots plan on coarse posts | a 500 m grazing shot ≤ 0.5 ms |

**Shard** [C on A]. 10,000 walkers at 5 m/s need 6,000 chunks a second: 1.8 to 3.6 cores, 3 to 6 µs per walker-tick. That is above the condition for full replay, so walkers are verified by sampling (docs/04 §2.4 [P]). Chunks under a C2 would cost 1 ms a tick at 300 m/s [C]: hence posts for ships.

**Drawn against canonical.** Same posts and diagonal. Gate: 10,000 points within 50 m on the finest level of the built mesh differ by at most 1 cm.

## 7. Plants, rocks and the kit pack

- **One rule** in `uc-planet`: one hashed candidate per quadtree cell (16 cells down to 1), rocks before plants, large before small. A candidate falls if a higher-ranked one stands too near, whether or not that one survives; so any cell is computed alone.
- **The cut** comes from kit data, never a name, and never from whether the source mesh has a collision shape: three hazels have none. A slot blocks if its class is rock, or plant with a stem of at least 20 mm [A, set in step 4]. Its shape is the source's when there is one, else a capsule from stem radius and height, or a hull of the mesh.
- **Kit pack**: per slot a trunk capsule or a rock hull of at most 64 triangles in mm, sizes, an asset key; species and geology tables. `scviewer kit` writes `kit.json` from an installation; `uc-planet` compiles the pack.
- Servers hold only the pack; a client builds it and compares digests. After a game update a mesh more than 5 cm from its shape is drawn as the pack's hull.

## 8. Versions, trust, secrets

| Thing | Rule |
|---|---|
| World identity | the digest of the episode bundle (a `world` section and the manifest section). |
| Generator | `gen::v1`, `gen::v2` as frozen modules. Trusted are outputs: map digests and a probe hash. Corpus: a 10 km body |
| Fix | same output: any day. One place: an operator-signed edit. Else: the next episode |
| Checkpoint | names the edit tile heads and keys it needs; `restore` takes that overlay as an input. Today it takes none (`world.rs:1483` [P]) |

**Secret.** `key = BLAKE3(secret seed, body, tier, place)`; the place is a key cell, a site or a region. The manifest holds a Merkle root whose leaves are `BLAKE3(body, tier, place, key)`, so a proof shows no other key. 1.9 million leaves and one per site [C]. The seed is published after the episode.

| Tier | Unlocks | Given |
|---|---|---|
| *ground*, per key cell | what contact needs: stamps, exclusion, a site's frame and outer shell | when an entity of the peer is within max(300 m, 10 s at its speed) of the cell grown by H; for good with a survey grant |
| *site*, per site | contents, what a survey shows; the interior layout | by a fenced survey grant; the interior also when a walker of the peer is within 50 m of a door [A] |
| *ore*, per region | ore | by a fenced survey grant only |

**Site reach.** A site's stamps, exclusion discs and shell stay within the horizontal reach H of its centre; H is at most half the least key-cell width: 1,085 m on the big body, 868 m on the smallest [C]. So a post needs the *ground* keys of the cells within H of it, at most four, and a peer sees from the manifest alone which it lacks. Lacking one, it takes `bound` with the vertical reach, so a ship in flight never waits, and it holds no authority over an entity whose query box needs that key.

Key receipt is logged with an effective tick, as an edit is. A player's base is public, as an edit is.

**What still leaks:** a site's place and outer shape, to whoever passes within the lead. At 1,200 m/s the swath is 26 km: one modified client covers the big body in 111 hours [C].

**What is not seen:** a site without its key is not drawn (decision 5).

## 9. Changes to the ground

| | |
|---|---|
| An edit | `Stamp {address, radius ≤ 64 m, kind: crater, pit, level, ramp, depth}` or `RemoveBlocker {cell}`; 32 B with its effective tick |
| Limits [A] | within ±32 m of the generated ground; not in a foreign claim or under a site floor; a rate per player |
| Who decides | the rules check; `persistd` gives the edit one id and an effective tick (its tick plus 20 [A]; delivery is 9 ticks at p95, docs/04 §6 [P]) and appends it to every edit tile it touches in one transaction: at most six on the 100 and 200 km moons, four elsewhere. New: today's grant has one target (`grants.rs:137-146` [P]) |
| Order | every post applies stamps by (effective tick, edit id), on all tiles alike |
| At the effective tick | one function puts right every entity that meets the changed ground. A walker, ship or vehicle below the new ground is lifted along its up until clear, and loses its speed into the ground. A resting ship there, or one whose support was lowered, loses its latch: it settles by the landing rule or is Flying. Else they would fall through or hang (`walk/motor.rs:452-460`, `hull.rs:417-445` [P]) |
| Late peer | without a tile's head at the effective tick a peer has no authority over entities on it; there is no rollback (docs/04:89 [P]) |
| Stored | a list per edit tile, each record hashing the one before. Over 256 records the rules fold it into an `i16` mm raster (132 KB; ±32 m fits exactly [C]) and a removed-cell list |
| State hash | per patch a root over (edit tile, edit id, chain hash), for patches with a live entity. A latecomer gets the root, the folds and the tails; a replay finds each edit and key in the log, with its tick |

## 10. Drawing

**Tiles.** 16 levels on the big body, 48 m leaves, each with a double transform, local +Z up and float vertices from its centre. A tile splits when the camera is nearer than K of its own edges. K = 1.5: 410 tiles, to 600 with relief; K = 1.0: 250 [C]. That is near the ground; from 10 km up it is about 210 at K = 1.5, from 1,000 km 24 [C, WP-W9]. Skirts, their depth measured on the tile's edge against the neighbour one level away: the left-out table is the error of one post and covers neither two neighbours nor the straight line between two coarse posts [P]. A parent stays until all four children are ready. Texture coordinates are metres from the tile's own centre, with the tile's offset given to the material: Nanite keeps a UV with a 14-bit mantissa (`NaniteDefinitions.h` [P]).

**Nanite or plain.** A tile is drawn plain first, then as Nanite, swapped in; only the install is on the game thread. WP-U7's run-time builder (`SCRuntimeMesh`, merged) makes the Nanite form on a worker and takes its plain level out of that build, so the plain form does not come first there; the only plain build without Nanite, `BuildRuntime`, is game-thread only (`SCMeshBuild.cpp:266` [P]). A plain form built on a worker is new in WP-W9. Tiles are cached on disk by (world identity, body, kind, tile, edit heads, digest of the known site stamps, builder version). By WP-U7's Nanite build time for 8,700 triangles: up to 50 ms every tile is swapped; up to 200 ms those that have lived 2 s and all of 400 m and larger; above, only the latter. What limits the Nanite form in a flight is tiles a second, not the time of one: the speed rule asks for about 25 new tiles a second at 1,200 and at 300 m/s [C], and the builder gave, on the planet tile, 5.3 a second on one worker of the idle machine, 32.1 on 8 and 48.3 on 16 [M, WP-W9 section 4]. So a tile is queued for Nanite only when it will live longer than the queue's wait, and fast low flight is drawn mostly plain; the shadow budget is judged on both forms (WP-W9 sections 4 and 5.4).

**Speed rule.** A flight at speed v needs `4(2K+1)·v/e` new tiles a second of edge e and coarser [C]. A machine that builds N a second asks for none finer than `e = 4(2K+1)·v/N`, rounded up to a tile size. Contact is not affected.

| | 1,200 m/s | 300 m/s | Full detail below |
|---|---|---|---|
| K = 1.5, N = 30 | 12 m posts | 3 m | 90 m/s |
| K = 1.0, N = 10 | 24 m posts | 6 m | 40 m/s |

**Plants.** One instanced component per mesh and tile, from Rust arrays. **Far forest:** the same rule writes cover and colour into coarse tiles before the objects end. **Water:** tiles at the canonical sea or lake level (waves, shore and engine wash: [WP-W12](work-packages/WP-W12-living-sea.md)).

**Sky.** The renderer draws one atmosphere, the last registered (`SkyAtmosphereRendering.cpp:761, 794-804` [P]). The anchor body has one component. Its bottom sphere lies 200 m below the sea surface, or 200 m below the lowest ground on a body without sea. Airless bodies have zero air density and no sea. Other bodies' air is a limb shell material.

**Sun.** One directional light points to the pair's centre, with the sum of both colours; its direction turns with the spin, in steps of 0.1° (section 10). Never dimmed for night, it is the atmosphere's light, with `bPerPixelAtmosphereTransmittance` (`DirectionalLightComponent.h:184`).

| Wanted | What does it [P] |
|---|---|
| Night, terminator, last light on peaks, nothing lit from below | each lit pixel tests its own way to the sun against the bottom sphere and takes the air's colour (`SkyAtmosphereCommon.ush:254-275`, `DeferredLightPixelShaders.usf:174-181`) |
| Dusk | the sky takes the undimmed light (`DirectionalLightSceneProxy.h:165`, `SkyAtmosphereRendering.cpp:1934`) |
| A lit moon at night | another body is outside that shadow unless truly eclipsed [A] |
| Ground above the bottom sphere | the shadow map: the tile material is two-sided, so tiles shadow from below (`NaniteCullRaster.cpp:3183`) |
| Lumen | the World Cache takes the sun from the packed forward light, undimmed, and tests only a shadow ray into the ray tracing scene (`LumenWorldCacheDirectLighting.usf:70-76`, `LightGridInjection.cpp:1834`, `DirectionalLightSceneProxy.h:183-196`): bounced sunlight at night. **Engine task (a), built (WP-E1, E1-12):** the sun's sample goes through the air and the clouds' shadow at the hit point, and the horizon is the sea or the lowest ground (`GroundHorizonHeight`) |
| Fog, forward translucency | one factor for the whole view, for the world's +Z pole at 500 m, with no test against the ground (`LightGridInjection.cpp:2023-2028`, `SkyAtmosphereCommonData.cpp:168-255`): without air 1 all night, or not a number [C]. **Engine task (b), built (E1-12):** it is computed at the camera's place, height included, and is 0 when the sea or the lowest ground hides the sun |
| Two discs | the light's own disc off (`AtmosphereSunDiskColorScale`, `SkyAtmosphereRendering.cpp:603`); two emissive discs, each times the air's transmittance (`MaterialTemplate.ush:2317-2326`) [A] |
| Eclipse by another body | the light is scaled by the uncovered share of the pair seen from the camera, and the sky dims with it |

- The shadow cache is keyed on the exact light direction: a sun that turned every frame would never have its shadows cached, and all tiles and trees would be drawn into the map each frame (`VirtualShadowMapCacheManager.h:137-145`, `.cpp:362-385` [P]). That cost 0.9 to 2.2 ms in the valley at 1080p and 2.8 to 4.1 ms at 2160p [M]. So **the light turns in steps of 0.1°**, and the cache holds in between: up to 0.15 ms, and 1.2 to 4 ms more in the four or five frames after a step, at 2160p up to 5.4 ms (`docs/07-sky-and-weather.md` §10). On 495 terrain tiles without plants, at 1080p, a step costs 0.7 to 1.3 ms more in the first two frames [M, WP-W9 section 4]. Steps 2 and 4 measure both, the frames after a step with `r.Shadow.Virtual.Cache.ForceInvalidateDirectional 1`.
- The shadow map ends 13 to 39 km out, by internal width (`VirtualShadowMapClipmap.cpp:62-67, 246-252` [P, C]). Bodies set `r.Shadow.Virtual.Clipmap.LastLevel` to 25 (105 to 315 km).

| Budget [A] | RTX 4090, 4K upscaled | RTX 3080 10 GB, 1080p upscaled |
|---|---|---|
| Frame | 16.7 ms | 33 ms (decision 2) |
| Terrain raster; its sun shadows | 2.5; 2.5 ms | 3; 3 ms |
| Plants with their shadows; water | 3.5; 0.4 ms | 3; 0.6 ms |
| Sky with clouds, clear or cloudy; in rain (`docs/07-sky-and-weather.md` section 10) | 2.6; 3.0 ms | 4.0; 5.0 ms |
| A ship in view, whole frame | 8.5-8.95 ms at 1080p, DLAA [P WP-U6 §7.2] | not measured |
| Upscaling to the output | to 4K: not measured | not measured |
| Trees; grass | 4 km, 0.75-0.95 M instances [P]; 80 m | 1.6 km, 0.15 M; 30 m |
| Video memory, planet | 1.64 GB, of it kit textures 1.0 | 1.14 GB, of it kit textures 0.7 |
| Video memory, all | not the limit | 1.14 + shadow pool 0.51 [C] + Nanite pool 1.0 [A] + ships, Lumen, targets ≤ 4.0 = 6.7 of 10 GB |

The 4090's rows sum to 20 to 20.45 ms before upscaling, 20.4 to 20.85 in rain, with a large ship in view and shared passes counted twice [C on A] (decision 8).

**The first content: 1,000 km, with moons of 300, 200 and 100 km.** At k = 21, the ground keeps about 370 MB including 130 MB for the shared piece library [C from buffer sizes]. The generator peaks at 1.28 GB on eight threads [M, process working set]. Client disk: stored body maps 359.3 MB per 1,000 km body (342.6 MiB, 239.7 MB ground maps + 119.5 MB for six 1,024² orbit maps; reloads in 0.26 s in release) [M, 1,000 km sample pieces], tile cache ≤ 2 GB, kits 1-3 GB [A]. Bake: 30 s for the big body on 8 threads [M]. Edits: 0.15 GB a day (10,000 players, 20 an hour); folds write up to 2.5 GB a day [C].

## 11. Sites, pads, claims, interiors; asteroid fields

- A **site** has two records. From the *ground* key: address, yaw, stamps (flat to the tile's radius, blended to 1.8 times it [P]), exclusion discs, the shell environment. From the *site* key: contents and interior layout seed.
- Stamps level to the **site frame's plane**. At 500 m the sphere drops 12.5 cm at 1,000 km, 1.25 m at 100 km [C]: the flat radius is capped at min(R/400, H/1.8): 600 m on the big body, 250 m on the smallest [C].
- **Interiors** are environments that many frames may use, built when needed; today one frame binds one, at creation [P].
- **Caves:** a hole stamp leaves quads out. **Pads:** WP-F7's pad data. **A base:** a command that makes a site record, a level stamp and a site frame.
- **Claims:** centre address and range; overlap refused at the grant.

**Asteroid fields: hooks only.** The manifest's body record has a `kind`; a field takes a body id and defines its own cells under the address's body byte. A field frame is a content frame under the system root. Every cache key starts with (world identity, body, kind) (sections 6 and 10); none assumes a sphere.

## 12. Parts and interfaces

| Part | Offers |
|---|---|
| `uc-planet`, a new crate | `bake`; `impl Ground`; `tile(node)`; `scatter(node, classes)`; `sites(cell, key)`; kit pack compiler; CLI |
| `uc-rules`; digest and `RULES_VERSION` move | `Ground`, `height`, `ray`; patch and site frames; the neighbourhood; landing on ground; blockers; edit commands; environment instances |
| `uc-pack`, `ucsim` | manifest and kit sections; a session on a generated world; checkpoints with an overlay; a planet handle without a session; a capability bit |
| `uc-conformance`, `uc-bot`; `persistd` | corpus, bots on `Ground`; the edit append, keys, claims |
| Game module `Planet/`, new | selection, tile factory, instances, sky, sun, water, routes. Needs WP-U7 (merged, #211). Brief: `docs/work-packages/WP-W9-planet-in-unreal.md` |
| `scviewer-core`, `-cli`; `SCBridgeImport` | `kit`; plant and rock meshes, masters: from WP-W6 |

**From the valley (WP-W6):** species limits, scatter and the instance record move into `uc-planet` in step 4, using the
planet hash. The valley's hash, noise and fixtures stay in `uc-valley`.

**Requests to the valley** (changes to the merged WP-W6 brief, for its card): scatter takes the cell size as a parameter; `FSCTerrainTile` accepts explicit vertex positions (built: `FSCTerrainTile::Positions`); the load test passes with the sun moving; the blocking cut is the kit class, not the collision shape.

**Today's worlds** stay: the `terrain` section for Hurston through Phase 1, the valley until step 4.

## 13. Order of building

| Step | Shows | The number that changes the plan | Waits for |
|---|---|---|---|
| 1 Probe | Rust only: lattice with exact edges and the owner rule, eroded maps, pieces, rivers, `post`, `bound`, `chunk`; Linux build. Tests, each on the maps alone and on the whole generated post, owner rule off: 10⁵ points of the 12 edge lines and the 8 corners are bit-equal from every face; the largest step over one cell across an edge or corner is at most 1.5 times the largest one texel inside, over as many points; a chunk alone equals the same chunk of a larger area | post ≤ 1 µs, chunk ≤ 0.5 ms; over 1 ms: fewer octaves or 24 m chunks. The big-body post averaged 0.786 µs scattered and 0.393 µs walking. Chunks averaged 0.121 ms, with a p99 of 0.208 ms [M, idle release]. Digests agree on Windows and Linux. | nothing; valley fixtures stay, and limits, scatter and the instance record move in step 4 |
| 2 Ball | quadtree, tile factory, body, sky, sun, sea; body-fixed anchor. Legs: orbit straight down; 1,200 and 300 m/s at 200 m; stand on the equator and at 45° south; the sun table's rows, among them a ship hovering at night and one sunlit in orbit over the night side, an airless moon, dusk with a lit moon, a 5 km plateau after sunset, Lumen and fog at night; a low sun from 1 and 10 km; two bodies with air; again on a 100 km body, on both machines | terrain with its sun shadows ≤ 5 ms on the 4090, sun moving (as Nanite, on 495 stand-in tiles at 1080p: median 0.8 to 1.0, worst frame 2.4 [M, WP-W9 section 4]; plain form open); game-thread ms per tile; section 5's two measurements | nothing (WP-U7 is merged; brief WP-W9); night in Lumen and fog: engine tasks (a) and (b) of section 10 |
| 3 Stand | Rust: `Ground` with overlay and key state. A walker crosses 10 km of patches and a rung, walks down a ramp, back in, and out of a site's door; a ramp lift touches ground; a ship tries 300 points: flat ones are accepted; no accepted rest has a point below ground or under three gear points bearing. Then the game | section 6's three gates; cores per 10,000 walkers replayed cold; step at a switch ≤ 1 cm. The mean big-body bound width is 1,013 m at k−4 and 1,458 m at k−8 [M, 10,000 nodes per level]. | step 1; landing: F7 PR 2; the game: F8 PR 4, F9 |
| 4 Forest | trunks and boulders block; forest and far forest drawn | 60 fps on the 4090 with 0.75 M trees, sun moving, a ship in view; else 2 km and earlier far cover | WP-W6, steps 2-3 |
| 5 Causes | climate, lakes, soil, moons with craters; manifest. Erosion and the sea came forward into step 1 (2026-12-30) | the owner's eye beside Nyx 1; over 10 minutes: half-size maps | step 1 |
| 6 Sites | a site with pad and interior; a claim; on foot from open ground onto the pad, into a parked ship and back; a ship against a building; a site across a key cell's border with one key missing | 1,600 sites in ≤ 1 s | step 3 |
| 7 Edits | crater, pit, level, felled tree; two stamps over a tile border and a face edge; a walker and a landed ship inside a level stamp; a ship that enters rising ground after the grant; a pit under a landed ship; latecomer; replay; checkpoint | rebuild seen ≤ 0.2 s after the effective tick; append round trip | step 3, `persistd` |
| 8 Secrets | survey reveals ore and site contents | key lead at 1,200 m/s | step 6 |
| 9 Drive | a ground vehicle: wheel rays against posts | its own cost gate | step 3; a vehicle rule with its own brief |

## 14. Risks

1. Run-time Nanite is slow.
2. The frames after a step of the sun draw all its shadows again, the frame has no slack with a ship in view, and night in Lumen and fog waits for two small engine tasks.
3. A post costs more than 1 µs.
4. Derived frames and the neighbourhood reach deep into registry, walking and encoding.
5. A Z-up habit in an engine feature not listed here; Chaos at 10⁸ cm was not read.
6. The ground near the eye is smooth without its plants, rocks and material; Nanite Foliage is experimental; 10 GB is tight.
7. Edits without rollback rest on the effective tick's lead; one `persistd` transaction over several tiles was not checked.

**We give this up** if a post cannot be bit-equal below 5 µs with relief the owner accepts (then servers send ground); if neither tile path reaches 60 fps on the 4090 (then GPU displacement, an engine task); or if derived frames do not fit the replay budget.

## 15. Decisions of the owner, 2026-12-29

Before the architecture: the ground changes only by edits of its surface and by removed trees and rocks, no free tunnels;
land, walk and drive anywhere; caves only as sites; seas and lakes level, no flowing rivers at first; a player's machine
may prepare maps at the start of an episode (minutes, a few GB); the first episodes have one big planet and up to three
moons, 100 to 1,000 km in radius, which spin and do not orbit within an episode; the ground may be known from the seed,
ore and sites are hidden until surveyed; the smallest machine is an RTX 3080 with 10 GB at 1080p,
32 GB of RAM and an NVMe drive (the owner, 2026-12-30: the card for its memory, before about an RTX 3070 with 8 GB; the measure is
what players of Star Citizen and other demanding games own, not the average PC of a survey). Stars may be
binary for the eye only, so close that they are one far light with one shadow map. Asteroid fields come later, as a
system of their own.

With the architecture:

| # | Decision | Rests on it |
|---|---|---|
| 1 | The shard may send the kit pack (the collision shapes of plants and rocks) to clients, also after a game update | D5 |
| 2 | 30 fps at 1080p, upscaled, is enough on the smallest machine: RTX 3080 10 GB, 32 GB of RAM, NVMe drive | every budget in section 10 |
| 3 | Fast and low the ground is coarser: 12 m posts at 1,200 m/s on an RTX 4090, 24 m on an RTX 3080. No speed limit for it | streaming demand; flight rules |
| 4 | A generator fix that changes the ground waits for the next episode; operator edits repair single places | the fix rule in section 8 |
| 5 | A site's place and outer shape become known to a client that comes within 10 s of flight of it; its contents and interior only by survey or at the door. An unsurveyed site is not seen from afar: it appears 1.2 to 6 km away on foot, never from orbit | D6; the overlay; what orbit shows |
| 6 | If version 1's relief looks bland, eroded stamps come before the first episode | the date of relief v2 |
| 7 | Relief stays within ±10 km of the reference sphere, and nobody walks or falls freely above that until the EVA package | the rungs; the manifest's range |
| 8 | With a large ship in view the RTX 4090 keeps 60 fps; tree distance gives way first (4 km to 2 km), then the far shadow levels | step 4's gate |
| 9 | Driving comes last (step 9), under a vehicle rule with its own brief | the order of steps |
| 10 | On 2026-12-31: simulate every biome of `nyx1` (LIVE 5.0) on our generated planet with continuous blending, ground and rock kinds carried for later ore rules, and Outdoors in the viewer as many biome-and-weather places without waiting for the planet | `docs/work-packages/WP-W10-biomes.md` |

**On the relief, 2026-12-30.** Version 1's noise did look bland (decision 6), so eroded pieces came at once. Of three libraries,
our own, real elevation and both mixed, the owner chose our own. No elevation data ships.
