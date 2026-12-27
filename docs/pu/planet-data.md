# Hurston terrain near Lorville (WP-N7)

> **Owner disposition (2026-11-29, D23, `docs/05-game-direction.md` §10).** Reference only. UnrealCitizen generates
> its own systems and does not reconstruct Star Citizen's planets, moons or systems. The game generates its surfaces at
> run time from a seed over the authored layers listed here. The Lorville elevation sample shows what a planet in Star
> Citizen's style looks like and is a fine aesthetic reference for the generator, but it is not used directly.
> (Since then Phase 1 does use the coarse map, for the approach to Lorville: owner, 2026-11-30,
> `docs/04-persistent-universe.md` §8. The generator does not.) The
> recommendation below was made under the original brief and is adopted for that approach only. Everything here (findings, commands,
> `scviewer p4k-member`, `scviewer planet-grid`) stays available to cite. WP-N7 continues, narrowed to surface materials
> and ground cover.

**Recommendation [inferred]. Use a partial reconstruction for the approach.** Hurston ships a geolocatable elevation map, surface materials, ecosystem relief and placed terrain modifiers. The material-bound elevation map resolves features several kilometres across. Lorville also has authored landing geometry. The spike establishes a coarse approach surface and separate landing-area placements. It leaves the continuous, metre-scale collision surface between them unresolved. Decided since (owner, 2026-11-30, `docs/04-persistent-universe.md` §8): Phase 1 lands on the authored pads, with the coarse map for the approach and no synthetic contact surface.

Read-only inspection of LIVE `4.10.201.48085`, change `13220821`, on 2026-11-29. **[verified]** denotes bytes, record fields, joins or calculations repeatable from this build. **[inferred]** denotes their proposed physical meaning or an interpretation of the engine's evaluation. All exports live under `out/`.

## The sample

| Quantity | Result |
|---|---|
| Source [verified] | `Data/Textures/planets/global/stanton/stanton1/stanton1_global_elev.dds`, bound by Hurston’s terrain material. One 1024 × 1024 plane, 128-byte legacy DDS header, 16-bit unsigned red, little endian, mask `0xffff`. |
| Geographic anchor [verified] | The `ObjectContainer_Lorville_City` child in `stanton1.xml` has body-relative position (−328989.165269, −752434.615701, 572120.273853). Its radial distance exceeds the reference radius by 856.30 m [inferred units]. |
| Native grid [verified] | `out/lorville-global-elevation-u16.csv`, 9 rows × 9 columns. Columns 696–704 increase eastward, rows 309–317 increase southward under the projection below. Min **21969**, max **30997**, centre **30245** at zero-based (700, 313). No interpolation. |
| Physical interpretation [inferred] | 34.8640° N, 113.6165° W in the body frame. Native spacing here is about 5.03 km east–west and 3.07 km north–south. Approximate relief is **349.08–913.34 m** above the reference sphere, with **866.34 m** at the centre. The CSV preserves the original integer precision. |

**Horizontal registration [inferred].** With Z north and the seam at +X, use `u = atan2(y,x)/(2π) mod 1`, `v = 0.5 − atan2(z,hypot(x,y))/π`. Take the containing texel, wrap longitude and clamp the south pole to the last row. In a check against the 19 river spring heights, this orientation gave the highest positive correlation across both longitude signs, both latitude signs and every whole-column seam offset of the native map. The city pivot was excluded from that check.

**Height scale [inferred].** The trial conversion is `(sample/65535 − fNegativeOffsetWorld) × fScaleH`, using 0.25 and 4096 from this ALE. It gives the following comparisons without fitting a scale or offset to the positions. Each row compares independent authored fields with the containing texel. These residuals include local relief, placement offsets and sampling error.

