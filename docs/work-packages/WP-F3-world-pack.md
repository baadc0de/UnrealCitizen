# WP-F3 — World pack

Phase 1, wave 1b (`docs/work-packages/WP-F0-phase1-plan.md`, row F3). Prep extracts the route's world into the
simulation pack, so the rules place frames, bodies, landing areas and quantum destinations from data:
- the frame chains star → Hurston → Lorville (city, XL top hangar) and star → L1 → Green Glade (exterior, large
  station hangar);
- Hurston's body records;
- the landing areas on the route;
- the quantum destinations;
- Hurston's coarse elevation map.

F3 also investigates what WP-N3 and WP-N7 leave open (F0, "Still open in the data"). Whatever stays unknown becomes a
declared model, labelled in the pack and the register with its source (F0 decision 2), or an owner question. A game
value never enters silently.

Sources: the survey `out/f3/survey.md` (gitignored), `docs/pu/data-inventory.md` (N3, M1–M6), `docs/pu/planet-data.md`
(N7), `docs/pu/simulation-pack.md` (F2's container). Build: LIVE `4.10.201.48085`.

## Deliverables, in order

1. **PR 1 — the `world` section and its consumer.**
   - The section schema, the extractor and the writer.
   - The open-data investigation, recorded.
   - Rotated content frames in `uc-rules`.
   - The archive test against N3.
2. **PR 2 — the `terrain` section.** The elevation map, and the archive test that reproduces N7's controls.

## 1. Coordinates

**One basis: the environment pack's.** Every world quantity is in the basis the environment sections already use, so
that an environment placed by a world frame needs no further conversion.
- **Translations.** A placement's Cry vector (x, y, z) becomes the pack vector `K · (x, y, z)`. `K` is the basis
  change `sim_pack.rs` applies to authored transforms (`cry()` and `canonical()`, `sim_pack.rs:35-40`, as
  `metadata.rs:193` composes them for a pad).
- **Rotations.** A Cry rotation `R` becomes `K R K⁻¹`.
- **Quaternions.** Authored quaternions are `(w, x, y, z)` (`metadata.rs:181`). F4's `Quat` layout is `(x, y, z, w)`.

`K`'s matrix and handedness are written out in the extractor's module header. Two witnesses lock this conversion,
because copying source components through would misplace a rotated station:
- **A non-identity placement.** Green Glade's container rotation applied to a Cry unit vector gives the expected pack
  vector, computed independently in `f64` from M2's decimals.
- **The pad.** Green Glade's gate pad, placed through the world frame, equals the pad that the environment writer
  places (§7).

The same `K` maps spin axes, marker positions, and terrain directions (§3).

**Exact decimals.** `@pos` carries six decimals of metres.
- **Positions** are parsed from the string with integer arithmetic on its digits, rounded half away from zero to the
  micrometre, into `i64`. That holds ±9.2 × 10⁹ km. Hurston lies 1.285 × 10¹⁰ m out, and Green Glade 4,036.6 km from
  L1, both beyond the pack's `i32` millimetres. Positions never pass through StarBreaker's child reader, which casts to
  `f32` (1,024 m steps at Hurston, `socpak.rs:2286`).
- **Quaternions** are parsed in `f64`, conjugated by `K`, and canonicalised by `uc_rules::flight::Quat::normalise`
  (F4's rounding). scviewer-core gains uc-rules as a normal dependency (today a dev-dependency). That makes no cycle,
because uc-rules depends only on uc-pack. uc-pack does not depend on uc-rules, and keeps it that way.

## 2. `world` schema 1 (kind 4), and schema 2 (WP-F5)

A bundle holds at most one `world` section. Its id is the route file's `name` field (§4).

**Schema 2** (WP-F5 §4.3, PR 1) gives each body three more `Interpreted` fields, appended to the body's wire layout:
`atmosphere_height` (`Kilometres`), `base_temperature` (`Kelvin`) and `pressure_linear_falloff` (`Fraction`; its note
names the pivot's override or the entity class it came from). The temperature and `AtmoHeight` leave the recorded
fields; humidity, the composition and the optical heights stay recorded. Schema 1 still decodes, and the decoded
section keeps its schema (`uc_pack::Section::schema`); the rules require schema 2 of a world section.

- **Placement identity: a structured path, never a joined string.** A path is a list of segments
  `{name: string, occurrence: u32}`:
  - `name` is the placement's `@name`, stored verbatim; no character is a delimiter.
  - `occurrence` is the zero-based index among the siblings that share that name under one parent, in source order.
    Every segment carries it, including 0.

  Two paths are equal only when every segment is. Inserting a sibling with another name leaves an occurrence
  unchanged; inserting or reordering a same-named sibling changes it.
  - **Detecting a shift.** The route file pins each kept frame's authored GUID where it has one. A mismatch is an
    extraction error.
  - **Resolving collapsed segments.** A path through a collapsed segment resolves through the `collapsed` table
    below. Resolution is an exact segment-list lookup, never by string prefix.
- **Frames**, in the order of the route's traversal (depth first, children in source order). Each frame has:
  - `path`, as above. A second identical path is a refusal.
  - `guid` (string, may be empty): the authored entity GUID, where the placement has one.
  - `parent` (index of an earlier frame, or none for the system root).
  - `translation_um` (`[i64; 3]`) and `orientation` (`[i32; 4]`): the frame in its parent, in the pack basis.
  - `kind`: one of system, star, body, lagrange point, station, city or interior, as enumeration codes, never taken from
    the name. The placement class alone does not decide it: Hurston and L1 share `OrbitingObjectContainer` and its
    `classGuid`. The kind comes from joined data, in this order:
    1. **System:** the route's root container.
    2. **Interior:** the frame was reached through an instanced-interior join (§4).
    3. **Star, body, lagrange point, station or city:** the route file states the kind of each kept frame, pinned
       to the placement's GUID and its `starMapRecord` GUID. The extractor records it with provenance:
       - **Sourced** when the `StarMapObjectType` record that the map record's `type` references maps to that
         kind (`Planet` → body, the star type → star);
       - **Declared** when no type maps to it.

       The archive shows why this is needed: L1's map record has type `Asteroid` and `navIcon` `Default`, so no
       type identifies a lagrange point. L1 is therefore a declared lagrange point. A mapped type that contradicts the
       route's kind is an extraction error. The mapping from type records to kinds is a table in the
       extractor, keyed by the referenced `StarMapObjectType` record's **GUID**, never by a name.
       The GUID is the referenced record's identity. The type records also carry a `facingMode` (`Default` for both the
       star and the planet type) and a localisation key in `classification` (`@Markers_Subtext_Star`,
       `@Markers_Subtext_Planet`); neither is used, because a display string is not an identity. The archive gate asserts all three joins and
       their provenance: the star (Sourced), Hurston (Sourced) and L1 (Declared).

    A placement on the route that none of these classifies is an extraction error. The archive gate asserts
    `OOC_Stanton` as the star (Sourced, `StarMapObject.StantonStar`), Hurston as
    a body and L1 as a lagrange point.
  - `environment` (optional string): the id of an environment section whose pack millimetres are this frame's
    coordinates.
  - `link`: how this frame's transform in its parent was obtained:
    - `provenance` (Sourced | Declared);
    - `note_id`;
    - for a composed link (§4 "Instanced interiors"), the provenance of each factor, in composition order.

    A declared link is visible in the pack, not only in the docs.
  - `grid` (optional): the frame's authored physics grid, carried as recorded:
    - the grid's identity (record or entity GUID);
    - its gravity vector (µm/s², pack basis);
    - its `inheritGravity` flag;
    - its extent, in the frame's coordinates:
      - `Sphere { radius_um }`: the sphere part's radius (`fInteriorGridRadius` for a body). Its radius is at most 2⁵⁰ µm (1.1 million km; L1's grid is 41,000 km, Hurston's
        2,000 km), else a decode refusal.
      - `Box { min_um, max_um }`: an authored box.
      - `WholeFrame`: every point in the frame.

      An extent is the authored shape only when it is a sphere or a box. A grid authored as `shape="visarea"` (the
      Lorville XL top hangar's `PhysicsGridPart`, N3's run log) carries `WholeFrame`, **Declared** with its note: an
      instanced interior is its own frame, so the interior's frame membership approximates its vis-area. The authored
      `minBounds`/`maxBounds` and `gridRadius` are not used for it, because they would reach outside the vis-area.
      F7 or F8 may replace this with the vis-area's own membership test as a new schema.

  The frame's root position is never stored. The rules derive it from the links.
- **Collapsed links.** A pure wrapper is dropped. It must meet all of these:
  - an identity placement at its parent's origin;
  - no grid;
  - no environment binding;
  - no `starMapRecord`;
  - no landing area or destination;
  - not named by the route as a kept frame.

  `OOC_Stanton` is **not** one: its placement names `StarMapObject.StantonStar`, so it is kept as the star frame.
  Both route chains pass through it. A dropped wrapper is removed
  from `frames` and listed in `collapsed` as `(path, target index)`. A reader resolves a collapsed path to its target;
  a path that is both a frame and collapsed is a refusal.
- **Bodies.** One per body frame. A body has:
  - `frame` (index).
  - `terrain_radius_um`.
  - The recorded gravity fields: `surface_gravity_um_s2` and `gravity_decay_altitude_um`.
  - Recorded atmosphere fields, all raw, with their record paths:
    - pressure;
    - temperature;
    - humidity;
    - composition;
    - the optical `AtmoHeight` and Rayleigh `HeightScale`.
  - `spin_axis` (ppm, pack basis).
  - `rotation_period`: Interpreted, in ms. Zero means not rotating.
  - `rotation_phase_at_epoch`: Interpreted, in µdeg about `spin_axis` at universe tick 0. It has no raw evidence when
    declared.

  Physical laws are F5's.
- **Interpreted quantities.** Every field whose unit, epoch or meaning F3 had to decide is stored as:

  ```
  Interpreted { raw: Option<Raw>, model: u16, si: i64, provenance: Sourced | Declared, note_id: u16 }
  ```

  - **`Raw`** is the evidence exactly as the source holds it:
    - **`Decimal { digits: i64, scale: u8 }`** is a text value (XML, ALE): value = digits × 10^−scale, with
      `scale ≤ 18`. The parser accepts an optional sign, digits and an optional point. It refuses exponents, a digit
      string that overflows `i64` (checked), and more than 18 fractional digits.
    - **`F32 { bits: u32 }`** is a DataCore single-precision field, kept as its IEEE bits (finite only). Hurston's
      pressure is the float nearest 0.9, `0.8999999761581421`.
    - `None` means the source has no value (a declared epoch, for example), which is distinct from an authored zero.
  - **One final rounding.** `si` is the *exact* value of `raw` (a decimal, or a float's exact binary value m · 2ᵉ)
    times the model's factor, rounded once, half away from zero, to the field's unit. It is computed in exact
    integer arithmetic, never through `f64`. So Hurston's pressure as `Atmospheres` is 91,192 Pa (exact product
    91,192.4975…), not 91,193. The moon's `5.51000023` as `HoursPerRevolution` is 19,836,001 ms. Hurston's 2.48 is
    8,928,000 ms.
  - **`model`** names the interpretation rule. Each field allows only the models listed for it in this table; any other
    model, raw presence or provenance is a refusal at decode:

    | Field | Unit and range of `si` | Models (factor) | Raw | Provenance |
    |---|---|---|---|---|
    | `rotation_period` | ms, 0 ≤ si ≤ 2⁵³; `si = 0` only for a raw exactly zero (a positive raw that rounds to 0 is refused) | `HoursPerRevolution` (3,600,000), `SecondsPerRevolution` (1,000) | required, ≥ 0 | either |
    | `rotation_phase_at_epoch` | µdeg, 0 ≤ si < 360 × 10⁶ | `Degrees` (10⁶) with raw; `DeclaredConstant` without | as the model says | `Declared` for `DeclaredConstant` |
    | `surface_pressure` | Pa, ≥ 0 | `Atmospheres` (101,325), `Bar` (100,000), `Pascals` (1) | required | either (WP-F5 §4.2: atmospheres **Sourced**, `sub_143e71390`) |
    | `surface_gravity` | µm/s² | `MetresPerSecondSquared` (10⁶) | required | either (N7 inferred the unit; WP-F5 §3.2 makes it **Sourced** by the client's body law) |
    | `gravity_decay_altitude` | µm, ≥ 0 | `Metres` (10⁶) | required | either (as above) |
    | `atmosphere_height` (schema 2) | µm, ≥ 0 | `Kilometres` (10⁹) | required | either (WP-F5 §4.3: ALE `atmoParams.General.AtmoHeight`, **Sourced**) |
    | `base_temperature` (schema 2) | mK, ≥ 0 | `Kelvin` (1,000) | required | either (WP-F5 §4.3: the state template's temperature, **Sourced**) |
    | `pressure_linear_falloff` (schema 2) | ppm, 0 ≤ si ≤ 10⁶ | `Fraction` (10⁶) | required | either (WP-F5 §4.3: the value Sourced from DataCore; that the client reads it is declared in the note) |
    | terrain `negative_offset` | ppm, 0 ≤ si ≤ 10⁶ | `Fraction` (10⁶) | required | either (N7: interpretation inferred, so **Declared**) |
    | terrain `scale_h` | µm, > 0 | `Metres` (10⁶) | required | either (as above) |

    Provenance describes the *interpretation*. The raw value is always the source's own. So a sourced number under a
    declared unit is `raw` present with `provenance = Declared`.

  - **Decode.**
    - **With raw,** decode recomputes `si` from `raw` and refuses a mismatch.
    - **For `DeclaredConstant`,** `si` is the declaration itself. Decode checks only its range, and the note must say
      what was declared.
    - **`F32`, exponent-aware.** The value is `m · 2ᵉ` (`m < 2²⁴`), so `m · factor < 2⁴⁶`:
      - For `e ≥ 0`, the magnitude is decided before any shift: if `bitlen(m · factor) + e > 64`, the value exceeds
        any `i64` and is refused; otherwise the shift is done in `i128` and the sign-dependent limit applies (`2⁶³` for
        a negative value, `2⁶³ − 1` for a positive one), so `F32(−2⁶³)` under `Pascals` converts to `i64::MIN` before
        the field's range refuses it. Both signs are tested at the limit. Only otherwise is it shifted, and that shift cannot lose bits. A
        bare `checked_shl` would not do: it can return `Some(0)` for a shift count that fits. Test: `2¹²²` under
        `MetresPerSecondSquared` (magnitude 15,625 × 2¹²⁸) is refused.
      - For `e < 0`, it is divided by `2⁻ᵉ`, half away from zero. When `−e > 47`, the result is decided at once:
        zero, because the product is below `2⁴⁶`.
      - No denominator is ever materialised beyond `2¹²⁷`.
      - Tests: the smallest subnormal (`bits = 1`, zero under `Pascals`) and the largest finite float (refused as out
        of range).
    - **Decimal overflow** of the exact product (bounded: `|digits| ≤ 2⁶³`, which includes `i64::MIN`, factor < 2²² and 10¹⁸ < 2⁶⁰, so `i128`
      suffices; floats follow the exponent-aware rule above) and an `si` outside its range are refusals.
  - **`si`**: the value in that field's unit.
  - **`note_id`** indexes the section's provenance-note table; out of range is a refusal. A note cites the record path
    and, when the source is the client, the function (`StarCitizen.exe <version> sub_<addr>`, never its code).

  A consumer reads `si`. `provenance` keeps declared values visible to the gate and the register.
- **Landing areas.** Each has:
  - `frame` (index), which must bind `environment` (§6).
  - `environment` (section id).
  - `pad`: the pose id in that section. The environment writer names a pad `<environment frame id>/<EntityCryGUID>`
    (`metadata.rs`), and the frame id carries the mount occurrence, so the mount is explicit.
  - `mount`: the environment frame id the route pinned. `guid`: the area's authored GUID. `Content::new` requires
    `pad == mount + "/" + guid` exactly, so substituting another mount's pad with the same GUID is refused from the
    stored fields alone.

  **Choosing the mount.** Two mounts of one SOC give two pad ids with the same GUID, and both pass the bundle-level
  checks. The mount is therefore chosen at extraction:
  - The route file pins each landing area as its environment frame id (the mount occurrence) together with its GUID.
  - The extractor writes exactly that full pad id, and fails if it does not exist or exists twice.
  - An extractor test swaps only the pinned mount and checks that the written id follows it.
  - the docking size class and flags from `landingarea.xml`, as recorded.

  The environment section stays the one source of pad geometry.
- **Quantum destinations.** Each has:
  - `frame` (index);
  - `marker_um` (pack basis, in that frame);
  - `record` (the `StarMapObject` name and GUID);
  - its adoption, arrival and obstruction radii, and its detection offset (µm);
  - `marker_provenance` (Sourced | Declared);
  - *world schema 3 (WP-F6 PR 1):* `on_parent_surface` (bool) and its note: the `StarMapObjectType`'s
    `onParentSurface`, as authored (Sourced), which the extractor already read for the marker's provenance.

**Structural validation** (at decode, in uc-pack):
- parents earlier;
- paths unique;
- indices in range;
- quaternions with `0 < q·q ≤ 2⁶²`;
- no trailing bytes.

Canonical-quaternion validation needs F4's rule, so it is done in uc-rules (§5), not in uc-pack.

## 3. `terrain` schema 1 (kind 5)

A terrain section holds:
- `body`: the body frame's structured path (§2), resolved against the world section.
- The section id: the canonical text form of that path. Decode refuses an id that differs from it.
  - Each segment is written `<byte length of name>:<name>@<occurrence>;`, with decimal integers and no leading zeros.
    The `;` terminator ends the occurrence, so its digits cannot run into the next length.
    `[("a",1),("xy@16:abcdef",2)]` and `[("a",11),("xy",1),("abcdef",2)]` encode differently.
  - The segments are concatenated in order.
  - This form is injective, because the length prefix bounds every name, whatever characters it holds.
- `width` and `height`;
- the samples, raw `u16`, row-major (row 0 at the north pole);
- `negative_offset` and `scale_h` as `Interpreted` values (raw ALE fields `fNegativeOffsetWorld` and `fScaleH`; `si`
  in ppm and µm);
- `projection`: a model code (schema 1 knows only `N7ContainingTexel`, below) with provenance **Declared** and its
  note;
- the provenance-note table.

**Projection and sampling: N7's model, declared** (`planet-data.md:15-16`, inferred there, so **Declared** here). For
a direction `d`:
1. Convert `d` from the pack basis back to the body's Cry axes (`K⁻¹`). Z is north, and the seam is at +X.
2. Compute `u = (atan2(y, x) / 2π + 1) mod 1` and `v = 0.5 − atan2(z, hypot(x, y)) / π`.
3. The texel is column `⌊u·width⌋`, wrapped, and row `min(height − 1, ⌊v·height⌋)`. This is the containing texel,
   with no interpolation.
4. The height in µm, exactly, from the `si` values (`negative_offset` in ppm, so 250,000 is 0.25; `scale_h` in µm):

   ```
   h = round_half_away((sample × 10⁶ − negative_offset × 65,535) × scale_h ÷ (65,535 × 10⁶))
   ```

   This is computed in `i128`: the numerator is below 2⁶⁶ × 2⁴⁰. It is N7's `(sample / 65535 − 0.25) × 4096 m`,
   without floating point.
5. A zero direction is refused. Steps 1–3 use `f64` (`libm`), as N7 did. Step 3's texel index is what crosses
   targets, and the PR 2 cross-target fixtures pin it at the seam and the poles.

F7 may declare an interpolation later, as its own model. N7's sampling stays the reference for the controls.

## 4. Extraction (scviewer-core)

- **Route file.** `game/Config/World/phase1-route.json` selects what to extract by data identity, never by code. It
  lists:
  - `name`, the world section's id;
  - the system container's P4k path;
  - the frame paths to keep, as segment lists with occurrences and the expected GUID (leaves; their ancestors
    follow);
  - for each kept frame, the environment section id it binds (a `.socpak` path, as the environment writer names its
    sections);
  - the landing-area GUIDs;
  - the destination records;
  - the terrain body.

  Extraction behaviour never branches on these names. A path that does not resolve, or resolves twice, is an error.
- **Where.** `crates/scviewer-core/src/world_pack.rs`. It reads P4k members and DataCore records through `Session`, as
  `sim_pack/metadata.rs` reads pads. F0's row names a StarBreaker reader. F3 keeps the reader in scviewer-core
  instead, for three reasons:
  - nothing visual consumes these entities;
  - the exact decimal strings are needed;
  - N6 set the precedent.

  Upstreaming (WP-D1) may move it later.
- **Placement chain.** `ObjectContainer/ChildObjectContainers/Child` (`@name @pos @rot @starMapRecord @entityName`).
  It is followed recursively from the system container, through internal and external children.
- **Instanced interiors** (the Lorville XL top hangar and Green Glade's large station hangar, both needed by F7 and
  F10). Notation: `A←B` is B's pose in A, mapping B's coordinates into A's. Composition runs right to left. The
  interior frame's link in its container (city or station) is

  ```
  T(container←interior) = T(container←gateway) ∘ T(gateway←interior)
  ```

  and its pad is placed by the interior's environment section, in interior coordinates.
  - **`T(container←gateway)`** is the gateway entity's placement in the container (an `InstancedInteriorGateway`
    component with its `GatewaySize`), read like any placement. It is **Sourced**.
    - **Pinned in the route.** A container can place many gateways (Green Glade's metadata has 14), and a location's
      `defaultHangars` names only an interior class. So the route file pins the gateway by its container path
      occurrence and its entity GUID, never as "the first gateway that matches".
    - **Exactly one join.** That gateway must have exactly one join to the interior; none or several is an
      extraction failure.
    - **No gateway, no pose.** If the pinned gateway does not exist, extraction **fails**: there is no declared pose
      without a gateway. F3 then asks the owner how F7 reaches that hangar.
  - **`T(gateway←interior)`** is the join's transform: the gateway's record, or `InstancedInteriorLocationMap`. M6's
    spawn (5.9, −14.45, −115.49) is a spawn point inside the interior, interior←spawn. It is not this transform and is
    not used for it.
    - Where the data gives the transform, it is **Sourced**.
    - Where that unique join gives no transform, it is **Declared** as the identity: the interior's origin at the
      gateway entity's pose. The frame's `link` records `[Sourced, Declared]` with the note. The owner decides whether
      that placement stands before F7's acceptance depends on it; F3 does not wait for that decision, because F3's
      gates do not use the interior's pose in the city.
    - Where no join identifies the interior, extraction fails.

  The archive test prints both chains link by link, with each factor's provenance. A synthetic fixture checks the
  composition direction: a rotated gateway with a translated interior lands where an independent computation puts it.
- **Bodies.** They come from the body's `.ale` and `pivot.entxml` (N7's sources, `planet-data.md:31-49`), and the
  body grid from its physics-grid record.
- **CLI.** `scviewer world-pack --route <file> <out>` writes a bundle of the `world` section. With PR 2, `--terrain`
  adds the `terrain` section. `scviewer sim-pack-merge` combines it with the environment and ship bundles, and then
  runs the cross-section validation of §5 on the merged bundle. Wiring the scenario bundle into the prepared record
  stays with F10 (F2 §1 "Files"), so F3 does not edit the prep's simulation-pack step (F0 wave 1b).

## 5. The open data items

Each item has a procedure, run in PR 1, and a complete fallback if the procedure fails. The result goes in the pack
(`Interpreted.provenance` and its note), the verification record and the register.

1. **Hurston's rotation (`fRotationSpeed` 2.48; the moon's is 5.51).**
   - **Procedure.** Find the client's consumer of the field in the decompiled-client reference: cite the function,
     never copy it. Check the reading against an independent number, such as a day length in `StarMapObject` or its
     localisation, if one exists.
   - **Fallback (Declared).** The rule `HoursPerRevolution` for every body, applied to that body's own raw value:
     2.48 → 8,928,000 ms and the moon's recorded `5.51000023` → 19,836,001 ms (§2, one final rounding). A raw 0 is a non-rotating body; a negative raw is an extraction
     error. Degrees per second is recorded in the note as the rejected alternative: a 145 s period, which gives
     Hurston's surface 43 km/s.
   - **Epoch.** `rotation_phase_at_epoch` is `DeclaredConstant` 0 µdeg with no raw evidence, unless the client shows
     otherwise.
   - **Spin axis.** The manifest's `planetAxis` (0, 0, 1) in the body's Cry frame, mapped by `K`. The body frame's
     orientation is identity in its parent (M1). Both are recorded as such.
2. **Atmospheric pressure (0.9).**
   - **Procedure.** The same, for the pressure field's consumer.
   - **Fallback (Declared).** `Atmospheres` on the recorded float (`0.8999999761581421`): `si` = 91,192 Pa. `Bar` (89,999.998 → 90,000 Pa) is noted.
   - **Height.** `AtmoHeight` and `HeightScale` are carried raw only. A physical boundary and density law are F5's
     declared model.
3. **Gravity outside the body.** The L1 grid inherits gravity with a zero vector (`data-inventory.md:214`).
   - **Procedure.** Determine from the grid records and the client's consumer whether a station exterior samples a
     body's gravity.
   - **Data carried either way.** Each frame's `grid` (§2): the body grid's extent, and the station and hangar grids
     with their authored gravity.
   - **Fallback (Declared): which source governs.** F3 implements this as `uc_rules::world::gravity_source(frame,
     position)`. F5 implements the law that the source feeds.
     - **The walk.** It goes by frame membership: from the entity's own frame up through its ancestors, nearest
       first. Grid volumes never overlap in this rule, because a point belongs to exactly one frame.
     - **Coordinates.** At each step the query position is carried into the next ancestor's coordinates by §6's up
       path, so each extent is tested in its own frame.
     - **Out of range.** If a step's position falls outside `in_range` (for example, a point at `position::MAX` in a
       gridless child translated +1 µm), the query returns **OutOfRange**. That is a fourth result beside Body,
       Grid and Zero, and F5 treats it like a refused reframe. Tested.
     - **The decision.** At each frame, the first matching row decides:

       *Amended by WP-F5 §3.1 (PR 1) to the client's grid rule (`StarCitizen.exe 4.10.201.48085
       class_148c51ff8__vf121`, `class_148c4d120__vf3`): a grid's own gravity overrides its parent's; a grid that
       inherits, or has no gravity of its own, takes its parent's, evaluated in the parent's frame and rotated in; the
       two are never added.*

       | # | Frame | Condition | Result | Provenance |
       |---|---|---|---|---|
       | 1 | a body frame | inside its body grid's extent **and within the body's gravity range `R_out`** (WP-F5 §3.2) | **Body** (that body's gravity, whatever its grid's vector or flag) | Declared (WP-F5) |
       | 2 | a body frame | outside its extent, **or beyond `R_out`** | continue to the parent | Declared (WP-F5) |
       | 3 | any other frame with a grid | outside its extent | continue to the parent | — |
       | 4 | any other frame with a grid | inside; nonzero vector, **`inheritGravity` false** | **Grid** (that vector, such as the station hangar's −9.81 Z) | Sourced (the client's grid rule) |
       | 5 | any other frame with a grid | inside; zero vector, **or `inheritGravity` true** | continue to the parent (**no longer Zero** for a zero, non-inheriting grid) | Sourced (the client's grid rule) |
       | 6 | a frame without a grid | — | continue to the parent | — |
       | 7 | past the system root | — | **Zero** | Declared |

     - **Containment.** It is closed: the boundary is inside.
       - **A box:** compare per axis, exactly.
       - **A sphere:**
         1. Compare each axis against the radius first; any `|dᵢ|` above it is outside.
         2. Only then compare `Σ dᵢ²` with `r²` in `i128`. With `r ≤ 2⁵⁰` µm (below 2⁶² s-units), each
            `|dᵢ| ≤ r < 2⁶²` s-units, so the sum is below 3 · 2¹²⁴ < 2¹²⁶.

         A distant admitted point, such as 2⁸⁰ s-units out, is therefore decided by the per-axis step without
         overflow.
       - **`WholeFrame`:** always inside.
     - **Green Glade's exterior** walks Green Glade → L1 → the star → system, which ends at zero (row 7), 1.29 million km from
       Hurston.

     Tests:
     - a point on a sphere's boundary, one s-unit outside it, and one 2⁸⁰ s-units out; L1's authored radius
       (41,000 km) decodes, and a point one s-unit beyond it is outside;
     - a box face;
     - a body grid with a zero inheriting vector (row 1, not row 5), and a point inside the grid beyond `R_out` (row 2);
     - a non-inheriting zero grid, which takes its parent's gravity (row 5, WP-F5);
     - a nonzero, inheriting grid, which takes its parent's; a nonzero, non-inheriting one, which overrides it;
     - a rotated, translated child frame inside a body grid;
     - a nested hangar inside a station;
     - the declared vis-area approximation. A point beyond the hangar manifest's AABB (`minBounds`/`maxBounds`),
       assigned to the Lorville interior frame, gets **Grid** (hangar gravity). The same physical point queried from
       the city frame gets the ancestor's source. `WholeFrame` keeps its **Declared** note through the codec;
     - the Green Glade route frame.
4. **The Lorville quantum marker.**
   - **Procedure.** Search `lorville.socpak` for a marker entity: a `QuantumTravelMarker`, or a `StarMapObject`
     reference other than the city's own.
   - **Fallback (Declared).** The city container's pivot, joined through `starMapRecord` (`f1759f46…`, N3's run
     log).
   - **Arrival geometry** (where a jump ends) is F6's to declare. F3 carries the radii.
5. **The interiors' placement chain.** Covered in §4 "Instanced interiors". Any **Declared** link becomes an owner
   question, listed in the verification record, before F7 depends on it.

## 6. Content frames from the world (uc-rules)

- **Derivation.** A bundle with a `world` section derives its content frames from it:
  - Frame k (in section order) is content frame k + 1.
  - The system frame's parent is the root.
  - Its translation is µm × 3,600 s-units, exact.
  - Its orientation is the stored words, taken as `Quat(words)` with no normalisation. `Content::new` refuses unless
    `is_canonical()` holds (canonical sign, `|q·q − 2⁶⁰| ≤ 2³⁴`). `Quat::from_raw` is not used here, because it
    normalises and maps zero to the identity. Restore compares every content frame row's words exactly with the
    content's.
  - Its environment is resolved to that section's ordinal.

  A bundle without one keeps `environment_frames` (F4). Either way the frames follow from the authenticated bundle,
  so the pack digest identifies them (F4 PR 2 review r2).
- **Cross-section validation** at `Content::new`, also run by `sim-pack-merge`. It refuses:
  - an environment id that is missing, or of another kind;
  - an environment section bound by two frames;
  - a landing area whose frame does not bind its environment;
  - a landing area whose pad is missing in its section, is not a `Pad` pose, matches more than one pose, or whose GUID
    is not the pad id's GUID part;
  - a terrain section whose body path is not a body frame;
  - two terrain sections for one body.
- **Link algebra.** A content link maps child to parent as `p = T + Rq(c)`, where `Rq` is F4's quantised matrix
  (`Quat::matrix`, entries `|mᵢⱼ| ≤ 2³⁰`). `Mat::rotate` rounds `Σ mᵢⱼ cⱼ / 2³⁰` half away from zero. The inverse is
  `c = Rqᵀ(p − T)` with `Mat::rotate_t`. Velocities rotate the same way, with no translation and no ω term. A frame's
  orientation composes through F4's `Quat::compose`. Body rates are body-frame and unchanged.
- **Bounds.**
  - **The product.** An admitted coordinate is `|v| < 2⁸⁶` s-units (`position::in_range`: millimetres in `i64`), and
    `|mᵢⱼ| ≤ 2³⁰`. So `|Σ mᵢⱼ vⱼ| < 3 · 2¹¹⁶ < 2¹¹⁸`: no `i128` overflow before the division.
  - **The up path.** `T + Rq(c)` is a checked addition, and `|T| < 2⁸⁶` because the translation is itself admitted.
  - **The down path.** `p − T` is the difference of two admitted values, so `< 2⁸⁷`. It is rotated as it is, wide,
    and is not checked for admission first: a valid local point can have a wide intermediate. The row sum stays below
    `3 · 2¹¹⁷ < 2¹¹⁹`, inside `i128`. Only the resulting position is checked.
  - **Out of range, per link.** As in F4 (`world.rs:125`, `:426`), every completed link's position must be in
    `in_range`, intermediate frames included. The wide value exists only inside one link's computation. A position
    out of range at any link refuses the reframe, with the existing `Code::Denied`
    receipt, as F4's out-of-range reframes are refused.
  - **Velocities.** They keep F4's inclusive intermediate bound (`|vᵢ| ≤ 2⁶⁶` v-units through and between links,
    `world.rs:28`; tested with a component at exactly 2⁶⁶) and are
    narrowed to `i64` only at the destination. The intermediate bound is inclusive, `|vᵢ| ≤ 2⁶⁶`. A destination velocity
    that does not fit is refused the same way.
- **Error, not exactness.**
  - **The matrix.** `Quat::matrix` divides each numerator by the quaternion's own `q·q`, so `numerators ÷ q·q` is an
    exact rotation `R`. Quantisation leaves each entry of `M = Rq ÷ 2³⁰` within `2⁻³¹` of it.
  - **One rotation.** For an input `c`, each output component differs from the exact `(R c)ᵢ` by at most
    `‖eᵢ‖₂‖c‖₂ + ½ ≤ √3 · 2⁻³¹ ‖c‖₂ + ½` s-units. As a vector that is `ε(c) ≤ 3 · 2⁻³¹ ‖c‖₂ + √3/2`.
  - **A chain.** Translations are exact and rotations preserve `‖·‖₂`, so errors add. Each rotation is charged on the
    actual input it receives, `xₖ` (its magnitude bounded by the exact input's plus the error so far):
    `Eₖ₊₁ ≤ Eₖ + 3 · 2⁻³¹ ‖xₖ‖₂ + √3/2`, with `E₀ = 0`.
  - **A round trip** through one link with local vector `c` (`‖c‖₂ = L`): `E ≤ 6 · 2⁻³¹ (L + ε) + √3 ≈ 2.79 × 10⁻⁹ L`.
  - **Examples.**
    - A ship 10 km from a station frame's origin: `L` = 3.6 × 10¹³ s-units, so one direction is 50,292 s-units
      (14.0 µm) and a round trip 100,585 s-units (27.9 µm).
    - Identity links, such as Hurston's and L1's in the system, have `M = 2³⁰ I` exactly and add no error.
  - **Drift.** Reframes happen only on explicit commands, never per tick, so drift grows with the number of frame
    changes, not with time.
    - **Why not n times one trip.** A quantised matrix is not exactly orthogonal. Its spectral norm is at most
      `1 + 3 · 2⁻³¹` (the entry errors bound the Frobenius norm of `M − R`), so later rotations can receive a slightly
      longer input. The bound for n round trips is therefore not simply n times one trip's.
    - **The bound.** Every one of the `2n` rotations is charged against a uniform operand bound,
      With `a = 3 · 2⁻³¹` and `b = √3/2`, each rotation gives `Eₖ₊₁ ≤ (1 + a) Eₖ + a L + b` from `E₀ = 0`. So n
      round trips (2n rotations) give `E₂ₙ ≤ ((1 + a)²ⁿ − 1)(L + b/a)`. The test evaluates this closed form.
    - **Example.** For n = 100 and L = 10 km, the bound is 2.7940163 mm, rounded up; the test uses 2.80 mm.
  - **Tests.** The tests measure single directions, round trips and 100 repeated round trips against these bounds.
- **Encoding v3.** Every frame row gains four `i32` words:
  - **Root and ship frames** must hold `Quat::IDENTITY`. A ship frame's orientation is its ship's, not the row's, as
    before.
  - **Content frames** hold their canonical orientation.

  Restore refuses any other words. The row size, the per-row bound and `MAX_BYTES` grow by 16 bytes per frame. The
  checkpoint magic becomes `UCN1CP05`; a `CP04` checkpoint is refused. Content frame orientations are published in
  `UcFrame.orientation`, which already exists; the ABI is unchanged.
- **Spin stays F5's.** The body frame is static in F3, at its declared epoch orientation.
- **Requirements.** `world` is not a required section in F3. F5 or F6 adds the requirement when it consumes bodies or
  destinations, with the toy content's world fixture.

## 7. Tests and exit checks

**PR 1:**
- **`uc-pack` codec.** For `world`:
  - round trip;
  - refusals: a parent that is not earlier, a duplicate path, a path both collapsed and a frame, a second `world`
    section, an index out of range, a zero or overlong quaternion, trailing bytes.

  A synthetic fixture, `uc-pack/fixtures/world.json`, has a rotated station frame 4,000 km from its parent and a body
  frame 1.3 × 10¹³ mm out.
- **`uc-rules`.**
  - **Frames from the fixture:** ids, parents, exact translations; environments resolved; every cross-section refusal
    of §6.
  - **Reframes through the rotated station frame,** with 1,000 random local positions and velocities, including
    negative values, coordinates near `2⁸⁵` and the route's offsets:
    - **Exactly** equal to an independent computation with the *quantised* matrix: the test re-derives it from the
      stored words and its own half-away division.
    - Within `ε(c)` of the *exact* rotation. The oracle computes `numerators · c ÷ q·q` with a test-only 256-bit
      product (two `i128` limbs), since `2⁶¹ · 2⁸⁵` exceeds `i128`.
    - Round trips within §6's bound, and 100 repeated round trips (200 rotations) within §6's `E₂₀₀` (2.794 mm at
      10 km; ceiling 2.80 mm).
    - **Per-link admission.** Two identity-oriented sibling frames, each translated +1 µm from their parent: a reframe
      from one to the other starting at `position::MAX` returns `Code::Denied` at the parent, although the
      destination would fit.
    - Orientations compose; body rates are unchanged.
    - A down path whose wide `p − T` rotates back into range succeeds. A final position outside `in_range`, and a
      destination velocity outside `i64`, are refused with `Code::Denied`, not wrapped.
  - **Content-frame orientation words:** a non-canonical sign, a norm outside `2⁶⁰ ± 2³⁴`, and all zeros are each
    refused by `Content::new`, never normalised.
  - **Cross-section fixtures:**
    - a landing area whose frame binds another environment;
    - two mounts of one environment, with the pad of the other mount named;
    - a GUID that disagrees with its pad id;
    - an environment bound twice.
  - **`gravity_source`:** the cases of §5.3.
- **`uc-pack`, schema details:**
  - Paths: a name containing `/` or `#`; two same-named siblings (occurrences 0 and 1); a collapsed alias resolved by
    segment list.
  - `Interpreted`:
    - absent raw against an authored zero;
    - each model with two raw values: the ALE's `2.48000002` (8,928,000 ms) and `5.51000023` (19,836,001 ms) for
      `HoursPerRevolution`;
    - an `F32` fraction rounded once: Hurston's pressure bits, 91,192 Pa as `Atmospheres`;
    - a wrong model for a field (`Bar` on `rotation_period`) refused;
    - a negative rotation refused;
    - decimal `0.0004999` under `SecondsPerRevolution` (rounds to 0 ms) refused, and `0.0005` giving 1 ms;
    - a mismatched `si` refused at decode;
    - an `si` out of range refused;
    - decimal overflow, an exponent and 19 fractional digits refused;
    - a note id out of range refused.
  - Terrain: the section id's canonical form round-trips on the wire for a name containing `/`, `:`, `@` and `;` with
    occurrence 2, and a non-canonical id is refused. The two formerly colliding paths, `[("a",1),("xy@16:abcdef",2)]`
    and `[("a",11),("xy",1),("abcdef",2)]`, encode to distinct ids and each round-trips. The height formula is checked at samples 0, 16,384 and 65,535.
  - Collapse: an identity child with its own grid, or its own environment, is kept as a frame.
  - Frame kind: two placements of one class, distinguished by their `StarMapObject` types.
  - A frame's `link` provenance round-trips, including a composed `[Sourced, Declared]` link.
  - The interior composition fixture (§4).
  - **Encoding v3:**
    - round trip;
    - a non-identity word on a root or ship frame refused;
    - a non-canonical content orientation refused;
    - a `CP04` checkpoint refused;
    - a maximum-size registry within `MAX_BYTES`.
  - **A checkpoint refused** under a world with one frame's orientation changed by one quantum.
  - **A bundle without `world`** keeps F4's frames, and every existing test passes.
