# WP-W7: the planet probe

**Goal:** step 1 of the architecture (`docs/06-round-planets.md`, §13 row 1; "§" is that document). The crate
`uc-planet` computes the ground of a round body from a seed: lattice, body maps, `post`, `bound`, `chunk`. No Unreal, no
archive, no game data. It ends with two numbers (a post at most 1 µs, a chunk at most 0.5 ms) and one witness line for
Windows and Linux. The rules are exact: the same seed gives the same bytes on both systems and on any number of threads.
Integers are `i64` and `>>` is arithmetic, except hash values (`z`, `S`, keys): `u64`, their `+` and `*` wrap, their `>>`
is logical. `ONE = 2^22`.

**The relief is another one since 2026-12-30.** PR 1's was noise shaped by noise maps. Its pictures showed narrow veins and
closed rings of mountains, ranges like slabs, no connected valleys. A prototype beside the crate (not in Git) replaced it:
the maps come from plates, river erosion and a rain shadow, the relief below a texel from a library of eroded pieces.
The owner saw three libraries side by side (our own pieces, real elevation, both mixed) and chose **our own**: from the air they look the
same, less ground lies in closed pits (0.6 % of the mountains, real elevation 1.3 %, nature 1.6 %), the library is
the smallest, and nothing comes from outside. PR 1's relief was never pinned; `gen::v1` is now the new one.