| Control set [verified calculations] | N | Reference height | Pearson r | RMS difference |
|---|---:|---|---:|---:|
| First node of each `riverParams.data[].value.nodes` | 19 | All have type `eSpring` and a stored `height` | 0.9631 | 219.09 m |
| All immediate `RastarLocationEntity` children in the body manifest | 173 | Length of child `pos` minus `fPlanetTerrainRadius` | 0.9793 | 145.91 m |

The raster has a second representation [verified]. The sibling `stanton1_global_displ.r16` has exactly 2,097,152 bytes. Interpreting its words **big endian**, 517,338 samples equal the DDS value and 531,238 exceed it by one. This checks the entire map and its row order. It does not establish a byte-order rule for every ecosystem tile.

## From the system to a terrain sample

| Shipped source and format | What can be recovered |
|---|---|
| `Data/ObjectContainers/PU/system/stanton/stantonsystem.socpak` → `stantonsystem.xml` | [verified] The child `OOC_Stanton_1_Hurston` places the body at (12850457093, 0, 0), identity quaternion, with `starMapRecord=551af60b-7727-4936-acc7-763d25d7a1de`. Positions in metres [inferred]. |
| Same directory, `stanton1.socpak` → `stanton1.xml`, `stanton1/pivot.entxml`, `stanton1.ale` | [verified] `ExposedEntities/Entity/@guid`, pivot `EntityCryGUID` and ALE `GUID` all equal `4a5792ad-b471-5840-189c-8b77e858deb5`. The pivot is a `ProceduralEntity`. The ALE is CrCh 0x746, chunk 1 (type 0x11, version 21), containing JSON. `data.General.bV5Planet=eV4`. |
| Body manifest and ALE `data.General` | [verified] Manifest `planetAxis=(0,0,1)`, `planetRadius=1000000`, `planetRotationSpeed=2.48`. ALE `tSphere.fPlanetTerrainRadius=1000000`, `fRotationSpeed=2.48000002`. Radius in metres [inferred]. The spin unit, epoch and phase remained open here → resolved by WP-F3 §5.1 and WP-F5 §2.2 (`docs/04-persistent-universe.md` §4: "Hurston rotation", "Spin epoch"). |
| ALE `data.General.tSphere.physProperties` | [verified] Signed `fGravity=-9.81000042`, `fGravityDecayAltitude=10000`, `fInteriorGridRadius=2000000`. Acceleration in m/s² and distances in metres [inferred]. The decay law was unresolved here → resolved by WP-F5 §3.2 (`docs/04-persistent-universe.md` §4: "Body gravity law"). |
| ALE `data.General.tSphere.sMaterialTerrainPlanet` → `Data/Textures/planets/global/stanton/stanton1/stanton1.mtl` | [verified] CryXmlB material, `Shader=PlanetTerrain`, `%DISPLACEMENT_MAPPING`. TexSlot8 names the source `stanton1_global_elev.tif`; the shipped resource at that stem is the DDS sampled here. TexSlot3 names `stanton1_global_splat_skyl.tif`, TexSlot4 `stanton1_global_clim_skyl.tif`, TexSlot6 `textures/planets/global_data_offset_1024_stanton1.tif`. |
| ALE `data.General.uniqueEcoSystemsGUIDs` → `Data/Libs/EcoSystems/PU/system/planet_techv4/*.eco` | [verified] All 16 GUIDs join to shipped JSON ecosystems. For example, `57cb7857-f2e2-c7aa-4c16-031817282a5f` joins to `techv4_flatland_plain_01.eco`. Its `Textures` fields name climate, data and normal maps, `flatland_plain_01/flatland_plain_01_displ.r16` and `flatland_plain_01/flatland_plain_01_mask.r8`. The latter two exist under `Data/Textures/planets/terrain/` (8,388,608 and 1,048,576 bytes). These are reusable terrain inputs. The exact tile, orientation and blend at a landing gear position remain unresolved. |
| ALE `data.General.brushes`, `textureLayers.groundLayers`, `uniqueObjectPresetsGUIDs`; `data.splatMap`, `randomOffset` | [verified] 24 brushes, 32 ground layers, 256 object preset GUID entries. Ground layers pair textures with surface type and group, e.g. `rock_jagged_01_diff.dds` / `rock_dense` / `sand`. The splat and offset grids each declare 1024 × 1024. At row 313, column 700 their respective byte tuples are (116,199,192,0) and (87,240). Byte 2 (zero-based) of every splat tuple equals the corresponding R8 texel of the material-bound `_global_splat_skyl.dds`. The meaning of the packed value 192 at Lorville remains unresolved. |
| `stanton1a.socpak` → `stanton1a.ale` → the referenced `stanton1a.mtl` | [verified] A Hurston moon uses the same eV4 chain. Radius 344500, gravity −3.5, rotation scalar 5.51000023, TexSlot8 `stanton1a_global_elev.tif`. The shipped elevation DDS is 512 × 512. This is a second format check. Horizontal and vertical calibration above applies to Hurston. |

