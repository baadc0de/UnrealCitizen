# WP-W7: the planet probe

**Goal:** step 1 of the architecture (`docs/06-round-planets.md`, §13 row 1; "§" is that document). A new Rust crate,
`uc-planet`, computes the ground of a round body from a seed: lattice, lazy body maps, `post`, `bound`, `chunk`. No
Unreal, no archive, no game data. It ends with two numbers (a post at most 1 µs, a chunk at most 0.5 ms), one witness
line for Windows and Linux, and five pictures for the owner. The rules are exact: two implementers get the same
bytes. Integers are `i64` and `>>` is arithmetic, except hash values (`z`, `S`, keys): `u64`, their `+` and `*`
wrap, their `>>` is logical. `ONE = 2^22`.

- **PR 1, the ground:** `crates/uc-planet` (modules `lattice`, `hash`, `noise`, `spline`, `gen::v1`, `map`, `planet`;
  the example `view`); the fast tests, `pin::big_vectors`; `uc-bot`'s witness line; `uc-planet` in `scripts/build_linux.sh`;
  `[profile.dev.package.uc-planet] opt-level = 3`; the layout in `AGENTS.md`; in `docs/06` §12 and §13 row 1: limits,
  scatter and the instance record move in step 4, hash and noise do not. The owner sees the pictures before PR 2.
- **PR 2, contact and cost:** `bound`, `chunk`, `probe_hash`; `tests/cost.rs`; the night's tests and their gate
  `planet` in `scripts/nightly.ps1` and `docs/development/testing.md`; the pinned constant; into §13 the two costs
  (row 1) and the mean width of a bound (row 3).