- **PR 1, the lattice (merged, #209):** `lattice`, `hash`, `noise`, the example `view`, `uc-bot`'s witness line.
- **PR 2, the pieces:** section 4a. The example `pieces` makes the library from a seed; `pieces.rs` reads it.
- **PR 3, the ground:** sections 3 and 4. The maps, the rivers and the post move from the prototype into the crate, PR 1's
  causes and relief go. The acceptance test is equality with the prototype, bit for bit.
- **PR 4, contact and cost:** `bound`, `chunk`, `probe_hash`; `tests/cost.rs`; the night's tests and their gate `planet`
  in `scripts/nightly.ps1` and `docs/development/testing.md`; the pinned constants; into §13 the two costs (row 1) and the
  mean width of a bound (row 3).
- All state "rules digest unchanged". The generator uses `blake3`, `libm = "=0.2.16"`, `arrayvec` for nearby beds,
  and `serde_json` for library metadata. The view example uses `png`.
  PR 2 and PR 3 do not wait for each other: PR 3 reads the prototype's library, whose format is that of 4a.

## 1. The crate
```rust
pub struct Body { pub id: u8, pub radius_m: u32, pub sea_mm: i32, pub relief_q16: u32 }
pub struct PostAddr(pub u64);   // body 8 bits (63..56), face 3 (55..53), level 5 (52..48), i 24 (47..24), j 24 (23..0)
pub struct Node(pub u64);       // the same bits. A cell: i, j < 2^level; a post: i, j <= 2^level
pub struct PatchFrame(pub u32); // bit 31 set, body 8 (30..23), face 3 (22..20), rung 2 (19..18), i 9 (17..9), j 9 (8..0)
pub struct Post { pub height_mm: i32 }  // above the reference sphere
pub struct Chunk { pub frame: PatchFrame, pub node: Node, pub triangles: Vec<[[i32; 3]; 3]>, pub z: (i32, i32) }
impl Planet {
    /// Makes the maps of all six faces: about 20 s and 1 GB for the big body on 8 threads.
    pub fn new(seed: u64, body: Body, pieces: Arc<Pieces>, threads: usize) -> Result<Planet, String>;
    pub fn k(&self) -> u8;
    pub fn post(&self, a: PostAddr, detail: u8) -> Post;          // a.level <= k, detail <= k
    pub fn left_out_mm(&self, detail: u8) -> i32;
    pub fn bound(&self, n: Node) -> (i32, i32);
    pub fn chunk(&self, f: PatchFrame, c: Node) -> Option<Chunk>; // c.level = k - 4
    pub fn probe_hash(&self) -> [u8; 32];
}
impl Pieces {
    pub fn open(folder: &Path) -> Result<Pieces, String>;         // checks the digest that the folder states
    pub fn sample() -> Pieces;                                    // two small sheets by an integer rule, for tests and the witness
    pub fn digest(&self) -> [u8; 32];
}
pub fn owner(a: PostAddr) -> PostAddr;  pub fn witness() -> String;
pub fn step(a: PostAddr, di: i32, dj: i32) -> PostAddr;           // (±1, 0) or (0, ±1)
```
- **Step 3's `Ground`** (§6) is declared in `uc-rules` and implemented here by a set of planets, one per body id. Its
  `Overlay` is **left out** now: this crate does not depend on `uc-rules` yet, and stamps and edits apply after these
  functions. `blockers`, `prefetch`, `water`, caches and `Arc` come with step 3.
- **Nothing moves out of `uc-valley` now.** Its hash folds the seed to 32 bits, one draw serves a cell's rock and its
  plant, and its bytes are fixtures that the valley's other parts build on: they stay. The probe counts in binary fixed
  point, the valley in ppm: neither crate needs the other. Limits, scatter and the instance record move in step 4, onto
  this crate's hash, with new fixtures.
- **Outside the rules digest** (§3 D3): `tests/outside_digest.rs` reads `../uc-rules/build.rs` and the manifests of
  `uc-pack`, `uc-protocol`, `uc-core`, `uc-rules`. The script names exactly those four; none of the five files contains
  `uc-planet`. The crate keeps overflow checks: in tests an overflow panics; only hash values wrap.
- **Bodies** have a radius of 100 to 1,300 km (the owner's are 100 to 1,000) and `relief_q16 <= 65,536`. The internal
  10 km corpus body serves the witness and fast tests. The scale multiplies the generated height about sea level, including
  the maps, pieces and beds.
- **Floats** serve directions, frames, the maps' tables of places and the making of the pieces. The generator uses binary64
  with `libm::tan`, `libm::atan`, `libm::sqrt` and `libm::round`, with no fused operations.
  Ghost heights and the ground arithmetic use integers. `#![forbid(unsafe_code)]`.

## 2. The lattice

- **k** is the smallest `k >= 12` with `1_570_797 * radius_m <= 1_000_000 << k`: 14 at 10 km, 18 at 100 km, 19 at 200
  and 300 km, 21 at 1,000 km. A cell at the face centre is at most 1 m wide, about 0.75 m at 1,000 km. `N = 2^k`.
- **Faces:** `a = face >> 1`; `s = 1` for an even face, `-1` for an odd one; with unit vectors `e`: `Nv = s*e[a]`,
  `Uv = e[(a+1)%3]`, `Vv = s*e[(a+2)%3]`, so `Uv x Vv = Nv`.
- **Direction** of line indexes `(i, j)` on a grid of `n` intervals (posts: `n = 2^level`; texels: `n = 2^(k-10)`,
  indexes -2..=n+2), and the **place** P:
```text
coord(x) = -1.0 if x == 0;  1.0 if x == n;  else libm::tan(FRAC_PI_4 * ((2*x - n) as f64 / n as f64))
u = coord(i);  v = coord(j);  r = libm::sqrt(1.0 + (u*u + v*v));  c = [1.0 / r, u / r, v / r]
d[a] = s * c[0] + 0.0;  d[(a+1)%3] = c[1] + 0.0;  d[(a+2)%3] = s * c[2] + 0.0
P[x] = libm::round(d[x] * (radius_m * 1024) as f64) as i64          the place, in units of 2^-10 m
```
- **The edge rule** is `coord`'s first two cases: `libm::tan(FRAC_PI_4)` is not 1. A shared edge has the same bits
  from both faces: `tan` is odd, the sum commutes, a sign change is exact, and `+ 0.0` turns the -0.0 that one face
  gets at an edge's middle into 0.0.
- **Cube point** of a post at level L (`n = 2^L`): `Q = n*Nv + (2i - n)*Uv + (2j - n)*Vv`. Face `f` holds it when
  `Q . Nv_f == n`; its indexes there are `((Q . Uv_f + n) / 2, (Q . Vv_f + n) / 2)`.
- **Owner:** the lowest face that holds Q. An edge post has two holders, a corner three; a level has `6*n*n + 2` owners.
- **Step** along `D` (one of `±Uv`, `±Vv`): `Q' = Q + 2*D`. If `|Q' . D| > n` it crosses: `Q' = Q - 2*Nv`, on the face
  whose normal is `D`. `step` returns the address on the face it lands on, not the owner's. A corner post has three
  neighbours: its two outward steps give addresses on different faces with the same owner.
- **Patch frame** (PR 1, for the witness): patch `(pi, pj)` of level 9; rung 0..3 with origins at -6,144, -2,048, 2,048, 6,144 m.
```text
Z = direction(face, 2*pi + 1, 2*pj + 1) on the grid of 1,024;   t = Z[(a+1)%3];   X' = e[(a+1)%3] - t*Z
X = X' / libm::sqrt((X'0*X'0 + X'1*X'1) + X'2*X'2);   Y = [Z1*X2 - Z2*X1, Z2*X0 - Z0*X2, Z0*X1 - Z1*X0]
O = Z * (radius_mm + rung_mm) as f64;   a post (d, h):  E = d * (radius_mm + h) as f64 - O
local = [dot(E, X), dot(E, Y), dot(E, Z)],  dot(p, q) = (p0*q0 + p1*q1) + p2*q2,  each through libm::round to i32
```
- **Chunk** uses the node `(ci, cj)` of level `k-4` and 17 by 17 finest posts at detail k. For `b` in 0..16, then `a`
  in 0..16, with `p00 = (16ci+a, 16cj+b)`: triangles `[p00, p10, p11]`, `[p00, p11, p01]`, outward. Vertices are `local`
  in the named frame, which may lie on another face; `z` is the least and the greatest local Z; `None` if a coordinate
  leaves ±2^23 mm. It may compute `coord` once per row and column, but must equal `post` vertex by vertex. No cache.

## 3. Body maps

- A face's map has `2^(k-10) + 1` texels a side (2,049 at 1,000 km, one texel 540 to 770 m). Texel `t` lies on lattice line
  `1,024*t`; both faces hold the same texel values along an edge. In the reader's ghost ring, each face continues its line into
  its neighbour. The across-edge slope averages the readings from the two faces.
- **A texel holds** height, water (texels drained, weighted by rain), strength of the fine detail, eight landscape weights
  (alpine, glacial, fluvial, old, arid, canyon, volcanic, plain) and whether a river crosses the cell at its corner.
- **How they are made**, in whole numbers, coarse to fine over five grids: plates and old belts give uplift, hot spots
  volcanoes; rivers erode and lay down sediment, implicitly, in the order of drainage; slopes stop at the angle of rest of
  their landscape; after the second grid a rain shadow along the winds; from the third grid on every place is
  read a little shifted, so that valleys do not follow the lattice. Then seas (a body of water under a thousandth of the
  sphere is land), river mouths with a floor, coasts without knobs and islets of one texel.
- **All six faces at once**, on the given number of threads, with the same bits for any number. Rivers cross face edges.
- **Smaller bodies** take the same rules with fewer texels. A moon without water needs causes of its own (craters, lava):
  step 5, not here. Lakes, soil and ids come with step 5 too.

## 4. The ground of a post: `gen::v1`

- **Hash.** `mix`, the SplitMix64 finaliser, wrapping: `z = (z ^ z>>30) * 0xBF58476D1CE4E5B9; z = (z ^ z>>27) *
  0x94D049BB133111EB; z ^ z>>31`. The body seed adds `0x9E3779B97F4A7C15 * (body_id << 32)` to the episode seed.
  Maps take salted streams from that seed; the post noise takes streams one block later. Piece choice and ledges hash the body seed directly.
- **Noise** `gnoise(S, P, m)`, gradient noise in cells of `2^m` units, result in Q22: as in PR 1 (`noise.rs`).
- **A post, from the outside in.** Everything is a sum of whole numbers over the maps, the pieces and the post's place P:
  1. the place is shifted by noise (some hundred metres), and everything below reads the shifted place;
  2. the maps' height between the texels: a curve that never leaves the range of the two texels around it;
  3. **pieces**: one texel in four carries a piece six texels wide, chosen by landscape and by the shape of the map under it, with
     eight turns and mirrors, blended; the same sheets again at an eighth of the size, turned down the slope;
  4. **rivers** from three texels of water on: a falling curve links the two texels, with up to 2 mm of fixed-point rounding.
     The ground beside a river comes down to its line, and the allowed height of pieces above the line grows with distance.
     River distances use a nominal texel width, so the four-by-four neighbourhood works at each body size;
  5. four octaves of noise from 32 to 4 m; all detail fades out within 30 m of the sea's level.
- **Coarser details** are relative to the texel grid. On the 1,000 km body, details 10 and 11 use the ground of detail 12,
  including the large pieces and beds. Below detail 10 the post uses the maps and their diagonal cuts. The error table
  holds measured greatest differences with a margin; a night's test looks for a post that breaks it.
- **Bounds** cover the node at every detail, including its boundary. The reader envelopes the shifted node, collects
  map and river texels and possible pieces on the faces the node can reach, and adds conservative relief intervals.
  Piece intervals include the filter footprints of the coarse sheets and the cubic interpolation weights.
- **No settings.** The prototype read its strengths from the environment; in the crate they are constants with their unit
  and a line that says what they do. Trials that were off by default do not come along.

## 4a. The pieces

- **36 sheets** of 1,024 x 1,024 posts of 32 m, of eight landscapes, each from a landscape and a seed by a program of
  ours: uplift, rivers, slopes at rest, layered rock of two strengths, sediment, ice, volcanoes, on a square of 41 km from 256 m down to
  16 m cells. No elevation data and no game data enter it.
- A sheet stores heights at 43 by 43 nodes and the detail between them in decimetres, with three coarser copies.
  `src/cut.rs` defines the format and the curve used to cut the sheets.
- The maker uses one thread per sheet and `libm` for powers, roots and sines. All 36 sheets match on Windows and Linux.
- `cargo run --release -p uc-planet --example pieces -- <folder>` makes the library and prints its digest.
  `Pieces::open` checks the digest in `sheets.json` against the pinned digest and hashes the six data files in format order.

## 5. Digests and versions

- `gen::v1` covers sections 3 to 4a. `tests/pin.rs` holds the loaded map digest, the library digest and the probe hashes.
  The map digest packs the heights, strength, water and river fields in face and row order, including ghosts, then the
  rain grid. A change
  of output changes the constant in the same pull request and says so. The freeze (§3 D3)
  begins with the first world that is stored or shared, at the earliest when step 5 is accepted.
- The opt-in `planet::pin::library_posts` test reads the crate-made library from `UC_PLANET_PIECES` and checks
  the seed-1, ID-0 body's post digest using the original fixture label.
- Bodies, seed `0x7C3A_91E5_0000_0001`: **moon** `{2, 100,000 m, sea 0, relief 16,384}`; **big** `{3, 1,000,000 m, sea 0,
  relief 65,536}`. The **corpus** body is `{0, 10,000 m, sea 0, relief 65,536}`. The witness uses `Pieces::sample()`.
- **Probe hash:** BLAKE3 `derive_key("UnrealCitizen planet probe v1")` over, little endian: (1) seed, id, radius, sea,
  relief, k, in their types; (2) per face, `q` in 0..1024: `z = mix((face << 32 | q) + 1)`, `i = z % (N+1)`, `j = (z >>
  32) % (N+1)`, but for `q % 16` = 0, 4, 8, 12: `i = 0`, `i = N`, `j = 0`, `j = N`; the height at detail k, then at
  k-6, as `i32`; (3) faces 0 and 1: the corners (0,0), (N,0), (0,N), (N,N), each likewise; (4) per face, `q` in 0..4:
  `z = mix((1 << 41 | face << 32 | q) + 1)`, the chunk `(z % 2^(k-4), (z >> 32) % 2^(k-4))` in the frame of its own
  level-9 patch, rung 1, with 4,608 coordinates. The probe encodes rounded, saturating i32 coordinates even when
  the body's sea offset puts them outside the collision frame's range.
- **Lattice hash:** `derive_key("UnrealCitizen planet lattice v1")`, the big body, no map made. 1,000,000 posts: `z =
  mix(q + 1)`, face `q % 6`, `i = z % (N+1)`, `j = (z >> 32) % (N+1)`, and for `q % 8 == 0` `i = 0` or `N` by `z >>
  63`; of each `d` as three `to_bits()`, then P as three `i64`. Then 1,000 frames: `z = mix((1 << 42 | q) + 1)`, face
  `q % 6`, patch `(z % 512, (z >> 32) % 512)`, rung `z >> 62`; X, Y, Z, O as `to_bits()`. The bits are hashed because
  P hides them: other last bits in every direction moved no place of the million.
- **Witness** prints `planet lattice=<64 hex> probe=<64 hex>` after the valley's line in `uc-bot`. The probe uses
  the corpus body. `uc-bot --planet-witness` prints this line alone.

## 6. Pictures

`cargo run --release -p uc-planet --example view -- <library> <dir>` draws the seed-1 body from nine fixed viewpoints.
With `--climate` it also draws whole-body height, rain, temperature and river panels. It reports mean rain and the
area share of land below 1 mm per day.

## 7. Tests

Fast, each under a second in a process of its own, on the corpus body with `Pieces::sample()`:

| Test | Catches |
|---|---|
| `lattice::*`, `outside_digest` (PR 1) | another edge rule or face frame; the generator in the digest |
| `maps::one_and_three_threads`, `maps::edges_agree` | an order of threads in the maps; a texel of an edge that differs by face |
| `maps::water_runs_down` | a land texel without a lower neighbour; a river texel without a lower one that has its water |
| `ground::posts_agree_on_edges` | edges from both faces, corners from three |
| `ground::steps_across_edges` | the largest step over one cell across an edge against the largest inside: a cliff, a crease |
| `rivers::tests::beds_never_rise` | a river that has to climb |
| `ground::coarse_levels_keep_the_table`; `ground::seeds_use_all_64_bits` | a table that understates; a folded seed |
| `pieces::damaged_library_is_refused`; `erode::small_squares_are_pinned` | a file cut short or changed; another bit in the maker |
| `cut::*` | a sheet that does not give its ground back; an order of threads in the library; a digest that is not the files' |
| `pin::vectors` | another hash, noise or spline |
| `ground::bounds_hold`, `ground::chunk_alone`, `pin::probe` | a bound that is too tight; state that depends on order; a change that nobody stated |

The nightly `planet` gate makes the real library when absent and shares one big body across `pin::big_ground`'s
checks. They cover 100,000 edge posts and all corners, 10,000 bounds, 64 chunks including four at corners,
the error table at every detail, and the 1% limit on mountain ground in pits over 2 m.
**Equality with the prototype** (PR 3) is run once by its author and reported: maps and posts, with the prototype's own library.

## 8. The two measurements (PR 4)

`tests/cost.rs`, `#[ignore]`d, found and run by `scripts/cost.ps1`: release, one at a time, an idle machine. The big
body, prepared before the query clocks start. Scattered positions use `mix(q)` on all faces, and walking posts
are one cell apart. Each of 2,000 scattered chunks is built once. The width is the mean of `hi - lo` over
10,000 scattered nodes per level. `face_s` is the preparation time for maps, rivers and fitted pieces divided by six.
```text
UCPLANET_POST_COST posts=1000000 scattered_ns=<mean> walk_ns=<mean> face_s=<mean per face>
UCPLANET_CHUNK_COST chunks=2000 mean_us=<..> p99_us=<..>
UCPLANET_BOUND_WIDTH k4_mm=<mean at level k-4> k8_mm=<mean at level k-8>
```
**Expected** (the prototype, on a machine with other work): 0.81 µs a scattered post on land, 0.52 µs in a walk, 0.75 µs in
mountains; the maps 18 to 23 s on 8 threads, the choice of the pieces 7 s; 223 MB kept, 0.9 GB while they are made. A bound is
wide, about 1.5 km at the finest levels, because it takes the greatest detail that a piece can have there.
**What follows** (§13 row 1). `scattered_ns` up to 1,000 and `mean_us` up to 500: step 3 starts. A post over 1 µs:
report where the time goes; the remedy is a leaner reading of pieces and rivers, then fewer octaves, which moves the pin. A chunk over 0.5 ms: report; over
1 ms: fewer octaves or 24 m chunks, the owner's choice. The tests print and do not assert.

## 9. Not in this step, and when to stop

- **Do not** change `uc-valley`, `uc-rules`, `uc-pack` or any file the digest reads; add a pack section, a manifest, an
  allocation or an Unreal file; change the shape of the ground beside equality with the prototype; cache chunks; read
  game data, elevation data or anything that is not made by the crate.
- **Step 2:** quadtree, tile meshes, sky, sea. **Step 3:** `Ground` and `Overlay` in `uc-rules`, the planet set, caches,
  blockers, `water`, walkers on patch frames, rungs, switches. **Step 4:** scatter. **Step 5:** climate, lakes,
  soil and the other texel fields, moons.
- **Stop and report** when the witness differs between Windows and Linux (the answer is an integer mapping, a new
  design); when `edges_have_one_direction` fails with the rules as written; when the ground differs from the prototype and the cause is not found;
  when a bound fails; when a cost is over its limit; when a picture shows a seam at a face edge or a grid.

## 10. What is known and stays

Seen in the prototype's pictures and measured; none of it holds up this step, each is for the triage or for step 5:

- single pits up to about 100 m deep; three cells of the big body where two rivers cross from corner to corner;
- valley walls near by are smooth, and the ground at one's feet has little form: rocks, stones, grass and material carry that;
- thin ribs of rock beside some rivers; patches of sand with corners at the mouths of brooks;
- mountains at the maps' scale are somewhat steeper than in nature, and fewer texels are valleys;
- from orbit some stripes along the lattice on the plains.