### Area entities and local placement

- [verified] `EntityClassDefinition.PlanetAreaEntity` (GUID `ec4865b3-888b-452d-b877-484f7f210365`) contains `SEntityComponentPlanetAreaParams`. Defaults include `areaType=Hole`, `areaFitting=Loose`, size, LOD and override. Placed values come from the container. The root `stanton1/metadata/entitycomponentplanetarea.xml` has 34 entries and the Lorville equivalent has 30. Each gives a relative pose, size, numeric area and fit types, LOD and override. Join editor object `@guid` to metadata `@CryGUID`. In `lorville_editor.xml`, `PlanetAreaEntity-020` joins via `4080fa4f-7a88-c862-bc34-7b1fc356738e` to a (2800,400,400) volume with `areaType=0` and `fitType=1`. `Fauna_Exclusion_001` joins to a (17000,44000,2000) volume with `areaType=3`. These entries carry volume rules. The planet material reference comes from the procedural body’s ALE.
- [verified] ALE `data.areas` contains 581 planet-relative 3×4 transforms with GUID and shape/type, including 13 `eHole`, 225 `eExcludeLargeScaleObjects` and 343 `eExcludeAllObjects`. The Lorville child references `Data/objectcontainers/pu/loc/flagship/stanton/lorville/lorville.socpak`, with rotation (w,x,y,z) = (0.63022727,0.17366207,−0.43397915,0.61993325). Compose the city’s transform with its metadata poses to place those volumes in the body frame [inferred].
- [verified] Local relief has explicit modifier inputs. `lorville/metadata/entitycomponentpushpullmodificationobject.xml` joins to `PushPullModificationAreaEntity` via `464dfad6-2cd2-c9d5-e5ae-5b963ed7ba8d`. Its local centre is (−3111.44, −12398.93, −63.50), size 450, strength 10.2, pull 0. The body’s `stanton1/metadata/entitycomponentnoisysmoothingmodificationobject.xml` includes size, roll-off, strength, noise frequency and seed. Units of modifier strength and the evaluator/order relative to terrain displacement remain open.
- [verified] `EntityClassDefinition.LandingArea` instead supplies `LandingAreaComponentParams`. Following the Lorville XL hangar instance to `hangar_xltop_001.soc` gives an actual `LandingArea` with dimensions (160,272,64), metres [inferred]. The existing visual SOC exporter skips both area classes. A placed pad provides a landing target. Contact still needs the pad or terrain geometry. [N3 placement and hangar chain](data-inventory.md)

### Atmosphere