- Both state "rules digest unchanged". Dependencies: `blake3`, `libm = "=0.2.16"`; dev only: `png` (the lock's 0.18).

## 1. The crate
```rust
pub struct Body { pub id: u8, pub radius_m: u32, pub sea_mm: i32, pub relief_q16: u32 }
pub struct PostAddr(pub u64);   // body 8 bits (63..56), face 3 (55..53), level 5 (52..48), i 24 (47..24), j 24 (23..0)
pub struct Node(pub u64);       // the same bits. A cell: i, j < 2^level; a post: i, j <= 2^level
pub struct PatchFrame(pub u32); // bit 31 set, body 8 (30..23), face 3 (22..20), rung 2 (19..18), i 9 (17..9), j 9 (8..0)
pub struct Post { pub height_mm: i32 }  // above the reference sphere
pub struct Chunk { pub frame: PatchFrame, pub node: Node, pub triangles: Vec<[[i32; 3]; 3]>, pub z: (i32, i32) }
impl Planet {
    pub fn new(seed: u64, body: Body) -> Result<Planet, String>;  // radius_m in 10,000..=1,300,000, relief_q16 <= 65,536
    pub fn k(&self) -> u8;
    pub fn post(&self, a: PostAddr, detail: u8) -> Post;          // a.level <= k, detail <= k
    pub fn left_out_mm(&self, detail: u8) -> i32;
    pub fn bound(&self, n: Node) -> (i32, i32);                   // PR 2, as the two below
    pub fn chunk(&self, f: PatchFrame, c: Node) -> Option<Chunk>; // c.level = k - 4
    pub fn probe_hash(&self) -> [u8; 32];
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
- **Floats** serve directions and frames only: binary64, `libm::tan`, `libm::sqrt`, `libm::round`; no `f32`, no
  `mul_add`, no `std` float method. Operations in the order written, one rounding each. `#![forbid(unsafe_code)]`.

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
- **Chunk** (PR 2): the node `(ci, cj)` of level `k-4`, 17 x 17 finest posts at detail k. For `b` in 0..16, then `a`
  in 0..16, with `p00 = (16ci+a, 16cj+b)`: triangles `[p00, p10, p11]`, `[p00, p11, p01]`, outward. Vertices are `local`
  in the named frame, which may lie on another face; `z` is the least and the greatest local Z; `None` if a coordinate
  leaves ±2^23 mm. It may compute `coord` once per row and column, but must equal `post` vertex by vertex. No cache.

## 3. Body maps

- A face's map has `2^(k-10) + 5` texels a side. Texel `t` lies on lattice line `1,024*t`; the edge lines are texels of
  both faces; two border texels lie beyond each edge. A texel is `[i32; 3]`, interleaved, 12 bytes: base height `h`
  mm, relief amplitude `amp` mm, ridge share `mu` (65,536 is 1). The other fields come with step 5.
- **Made lazily, a whole face at once,** by the first post that needs it (`OnceLock` per face, one thread). Every
  texel, border too, is `causes(P)` at its own place: beyond an edge section 2's formula gives a direction on the
  neighbour, so no face reads another and both faces make an edge texel from the same numbers. Step 5's bake replaces
  `causes` by data and fills borders from the holding face (§4).
- **Spline.** For finest indexes `(i, j)`: `ti = i >> 10`, `fi = i & 1023`, likewise `j`. Weights, sum 2^31:
```text
W0 = -f^3 + 2048 f^2 - 1048576 f      W1 = 3 f^3 - 5120 f^2 + 2147483648
W2 = -3 f^3 + 4096 f^2 + 1048576 f    W3 = f^3 - 1024 f^2
value = (sum over a of W_a(fi) * (sum over b of W_b(fj) * T[ti-1+a][tj-1+b]) + 2^61) >> 62
```
Inner sums in `i64` (below 2^55), the outer in `i128` (below 2^86): exact, one rounding. `W_a(f) = W_(3-a)(1024 - f)`
and `f = 0` reads one line only, so both faces give one value on an edge, also when one counts the other way.

## 4. The relief: `gen::v1`

- **Hash.** `mix`, the SplitMix64 finaliser, wrapping: `z = (z ^ z>>30) * 0xBF58476D1CE4E5B9; z = (z ^ z>>27) *
  0x94D049BB133111EB; z ^ z>>31`. A stream, made once per planet: `S(salt) = mix(seed + 0x9E3779B97F4A7C15 *
  (((body_id << 32) | salt) + 1))`. The whole 64-bit seed enters, and `mix` is one-to-one.
- **Noise** `gnoise(S, P, m)`: gradient noise in cells of `2^m` units (m = 12 is 4 m), result in Q22. The first line
  shifts each stream's cells, so that octaves share no cell wall (shared walls drew a faint grid in the model):
```text
Q[x] = P[x] + (mix(S + x + 1) & (2^m - 1)), x in 0..3, made once with the stream;  c = Q >> m;  f = Q & (2^m - 1)
t = f << (22 - m) if m <= 22 else f >> (m - 22);  w = (((t*t) >> 14) * (3*ONE - 2*t)) >> 30
corner (dx, dy, dz) in {0,1}^3:  key = ((c.x+dx) & M) | ((c.y+dy) & M) << 21 | ((c.z+dz) & M) << 42,  M = 2^21 - 1
  g = GRAD[mix(S ^ key) >> 60];  dot = g.x*(t.x - dx*ONE) + g.y*(t.y - dy*ONE) + g.z*(t.z - dz*ONE)
lerp(p, q, w) = p + (((q - p) * w) >> 22): along x for the four (dy, dz), then y, then z; clamp to [-ONE, ONE]
GRAD = (1,1,0) (-1,1,0) (1,-1,0) (-1,-1,0) (1,0,1) (-1,0,1) (1,0,-1) (-1,0,-1)
       (0,1,1) (0,-1,1) (0,1,-1) (0,-1,-1) (1,1,0) (0,-1,1) (-1,1,0) (0,-1,-1)
ridged(n):  a = |n|;  if a < ONE >> 4 { a = ((n*n) >> 19) + (ONE >> 5) };  s = ONE - a;  2*((s*s) >> 22) - ONE
smooth16(x, lo, hi):  t = clamp(((x - lo) * 65536).div_euclid(hi - lo), 0, 65536);  (t*t*(3*65536 - 2*t)) >> 32
```
- **Nothing overflows** at 1,300 km: |Q| < 2^32 with the warp; cell indexes below 2^19 fit 21 bits; `t*t` < 2^44; the
  fade product < 2^54; a dot <= 2^23; a lerp product < 2^46; every product below < 2^50; texels < 2^23.
- **Causes** of a texel. `M = floor(log2(radius_m * 1024))`: 29 at 1,000 km (524 km), 23 at 10 km. Sums run from the
  largest octave down, `idx` from 0. Constants in mm, each used as `(constant * relief_q16) >> 16`: CONT 2,500,000;
  HILL 180,000; LIFT 900,000; MASSIF 600,000; AMP0 120,000; AMPH 140,000; AMP1 360,000.
```text
cont   = sum, m = M..=23:           gnoise(S(200+m), P, m) >> idx
ranges = sum, m = min(M,27)..=23:   gnoise(S(300+m), P, m) >> idx
for m = min(M,25)..=23:  n = gnoise(S(400+m), P, m);  hills += n >> idx;  massif += ridged(n) >> idx
land = smooth16(cont, -ONE/16, ONE/8);   r = ONE - 2*|ranges|
mu   = (smooth16(r, 5*ONE/8, 15*ONE/16) * land) >> 16;   foot = (smooth16(r, ONE/4, 3*ONE/4) * land) >> 16
h    = ((cont*CONT) >> 22) + ((hills*HILL) >> 22) + ((mu * (LIFT + ((massif*MASSIF) >> 22))) >> 16)
amp  = AMP0 + ((AMPH*foot) >> 16) + ((AMP1*mu) >> 16)
```
- **A post** at detail `d`: `base = spline(h)`, `A = max(spline(amp), 0)`, `rho = clamp(spline(mu), 0, 65536)`,
  `m_min = max(12, k - d + 12)`, `acc = 0`; the first three lines only if `m_min <= 22`:
```text
P' = P + [(gnoise(S(500+x), P, 22) * 786432) >> 22 for x in 0..3]                  the warp, up to 768 m
w = ONE;  for m = 22 down to m_min, idx from 0:   n = gnoise(S(100+m), P', m);  v = n + (((ridged(n) - n) * rho) >> 16)
    acc += (((v*w) >> 22) * G[idx]) >> 16;   w = clamp((w * (v + ONE)) >> 22, ONE/4, ONE)
G = [65536, 24576, 9216, 3456, 1296, 486, 182, 68, 25, 9, 3]                       3/8 an octave; sum 104,853
height = clamp(base + ((A*acc + 2^21) >> 22), -10,000,000, 10,000,000)
```
- **Octaves:** relief from 4 km to 4 m on every body (m 22..=12); causes from 8 km up to M. A coarse level leaves out,
  from the fine end, the octaves shorter than four of its posts; the warp stays while one octave is left.
- **What there is to see:** continents and a sea from `cont`; ranges where `ranges` crosses zero, lifted and ridged;
  foothills around them; rolling plains. `w` takes detail out of valley floors, the warp bends the ridges. In the
  model: slopes of about 2° on plains, 7° in foothills, 28° in mountains (99th percentile 42°), 5 cm of roughness from
  cell to cell there; face 0 of section 6's body spans -2,497 to 3,302 m with 36 % land.
- **Error table, a stated sum.** A term of `acc` is within `±64*G[idx]`. With `A_sup = A_max + ceil(9*(A_max -
  AMP0)/32)` and `A_max = AMP0 + AMPH + AMP1`: `left_out_mm(d) = ((A_sup * sum of the left-out G) >> 16) + 1`, or 0 when
  nothing is left out, and `|post(a, d) - post(a, k)| <= left_out_mm(d)`. At relief 65,536 (`A_sup` 760,625), from k
  down: 0, 35, 140, 430, 1,219, 3,331, 8,972, 24,014, 64,125, 171,088, 456,322 mm, and 1,216,947 mm from k-11 on.
- **`bound`** of the cell `(a, b)` at level L, `s = 2^(k-L)`: over texels `t0-1 ..= t1+2`, `t0 = (a*s) >> 10`,
  `t1 = ((a+1)*s) >> 10`, likewise for b, take `lo`, `hi` of `h` and `ah` of `amp`. The spline's negative weights sum
  to at most 9/32. So with `o = (9*(hi - lo) + 31) / 32`, `oa = (9*(ah - AMP0) + 31) / 32` and
  `r = (((ah + oa) * 104853) >> 16) + 1` the bound is `(lo - o - r, hi + o + r)`, clamped to ±10,000,000. It holds for
  every post of the closed cell at every detail by this sum; the test only confirms it. It scans the texels, and it is
  wide (`r >= 1.6 AMP0`: 0.9 km on the big body for a chunk with a metre of ground in it). Step 3, whose ships and
  rays go through it, bounds the coarse octaves at the node and adds a pyramid; so no hash holds a bound.

## 5. Digests and versions

- `gen::v1` is sections 3 and 4, **pinned, not yet frozen:** `tests/pin.rs` holds the corpus probe hash from PR 2 on.
  A change of output changes that constant in the same pull request and says so. The freeze (§3 D3) begins with the
  first world that is stored or shared, at the earliest when step 5's bake, still `gen::v1` (§4), is accepted.
- Bodies, seed `0x7C3A_91E5_0000_0001`: **corpus** `{1, 10,000 m, sea 0, relief 4,096}`; **moon** `{2, 100,000 m,
  sea -10,000,000, relief 16,384}`; **big** `{3, 1,000,000 m, sea 0, relief 65,536}`.
- **Probe hash:** BLAKE3 `derive_key("UnrealCitizen planet probe v1")` over, little endian: (1) seed, id, radius, sea,
  relief, k, in their types; (2) per face, `q` in 0..1024: `z = mix((face << 32 | q) + 1)`, `i = z % (N+1)`, `j = (z >>
  32) % (N+1)`, but for `q % 16` = 0, 4, 8, 12: `i = 0`, `i = N`, `j = 0`, `j = N`; the height at detail k, then at
  k-6, as `i32`; (3) faces 0 and 1: the corners (0,0), (N,0), (0,N), (N,N), each likewise; (4) per face, `q` in 0..4:
  `z = mix((1 << 41 | face << 32 | q) + 1)`, the chunk `(z % 2^(k-4), (z >> 32) % 2^(k-4))` in the frame of its own
  level-9 patch, rung 1: 4,608 coordinates.
- **Lattice hash:** `derive_key("UnrealCitizen planet lattice v1")`, the big body, no map made. 1,000,000 posts: `z =
  mix(q + 1)`, face `q % 6`, `i = z % (N+1)`, `j = (z >> 32) % (N+1)`, and for `q % 8 == 0` `i = 0` or `N` by `z >>
  63`; of each `d` as three `to_bits()`, then P as three `i64`. Then 1,000 frames: `z = mix((1 << 42 | q) + 1)`, face
  `q % 6`, patch `(z % 512, (z >> 32) % 512)`, rung `z >> 62`; X, Y, Z, O as `to_bits()`. The bits are hashed because
  P hides them: other last bits in every direction moved no place of the million.
- **Witness,** printed by `uc-bot` after the valley's line: `planet lattice=<64 hex> probe=<64 hex>`, the probe of the
  corpus body. PR 1 prints `posts=` in place of `probe=`: the same hasher over (1) to (3). About 0.3 s.

## 6. Pictures (PR 1)

`cargo run --release -p uc-planet --example view -- <dir>` writes five PNGs of the model's body, seed 1,
`{1, 1,000,000 m, sea 0, relief 65,536}`. The face views print the lowest and highest post in mm and the number
of posts at or above the sea. x is i and y is j, upwards. The model's pictures come with the card.

| File | Posts | Every | Centre (i, j) | Detail | Model: lowest, highest, land |
|---|---|---|---|---|---|
| `orbit.png` | 1,025 x 1,025 | 2,048 cells: the whole face, 1,571 km | the face's | 10 | -2496816, 3302144, 378,439 |
| `20km.png` | 769 x 769 | 32 cells: 18 km | (241664, 1679360): coast, plain, mountains | 16 | -122378, 1879304, 446,644 |
| `2km.png` | 769 x 769 | 4 cells: 2.2 km | (243776, 1685248): foothills | 19 | 439879, 1354533, all |

`60km.png` shows a mountain range across a roughly 60 km crop.
`ball.png` shows the full disk at 1,500 x 1,500, orthographic with a side sun, a dark night side and no atmosphere.

Shading in floats, not canonical; `a` = metres above the sea. Normal from central differences of `max(h, sea)` over
the post spacing at the centre; sun from (-1, -1, 1.414). Colour by `a`, linear between (0: 86,122,70), (300:
120,140,80), (900: 150,140,100), (1,800: 128,116,104), (2,900: 150,140,132), (3,300: 240,240,245); rock (112,106,100)
mixed in from 22° to 36° of slope; sand (214,200,160) by `1 - a/6` below 6 m; all times `0.25 + max(0, normal . sun)`.
Sea, unshaded: `t = (1 - min(1, -a/3000))^2`, `(60,120,170)*t + (10,30,70)*(1 - t)`.

## 7. Tests

Fast, each under a second in a process of its own (the moon's six maps take 0.25 s at `opt-level = 3`):

| Test | Size | Catches |
|---|---|---|
| `lattice::edges_have_one_direction` | corpus: every post of the 12 edges and the 8 corners, from every holder, by `to_bits()` | another edge rule or face frame; a `tan` that is not odd |
| `lattice::owners_and_steps` | level 4: 1,538 owners; a step and back, compared through `owner`; a corner's three neighbours; moon: neighbours 0.2 to 1.5 m apart | a wrong neighbour across an edge |
| `ground::maps_agree_on_edges`, `ground::posts_agree_on_edges` | moon: every 16th edge post and those beside texel lines, from both faces; corners from three; owner rule off | texels off the lines, a border from another place, two roundings |
| `ground::steps_across_edges` | moon, every 64th edge post: the largest step over one cell from an edge post, inward and across, at most 1.5 times the largest inner step, which is normal to the edge, from the line 1,024 cells inside to the next line inwards; maps alone and whole (model: 1.04, 0.97; seven other seeds 0.74 to 1.19). Not on the corpus body: 16 texels a face are too few for a fair measure (1.45 was seen) | a cliff at an edge, a wrong border |
| `ground::coarse_levels_keep_the_table` | moon, 4,000 posts, every detail | a table that understates |
| `ground::seeds_use_all_64_bits` | seeds `0` and `0x0000_0001_0000_2000`, equal under the valley's fold: other heights | a folded seed |
| `pin::vectors`; `outside_digest` | section 10 without the big body's values, the bounds and the chunk from PR 2; section 1 | another hash, noise, spline or map; swapped axes; the generator in the digest |
| PR 2: `ground::bounds_hold` | moon: 300 nodes of all levels, 64 posts each, two details; at level k-4 and finer no bound wider than 2 km (model: 1.33 km) | a bound that is too tight, or says nothing |
| PR 2: `ground::chunk_alone` | moon: an inner, an edge and a corner chunk, on a new planet and on one that first made the 24 around it and all faces; each vertex against `post`; shared vertices across a face edge equal in one frame | state that depends on order; a crack |
| PR 2: `pin::probe` | corpus | a change of `gen::v1` that nobody stated |

For the night, `#[ignore = "..."]`, in the new gate `planet` (`scripts/test.ps1 -Profile archive -Package uc-planet
-Expr 'not binary(=cost)' -Pass '--run-ignored only'`; about a minute, six faces of 50.6 MB): `big_edges` (100,000
posts of the big body's 12 edge lines and its 8 corners, maps alone and whole: equal from every holder, and the step
ratio at most 1.5; these are §13's 10⁵ points), `big_bounds` (10,000 nodes: every post inside), `big_chunks` (64,
four at corners: each vertex equals `post`), `corpus_all_edges` (every edge post equal from every holder; no ratio),
`pin::big_vectors` (section 10's `big` heights and, from PR 2, its `bound`: two faces, about 3 s with overflow checks).
PR 1 has no gate yet: its author runs that one once, with `-Test pin` in place of `-Expr ...`, and reports it.

## 8. The two measurements (PR 2)

`tests/cost.rs`, `#[ignore]`d, found and run by `scripts/cost.ps1`: release, one at a time, an idle machine. The big
body, its maps made before the clock starts. `scattered`: `i`, `j` from `mix(q)`, any face; `walk`: posts one cell
apart; chunks: 2,000 scattered, each built once; widths: the mean of `hi - lo` over 10,000 scattered nodes a level.
```text
UCPLANET_POST_COST posts=1000000 scattered_ns=<mean> walk_ns=<mean> face_s=<one face's map>
UCPLANET_CHUNK_COST chunks=2000 mean_us=<..> p99_us=<..>
UCPLANET_BOUND_WIDTH k4_mm=<mean at level k-4> k8_mm=<mean at level k-8>
```
**Expected.** A post is two `tan`, three splines over 16 texels and 14 noise samples. A scratch program of these rules
(`libm`, interleaved texels, an editor open beside it) took 14 ns a noise sample, 0.34 to 0.39 µs a post in a walk,
about 0.7 µs scattered (cache misses), 0.10 to 0.14 ms a chunk and 1.25 s a face of the big body. Widths: about 0.9 km.
**What follows** (§13 row 1). `scattered_ns` up to 1,000 and `mean_us` up to 500: step 3 starts. A post over 1 µs:
report where the time goes; the remedy is fewer octaves, which moves the pin. A chunk over 0.5 ms: report; over
1 ms: fewer octaves or 24 m chunks, the owner's choice. The tests print and do not assert.

## 9. Not in this step, and when to stop

- **Do not** change `uc-valley`, `uc-rules`, `uc-pack` or any file the digest reads; add a pack section, a manifest, an
  allocation or an Unreal file; tune section 4 for speed or looks; cache chunks; make maps on threads; read game data.
- **Step 2:** quadtree, tile meshes, sky, sea. **Step 3:** `Ground` and `Overlay` in `uc-rules`, the planet set, caches,
  blockers, `water`, walkers on patch frames, rungs, switches. **Step 4:** scatter. **Step 5:** baked maps, erosion,
  climate, the other texel fields.
- **Stop and report** when the witness differs between Windows and Linux (the answer is an integer mapping, a new
  design); when `edges_have_one_direction` fails with the rules as written; when a vector of section 10 cannot be met;
  when a bound fails; when a cost is over its limit; when a picture shows a seam at a face edge or a grid.

## 10. Vectors

From a Python model of sections 2 to 4 and a Rust program with `libm`, written apart and not in Git: every value is
the same in both. In the Rust program every edge post of the corpus body and 202,756 of the moon were equal from every
holder, the bound held on 300 nodes of each, and the table held at every detail. `P0 = (123456789, -987654321,
555555555)`; heights are in mm at detail k / k-6 / 0, of section 5's bodies with their seed.

| Input | Value |
|---|---|
| `mix(1)`; `S(112)` for seed `0x0000000100002000`, body 1 | `5692161d100b05e5`; `4275b5a376c54947` |
| `S(112)`, `S(122)`, `S(229)`, `S(500)`; seed 1, body 1 | `c8478885acacfda2`, `bc4b144d8115fc52`, `ed74e534e142e070`, `8a81bbcf45c02ff3` |
| offsets of `S(112)`; `gnoise(S(100+m), P0, m)`, m = 12, 22, 29; seed 1, body 1 | (1699, 2952, 2686); 385452, -762562, 1189634 |
| `W0..W3` at f = 1; at f = 512 | -1046529, 2147478531, 1052669, -1023; -134217728, 1207959552, 1207959552, -134217728 |
| `ridged` of 0, 100000, -2000000, 4194304 | 3678208, 3604472, -1898348, -4194304 |
| `acc` at P0 (as P'), `rho` 0; 65536; seed 1, body 1: all octaves; `m_min` = 16 | -700677; 2784888; -701830; 2782183 |
| `causes(P0)`, seed 1: body 1, 1,000 km, relief 65,536; body 2, 100 km, relief 16,384 | (h, amp, mu) = (2247937, 609282, 63585); (237595, 108623, 32132) |
| corpus: face 0 (5461, 3276); face 5, the same; edge (0, 3276); corner (0, 0) | 163486 / 163343 / 149278; 57581 / 57577 / 43326; 47605 / 47487 / 49606; -29077 / -29038 / -28531 |
| moon: face 0 (87381, 52428); face 5, the same; edge (0, 52428); corner (0, 0) | -102914 / -102956 / -101542; 174593 / 174378 / 160677; -221403 / -221411 / -215827; -274370 / -274393 / -275735 |
| big: face 0 (699050, 419430); face 5, the same; edge (0, 419430); corner (0, 0) | -1080867 / -1080682 / -1067522; -477487 / -477486 / -386960; -1987737 / -1987809 / -1940488; -865355 / -865124 / -874445 |
| `bound`, face 0, level 4, node (5, 3): corpus; moon; big | (-55254, 279871); (-229183, 25962); (-1517317, -376174) |
| chunk of the corpus, face 0, node (341, 204), patch (170, 102), rung 1: first triangle | (1797, -15164, 2211725), (2676, -15164, 2211781), (2564, -14216, 2211737) |