- **Archive test** (`scviewer-core/tests/world_pack.rs`, ignored, run at prep, like F2's):
  - Every frame placement equals N3's M1–M3 decimals, converted by `K` independently in the test, to the micrometre and
    the quaternion quantum.
  - Green Glade's container rotation passes the non-identity basis witness of §1.
  - Lorville's destination radii equal M4.
  - **The M5 gate.** Green Glade's gate pad (GUID `46d590e9…`) is resolved through the world frame and the environment
    section. Its pose equals M5's `Pos`/`Rotate`, converted independently by the same documented quantisation
    (millimetres, ppm basis columns), exactly; and its kind, dimensions and attachment equal the environment writer's.
    The pack's pose precision is the environment's (F2); the world adds no precision to a pad and claims none.
  - Each §5 item prints its resolution and provenance. Each interior link prints Sourced or Declared.
- **Cross-target.**
  - **Extraction.** Run on both targets independently from the same archive: Windows natively, Arch reading the P4k
    through `/mnt/c`. Section digests and the bundle digest must be equal.
  - **If Arch cannot read the archive.** That fact is recorded, and the parser fixtures below carry the cross-target
    check.
  - **Parser fixtures,** run by `scripts/check_determinism.ps1` on both targets: the decimal parser, `K`, quaternion
    canonicalisation, path construction, and ordering, applied to recorded XML excerpts (synthetic, not game-derived)
    whose outputs are compared.
- **Corpus.** Unchanged: the toy has no `world` section. The game's frame and corpus counts are unchanged.

**PR 2:**
- `terrain` codec round trip, and refusal of dimensions that disagree with the sample count.
- **Sampling unit tests:** the seam (u near 0 and 1), both poles (the south-pole clamp), the axis convention through
  `K⁻¹`, and a zero direction refused.
- **Archive test.** It reconstructs both N7 control sets independently from the archive:
  - the first node of each `riverParams` entry (19, all `eSpring`);
  - every immediate `RastarLocationEntity` child (173).

  It samples them through the section alone, then compares:
  - the counts;
  - r 0.9631 and 0.9793, to four decimals;
  - the RMS of 219.09 m and 145.91 m, to the centimetre.
- **Cross-target.** Extraction digests equal, as in PR 1.

## 8. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| World basis | the environment pack's (`K`) | established (F2/N6) |
| World placement width | `i64` µm in the pack; exact to s-units in the rules | declared |
| Content-frame orientation | `i32` quaternion, 2⁻³⁰ (F4's); reframe error bound per §6 | declared |
| Hurston rotation unit and epoch | per §5.1 | sourced or declared |
| Atmospheric pressure unit | per §5.2 | sourced or declared |
| Gravity outside grids | per §5.3 as WP-F5 §3.1 amends it: the client's grid rule (rows 4–5), the body rows within `R_out` (1–2) | rows 4–5 **Sourced** (`StarCitizen.exe 4.10.201.48085 class_148c51ff8__vf121`, `class_148c4d120__vf3`); rows 1–2 and 7 declared (WP-F5 §9) |
| Lorville quantum marker | per §5.4 | sourced or declared |
| Interior placement links | per §4, link by link | sourced, or declared plus an owner question |
| Terrain projection and scale | N7's (§3); raw ALE values sourced | declared interpretation (inferred by N7) |
| Body gravity and decay units | m/s² and m (WP-F5 §3.2) | **Sourced** by the client's body law (`StarCitizen.exe 4.10.201.48085 sub_142713e00`, `sub_14667f2f0`, `sub_14665de20`, `class_148c4ab80__vf5`); WP-F5 amends it |
| Frame kinds | `StarMapObjectType` where it maps; L1 a lagrange point by the route | sourced, or declared |

## Amendments from the investigation (PR 1)

The archive investigation (`out/f3/investigation.md`, evidence in `out/f3/evidence/`, gitignored) found three
places where the data differs from this design's assumptions, and settled several §5 items. Each amendment keeps
every stated guarantee.

- **Path segments.**
  - A segment is `{kind, name, occurrence}`. A container segment's name is the child's `@entityName`, not
    `@name`: `@name` is the socpak path and repeats among siblings (3,947 of Hurston's 4,999 children), while
    `@entityName` is unique among siblings in every manifest read.
  - A placed SOC entity (an instanced-interior gateway) is an entity segment named by its `EntityCryGUID`.
  - `path_id` prefixes each segment with `c` or `e`.
- **Decimals.** `@pos` and `@rot` are float text: up to 17 significant digits, up to 20 fractional digits, and
  exponents (`-1.110223e-16`).
  - The parser accepts an exponent and folds it into the scale. `digits` must still fit `i64` (17 significant
    digits do).
  - `scale` may go up to 60. Since `|digits × factor| ≤ 2⁶³ · 2⁶³ = 2¹²⁶ < ½ · 10³⁹` for any `i64` factor (the
    `Kilometres` factor of WP-F5 is 10⁹), a scale of 39 or more rounds to zero; up to 38 the division is exact in
    `i128` (WP-F5 code review r3: the earlier bound of 27 assumed factors below 2²², and dropped 10¹⁸ × 10⁻²⁷ km = 1 µm).
  - A positive exponent that makes `digits` overflow is an error.
- **Instanced interiors: one composed link.** The Lorville XL gateways are entities in the city's child container
  `lorville_sp_ext`. An interior frame's parent is therefore the city (or the station), and its link composes the
  container placements on the way, then the gateway, then the join:

  ```
  T(city←interior) = T(city←sp_ext) ∘ T(sp_ext←gateway) ∘ T(gateway←interior)
  ```

  With provenance `[Sourced, Sourced, Declared]`.
  - Green Glade's gateways are in the station's root SOC, so its chain is `[Sourced, Declared]`.
  - No join transform exists anywhere in the data (gateway class, interior, instance manifests), so
    `T(gateway←interior)` is the declared identity in both chains.
  - The join is the gateway class's `instance` field (Green Glade is not in `InstancedInteriorLocationMap`).
- **Which gateway (owner question).** Lorville has three XL top gateways (`-000`, `-001`, `-003`). Green Glade
  has six size-5 gateways for its large hangar. All are equally valid by the data. The route file pins one of each,
  marked as pending the owner's choice: Lorville `-000` (`4b02b14a…`), and Green Glade `_005` (`44f4f4af…`),
  which shares its exact pose with `HangarDoor_LargeFront-005`. F7 depends on the choice; F3's gates do not.
- **Settled items (§5).**

  | Item | Result | Provenance |
  |---|---|---|
  | Rotation unit | Hours per revolution | **Sourced**: the client's own field description, `StarCitizen.exe 4.10.201.48085 sub_1406878d0` (the ALE `General` serializer), "time for a full planet rotation in hours" |
  | Epoch | Phase 0 at tick 0 | Declared (the runtime consumer was not traced) |
  | Pressure | `Atmospheres` | Declared. Room states use 1.0 for habitable, which rules out Pa and kPa, but atmospheres and bar are 1.3 % apart and the data cannot tell them apart |
  | Gravity outside grids | Zero, by the walk | Declared. The data matches: Green Glade's exterior has no grid, L1 inherits a zero vector, the star and system have none |
  | Lorville marker | The city pivot | Declared. No marker or map reference exists in any of `lorville.socpak`'s 5,191 members |
  | Gravity and decay units | m/s² and m (decay *starts* at that altitude, `sub_140639170`) | Declared units |
  | Atmosphere heights | Kilometres (`sub_1406863d0`) | Kept raw (F5) |

- **Hurston's grid.** It has no `PhysicsGrid` element; only the ALE's `fInteriorGridRadius` (2,000 km). Its
  `Sphere` extent is therefore **Declared**.
- **Frame kinds.** The kind table is keyed by type GUID: Star `80846bb9…`, Planet `73efbf7b…`, LandingZone
  `d68b137c…` → city. Green Glade (`Manmade_VisibleOnInteraction`) and L1 (`Asteroid`) are declared station and
  lagrange point by the route.
- **Decided in the extractor.**
  - **Interiors.** An interior binds its hangar's environment, so a session bundle holds the world, the station's
    environment and both hangars' environments. Without them, `bundle_frames` refuses the bundle.
  - **Environment ids.** They are compared with the interior record's container path regardless of the `Data/`
    prefix, case and slash style; the record omits `Data/`.
  - **The route.** The system root's segment is the root manifest's own name (`stantonsystem`). The route lists every
    kept frame. Frames are written depth first, in source order: each step's key is its segment kind, then its source
    index (containers over the inline children, then the child manifest's; entities in SOC order), so a container
    and an entity at one index never collide. A frame's parent is its nearest kept ancestor by segment list. Two
    route entries that resolve to the same steps are one placement listed twice, an error. An entity segment is
    spelled as the archive spells its GUID, so one placement has one path.
  - **No collapsing.** An unkept container between two kept frames is composed into the link, so `collapsed` stays
    empty on this route. An unkept container with anything composition would drop (an authored physics grid, a
    `starMapRecord`, body evidence: an ALE, whose interior grid radius is a body grid) is refused with its path; the
    route must keep it as a frame. An environment binding belongs to the kept frame the route binds it at (whose own
    container must be the environment), so an unkept placement of the same socpak is composed like any other.
  - **The shared seam.** Decimal and basis conversion, segment matching, ordering, ancestry and integer composition
    are `uc_rules::placement`, called by the extractor and run over synthetic inputs by `uc-conformance`'s world
    witness on both targets. The traversal itself (the XML tree, manifest children, SOC entities and the walk) is the
    archive-independent crate `uc-world-walk`: the extractor gives it the archive's members, and the witness gives it
    a synthetic tree written as archive XML, on Windows and Linux, so both targets run the production traversal.
  - **Landing areas.** A pinned mount `interior/<i>:<name>` is node `i` of the environment writer's own hierarchy
    (`inspect_socpak_hierarchy`, depth first), whose name must match. The pad must exist once among the LandingArea
    entities of every SOC of that node's socpak (as the writer reads them), and its `landingarea.xml` is that
    socpak's. The route must spell the mount as the writer does (`interior/1:base`, never `interior/01:base`), and
    the pad id and the docking evidence paths are built from that mount and the GUIDs as authored. The route lists all three landing areas.
  - **Destination markers.** The route only selects a destination (its frame and record). The extractor searches the
    frame container's own SOCs for marker evidence, over every `Entity` element whether or not it has an
    `EntityCryGUID`: a `QuantumTravelMarker` entity, or an entity that references the record. One is the marker, **Sourced** at its authored position; several are an error for the route's owner. Without
    one, the extractor writes the frame origin as **Sourced** when the record is the frame placement's own
    `@starMapRecord`, no child placement references it, and the record's map type is not `onParentSurface`; otherwise
    the frame origin is the declared fallback with its reason. No destination on the phase 1 route has a marker entity;
    Hurston and Green Glade are Sourced; Lorville (a `LandingZone`, on its parent's surface) is Declared.
  - **No repeated names.** A repeated `@entityName` is an extraction error, not resolved by order, so every
    occurrence is 0.
  - **Grid ids.** The placement GUID (L1), the body entity GUID (Hurston's declared sphere), and the interior class
    GUID (the hangars).
  - **The identity join** is written as no composition, so it cannot move a quantum.
  - **Merging.** `sim-pack-merge` runs the cross-section checks (§6) on a bundle with a world section.
  - **Mounts and pad ids.** The station's root mount is `interior/0:rs_ext_hur-l1`. The hangar pad ids are
    `interior/1:hangar_xltop_001/49ea16e7…` and `interior/3:hangar_lrgfrnt_001/4cb68bf3…`, for F7.
- **A risk for F5: the spin sense.** `K` is a reflection. The spin axis is mapped by `K` as a direction, so a
  rotation about it in the pack basis has the opposite sense, as `K` does to quaternions. F5 must apply the period
  about `K · axis` with the reflected sense.
- **A risk for F7, not F3.** Both hangar pads are attached to a platform bone. The environment writer composes the
  attachment offset in the helper's frame without the `K` conjugation (`metadata.rs:182-191`). Whether that is
  consistent was not checked, and F3's gate pad (Green Glade's, at the root mount) does not use that path. F7's
  clearance work must check it.

## Amendments from WP-F5 PR 1

- **The gravity walk** (§5.3) follows the client's grid rule: a grid's own nonzero, non-inheriting vector overrides its
  parent's, and a grid that inherits or has a zero vector takes its parent's (rows 4–5, Sourced:
  `StarCitizen.exe 4.10.201.48085 class_148c51ff8__vf121`, `class_148c4d120__vf3`). A zero, non-inheriting grid no
  longer gives Zero. A body frame gives **Body** only within its gravity range `R_out` (rows 1–2, declared), beyond
  which its parent's source applies. On the route, no outcome changes in the authored non-body grids (L1 inherits and
  gets its parent's, as before; the hangars' own vectors override). One outcome does change: the shell of Hurston's
  frame between `R_out` (1,080 km) and its grid's edge (2,000 km) gave **Body** under F3 and gives the parent's source
  under F5, which is **Zero** because the star has no gravity (for example at 1,500 km; code review r7, pinned by
  `uc-rules` `the_shell_between_r_out_and_the_grid_edge_changed_source`). `gravity_source` takes the state's tick, since
  a spinning body's link turns (WP-F5 §2).
- **Units settled by the client's laws** (WP-F5 §3.2, §4.2): surface gravity in m/s² and the decay altitude in m
  (the body law), the template's pressure in atmospheres (the density law). Their notes now cite the client and their
  provenance is Sourced.
- **World schema 2** (§2, WP-F5 §4.3): `atmosphere_height`, `base_temperature`, `pressure_linear_falloff`; the
  `Kilometres` and `Kelvin` models. The archive test reproduces Hurston's `80.0` km (its text kept), 323.15 K and
  `t` = 0 from `EntityClassDefinition.ProceduralEntity`.

## Amendments from PR 2 (terrain)

- **The route** lists its terrain bodies (`terrain`: body paths below the system root, each a kept `Body` frame);
  `world-pack --terrain` adds one `terrain` section per body.
- **The map.** The body's ALE `data.General.tSphere.sMaterialTerrainPlanet` names the terrain material; its
  `Texture[@Map="TexSlot8"]` (the `PlanetTerrain` shader's elevation slot, as N7 found) names the source `.tif`, shipped
  as the `.dds` at the same stem. Exactly one such texture is required. The map must be one tightly packed 16-bit red
  plane (StarBreaker's `GlobalElevation`, N7's reader); Hurston's is 1024 × 1024, samples 141 to 65,535.
- **The values.** `fNegativeOffsetWorld` and `fScaleH` are kept as their ALE text (`0.25`, `4096`) under the
  `Fraction` and `Metres` models, Declared with N7's inference as the note; the projection is Declared too.
- **The rules.** `uc_rules::terrain` holds the containing-texel sampler and the exact height formula; `bundle_frames`
  refuses a terrain whose body path is not a body frame of the world section, a second terrain for one body (also
  impossible on the wire: the id is the body path), and a terrain without a world section. `Content::terrain(frame)`
  finds a body's terrain by its content frame.
- **Cross-target.** A `terrain` witness line (51 directions on four map sizes, through the seam, both poles, the
  octants and Lorville's direction; 32 heights) joins `check_determinism.ps1`; `uc-bot --pack` decodes the pack with
  the terrain section on both targets. Extraction reads the archive on Windows, as in PR 1.
- **N7's controls, reproduced.** Through the section alone: 19 spring nodes, r 0.9631, RMS 219.09 m; 173
  `RastarLocationEntity` children, r 0.9793, RMS 145.91 m. Lorville's pivot selects texel (700, 313), sample 30,245,
  866.341344 m.

## Amendments from WP-F6 PR 1

- **World schema 3** (§2, WP-F6 §3.1): each destination stores its map type's `onParentSurface` (the type record the
  destination's `StarMapObject` names, read by the extractor as before) with a note naming that type record. A
  schema-3 destination is its own wire type, so **schemas 1 and 2 keep their destination layout**: they decode and
  re-encode bytes written at `b3f1d64` byte for byte (`uc-pack/fixtures/world-schema{1,2}-b3f1d64.pack`). The rules
  require schema 3 of a bundle's world section. On the route, Lorville's flag is true, Hurston's and Green Glade's
  false (the archive test reads each type record independently).
- **Destination admission** (WP-F6 §9, in `bundle_frames`, so every bundle check refuses it): the arrival radius
  `≥ 1`, above the obstruction radius `≥ 0`, at most 2⁵⁰ µm; for every body ancestor of the destination's frame,
  `|marker in B| + arrival + 1 m ≤ r_B` by the norm.

## Amendments from WP-F6 PR 2

- **The arrival geometry** (§5.4, declared by WP-F6 §6.1 and §7.2): a quantum leg ends at the destination's arrival
  point, on the line from its marker toward the ship at the arrival radius (no lateral offset), and is committed into
  the destination's frame, or into the deepest child body grid of it that contains the point. The marker must be fixed
  in the route frame; a destination on its parent's surface (Lorville) is refused by PR 2 whatever the path.

## Amendments from WP-F7 PR 1

Session admission (`uc_rules::landing::admit`, in `bundle_frames`, so every bundle check refuses what a session
refuses; WP-F7 §3, §15):
- **Content resources.** Every `Pad` pose and every aperture of an environment section bound to a content frame has a
  64-bit id (BLAKE3 `derive_key("UnrealCitizen content resource v1")` over the kind byte, the environment section id
  and the pose or aperture id, each length-prefixed; the first eight bytes, little-endian). A zero id or two resources
  sharing one refuse the bundle, naming both; so do more than 65,536 pads or 2²⁰ frame apertures, and a landing area
  whose pad is unusable (dimensions outside 1 to 2²⁵ mm, or a basis that is not a rotation within 2 × 10⁶ ppm²).
- **Environment boxes.** Each environment section's integer AABB over every triangle of every layer, both aperture
  endpoints; a section without triangles has the empty box, meets nothing and takes no check.
- **Clusters.** A frame's anchor is its nearest ancestor-or-self that is a body frame or the root; the cluster of an
  anchor is the environment frames with that anchor.
- **Depth admission.** `S = ⌈√3 · 2²⁴ ÷ 60⌉ + B_max + R_max + C + Q + 2 mm + ⌈E_B⌉` (`R_max`, `B_max` the bundle's
  largest contact reach and contact band): every corner of a body's own cluster's boxes, carried into its frame, within
  `r_B − S` of its centre; every box of the cluster it sits in at least `r_B + h + S` from it; another body's
  environments counted by that body's sphere.
- **Static carry charges.** For every frame `F` and environment `E′` of one cluster, `S_W(F, E′)` (F5's per-link
  position bound at the largest `‖d‖₁` of `E′`'s box grown by `W = 2²² mm + R_max`, plus `⌈R_s ÷ 2²⁶⌉ + 1` per rotated
  link; a coordinate half turn pays the second only) at most 2²⁰ s-units. Every box within ±2⁶² mm of every frame of
  its cluster.
- **Body boundary round trip** (also amends WP-F5 §2.4's body admission): for every body `B` and proper ancestor `X`,
  `ε(X, B)`, F5's per-link position bound summed over the links from `X` to `B` (its own spinning link included, exact
  links 0) at the farthest point of `B`'s band; admitted when `2 · maxₓ ε ≤ h ÷ 2` (0.5 m). A spinning body's grid is
  therefore at most about 103,000 km (F5's 2⁴⁸ µm stays the static bound); Hurston's round trip is 9.679 mm.

## 9. Out of scope

- Gravity, atmosphere and spin laws (F5).
- Quantum arrival geometry and progress (F6).
- Pad spawn, touchdown and clearance (F7).
- Lorville city geometry (decision 6).
- Metre-scale terrain (N7: the coarse map only).
- The scenario bundle in the prepared record (F10).

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f3-brief-terra.md`) | 12 | Revised: one basis (`K`) with witnesses; F4's quantised link algebra with bounds and a stated error; the M5 gate at the pack's own precision; route file and hierarchical identities; interpreted fields with provenance; grid fields for the gravity fallback; the interior chain link by link, both hangars; canonical v3 rows; N7's full sampling, declared; extraction on both targets |
| 6 | Astra (`out/review/f3-brief-astra6.md`) | 2 (P3) | Fixed: the sign-dependent `i64` limit for a float shift; the type records' fields described as they are. **Implement** |
| 5 | Astra (`out/review/f3-brief-astra5.md`) | 6 | Revised: kinds keyed by the type record's GUID; OutOfRange in the gravity walk, and the star in Green Glade's walk; `E₂₀₀` for 100 trips; the inclusive 2⁶⁶ velocity bound and the sibling fixture; the magnitude check before a float shift; the period-rounding and terrain-collision fixtures |
| 4 | Astra (`out/review/f3-brief-astra4.md`) | 11 | Revised: sphere cap 2⁵⁰ µm (L1's 41,000 km grid); route-stated kinds with type-record provenance (L1 declared); the star kind (`OOC_Stanton` kept); a terminated terrain id; exponent-aware float conversion; zero period only for a zero raw; declared interpretations of sourced raws; a stored `mount` checked against the pad id; the closed-form drift bound; per-link admission as F4; the vis-area boundary fixture |
| 3 | Astra (`out/review/f3-brief-astra3.md`) | 12 | Revised: `Raw` keeps DataCore floats as their bits with one exact final rounding (Hurston 91,192 Pa); a per-field model table; the landing mount and the gateway pinned in the route; `WholeFrame` (declared) for the hangar's vis-area grid; one ordered gravity table with per-ancestor coordinates and overflow-safe containment; the wide down path, `Code::Denied`, F4's velocity bound; a drift bound for repeated trips; terrain id in an injective text form and an exact height formula; frame kind from the `StarMapObject` type; collapse only for pure wrappers |
| 2 | Terra (`out/review/f3-brief-terra2.md`) | 9 | Revised: orientation words checked for canonical form, never normalised; exact oracle on the quantised matrix plus a 256-bit oracle on the exact rotation; the error recurrence, corrected (27.9 µm for a 10 km round trip); the interior chain's directed transforms, link provenance in the pack, failure without a gateway; landing areas bound to their frame's environment and GUID; interpretation rules per body with an epoch field; `Interpreted` with optional raw decimals and validated notes; structured paths; `gravity_source` by frame membership |