[verified] The pivot's `EntityComponentAtmosphereContainer` binds three separate DataCore records. `state/@stateTemplate=99c6d998-40e6-4a38-8057-7832c93af213` resolves to `AtmosphereStateTemplate.Stanton1` (pressure 0.9, temperature 323.15, humidity 0.6). `atmosphericComposition/@compositionRecord=56bf7e0e-95ec-4057-a46d-a895f2d60901` resolves to `AtmosphericCompositionTemplate.Stanton1` (nitrogen 78 parts and oxygen 21, plus three trace entries). `@behavior=b490afe9-5982-4919-9c51-8090fe7dc8a2` resolves to `AtmosphereBehavior.Pyro1`, with atmospheric heating enabled. The body pivot also binds a wind map and a day/night temperature record. Kelvin and humidity fraction are [inferred]. The pressure unit was unresolved here → resolved by WP-F3 §5.2 and WP-F5 §4.2: atmospheres (`docs/04-persistent-universe.md` §4: "Atmospheric pressure unit").

[verified] The ALE has `atmoParams.General.AtmoHeight=80`, Rayleigh `HeightScale=10` and Mie `HeightScale=2`. These fields accompany optical scattering parameters. No physical density-versus-altitude or gravity-decay equation was established from the inspected records. Aerodynamic density needed separate evidence → resolved by WP-F5 §4.2, §4.3: it follows from the surface pressure and temperature, with `AtmoHeight` in kilometres as the top; the optical height scales are not used (`docs/04-persistent-universe.md` §4: "Pressure profile and density", "World schema 2").

### What still needs an evaluator

[verified] The ALE enables random offsets and ecosystem blending, carries `fFractalScale=2`, `fMediumLayerDisplacementScale=25` and `iTessDepth=4`, and names material and spawn assets. `Engine/ShaderCache_EXT.pak` → `Shaders/PlanetTerrain.ext` declares displacement mapping, domain-shader displacement and a CPU-displacement permutation. The file declares shader switches. It contains no equations for combining the layers. The P4k also ships D3D11 and Vulkan shader caches.

[inferred] A faithful contact surface needs the ecosystem selection and UV transforms, random offsets, relief blend, local modifiers and their evaluation order, plus city collision geometry. The named-body and terrain-path inventory, the root and city member inventories, and the linked materials establish several inputs. They yielded no identified baked, metre-resolution Lorville collision heightfield or validated CPU evaluator. The existence of shader permutations alone cannot establish which one governs physics. A game-derived coarse surface is feasible today. Phase 1 lands on the authored pads (owner, 2026-11-30); procedural contact remains open.

## Reproduce from the worktree

PowerShell, using this checkout's debug target. The member and grid commands open only the archive index and requested files. They accept the global `--p4k` override for fixtures and otherwise auto-discover the install. A missing member or unsupported elevation layout exits with an error.

```powershell
$env:CARGO_TARGET_DIR = Join-Path $PWD 'target'
cargo build -p scviewer-cli
$sc = Join-Path $env:CARGO_TARGET_DIR 'debug/scviewer.exe'
$sb = Join-Path $env:CARGO_TARGET_DIR 'debug/starbreaker.exe'
$sys = 'Data/ObjectContainers/PU/system/stanton'
$body = "$sys/stanton1.socpak"
New-Item -ItemType Directory -Force out/n7 | Out-Null

& $sc p4k-member $body --list | Set-Content -Encoding utf8 out/n7/body-members.txt
# Text XML, decoded CryXmlB, CrCh JSON and binary respectively
& $sc p4k-member $body stanton1.xml | Set-Content -Encoding utf8 out/n7/body.xml
& $sc p4k-member $body stanton1/pivot.entxml
& $sc p4k-member $body stanton1.ale --chunks
& $sc p4k-member $body stanton1.ale --chunk 1 | Set-Content -Encoding utf8 out/n7/body.json
& $sc p4k-member $body stanton1.altg

$manifest = [xml](Get-Content -Raw out/n7/body.xml)
$ale = Get-Content -Raw out/n7/body.json | ConvertFrom-Json
$sphere = $ale.data.General.tSphere
$child = $manifest.SelectSingleNode("//Child[@entityName='ObjectContainer_Lorville_City']")
$mtl = [xml]((& $sc p4k-member ('Data/' + $sphere.sMaterialTerrainPlanet)) -join "`n")
$elevation = 'Data/' + [IO.Path]::ChangeExtension($mtl.SelectSingleNode("//Texture[@Map='TexSlot8']").File, 'dds')
& $sc planet-grid $elevation --position $child.pos --radius 4 |
    Set-Content -Encoding ascii out/lorville-global-elevation-u16.csv
if ($LASTEXITCODE -ne 0) { throw 'Grid read failed' }
Get-Content out/lorville-global-elevation-u16.csv
```

Expected stderr for the grid: `1024x1024 source; centre (700,313); 9x9 grid; u16 range 21969..30997`. With ASCII, CRLF and a trailing newline, the CSV SHA-256 is `6F86BBB2E8CF8FAC688A2BDA8BE66A0010D6CFC8ECB8DAB2052311DA1F3384DD`.

### Follow the references

```powershell
$city = $child.GetAttribute('name')
& $sc p4k-member "$sys/stantonsystem.socpak" stantonsystem.xml | Select-String 'OOC_Stanton_1_Hurston'
$manifest.SelectSingleNode('//ExposedEntities/Entity[@planetAxis]').OuterXml
& $sc --no-cache record EntityClassDefinition.PlanetAreaEntity
& $sc p4k-member $city lorville_editor.xml | Select-String 'PlanetAreaEntity-020|Fauna_Exclusion_001'
& $sc p4k-member $city lorville/metadata/entitycomponentplanetarea.xml
& $sc p4k-member $body stanton1/metadata/entitycomponentplanetarea.xml
& $sc p4k-member $city lorville/metadata/entitycomponentpushpullmodificationobject.xml
& $sc p4k-member $body stanton1/metadata/entitycomponentnoisysmoothingmodificationobject.xml
& $sc p4k-member $city --list | Set-Content -Encoding utf8 out/n7/city-members.txt
& $sc p4k-member Engine/ShaderCache_EXT.pak Shaders/PlanetTerrain.ext
& $sc p4k-member Data/Libs/EcoSystems/PU/system/planet_techv4/techv4_flatland_plain_01.eco
$ale.data.areas | Group-Object type
$ale.data.General.uniqueEcoSystemsGUIDs
$ale.data.General.textureLayers.groundLayers | Select-Object -First 1

$pivot = [xml]((& $sc p4k-member $body stanton1/pivot.entxml) -join "`n")
$atm = $pivot.SelectSingleNode('//EntityComponentAtmosphereContainer')
foreach ($id in $atm.state.stateTemplate, $atm.atmosphericComposition.compositionRecord, $atm.behavior) {
    & $sc --no-cache record $id
}
$hang = 'Data/objectcontainers/pu/loc/mod/common/hangar/util_a'
& $sc p4k-member "$hang/hangar_xltop_001_lorville.socpak" hangar_xltop_001_lorville.xml | Select-String 'external="1"'
$base = [xml]((& $sc p4k-member "$hang/hangar_xltop_001.socpak" hangar_xltop_001.soc) -join "`n")
$base.SelectSingleNode("//Entity[@EntityClass='LandingArea']//dimensions").OuterXml
$moon = (& $sc p4k-member "$sys/stanton1a.socpak" stanton1a.ale) -join "`n" | ConvertFrom-Json
$moon.data.General.tSphere
& $sc p4k-member ('Data/' + $moon.data.General.tSphere.sMaterialTerrainPlanet)
& $sc planet-grid Data/Textures/planets/global/stanton/stanton1a/stanton1a_global_elev.dds --position '1,0,0' --radius 0
```

For inventory and bulk comparison the vendored CLI supplies `p4k list` and `p4k extract`. If its debug binary is absent, build it with `cargo build --manifest-path vendor/StarBreaker/Cargo.toml -p starbreaker --bin starbreaker`. The regular expressions below select archive names. They do not assume all resources with “height” in their names are terrain.

```powershell
& $sb p4k list --regex '(?i)hurston|stanton1|lorville|terrain|heightmap|heightfield|ecosystem|planetdata|planettech' |
    Set-Content -Encoding utf8 out/n7/index.txt
& $sb p4k list --regex '(?i)(shadercache.*\.pak|\.(cfx|cfi|hlsl|glsl|cfxb|usf|heightfield|hgt|heightmap))$'
& $sb p4k extract -o out/n7 --regex '(?i)^Data[/\\]Libs[/\\]Ecosystems[/\\].*\.eco$'
Get-ChildItem out/n7/Data/Libs/EcoSystems -Recurse -Filter '*.eco' |
    ForEach-Object { Get-Content -Raw $_.FullName | ConvertFrom-Json } |
    Where-Object GUID -in $ale.data.General.uniqueEcoSystemsGUIDs | Select-Object GUID,name
& $sb p4k extract -o out/n7 --regex '(?i)^Data[/\\]Textures[/\\]planets[/\\]global[/\\]stanton[/\\]stanton1[/\\]stanton1_global_(displ\.r16|elev\.dds|splat_skyl\.dds)$'
```

### Independently check the placement controls

The following check uses the actual DDS payload exported above. Its projection and scale are explicit so they can be tested against other hypotheses. Node reads local files only. The two comparison sets use the same membership as the results table.

```powershell
@($manifest.SelectNodes('/ObjectContainer/ChildObjectContainers/Child') |
    Where-Object { $_.class -eq 'RastarLocationEntity' } |
    ForEach-Object { $_.pos }) | ConvertTo-Json | Set-Content -Encoding utf8 out/n7/sites.json
@'
const fs = require('node:fs');
const json = name => JSON.parse(fs.readFileSync('out/n7/'+name, 'utf8').replace(/^\uFEFF/, ''));
const j = json('body.json').data, sphere = j.General.tSphere;
const dir = 'out/n7/Data/Textures/planets/global/stanton/stanton1/stanton1_global_';
const dds = fs.readFileSync(dir+'elev.dds'), r16 = fs.readFileSync(dir+'displ.r16');
const splat = fs.readFileSync(dir+'splat_skyl.dds');
const w = dds.readUInt32LE(16), h = dds.readUInt32LE(12);
const at = i => dds.readUInt16LE(128 + 2*i);
const deltas = new Map();
let matches = 0;
for (let i = 0; i < w*h; i++) {
    const d = r16.readUInt16BE(2*i) - at(i);
    deltas.set(d, (deltas.get(d) || 0)+1);
    if (splat[148+i] === j.splatMap[4*i+2]) matches++;
}
console.log('R16 minus DDS counts', deltas, 'splat matches', matches);
function height([x,y,z]) {
    const u = (Math.atan2(y,x)/(2*Math.PI)+1)%1;
    const v = 0.5-Math.atan2(z,Math.hypot(x,y))/Math.PI;
    const i = Math.floor(u*w) + w*Math.min(h-1,Math.floor(v*h));
    return (at(i)/65535-sphere.fNegativeOffsetWorld)*sphere.fScaleH;
}
function report(label, pairs) {
    const n = pairs.length;
    const mean = k => pairs.reduce((s,p)=>s+p[k],0)/n;
    const a = mean(0), b = mean(1);
    let xx=0, yy=0, xy=0, ss=0;
    for (const [x,y] of pairs) {
        xx+=(x-a)**2; yy+=(y-b)**2; xy+=(x-a)*(y-b); ss+=(x-y)**2;
    }
    console.log(label, n, 'r', xy/Math.sqrt(xx*yy), 'RMS', Math.sqrt(ss/n));
}
report('springs', j.riverParams.data.map(r => {
    const node = r.value.nodes[0]; return [height(node.position), node.height];
}));
report('placements', json('sites.json').map(pos => {
    const p = pos.split(',').map(Number);
    return [height(p), Math.hypot(...p)-sphere.fPlanetTerrainRadius];
}));
'@ | node
```
