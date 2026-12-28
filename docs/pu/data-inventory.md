# WP-N3 · Flight, quantum and frame data inventory

**Recommended first slice [inferred].** Fly the **Drake Golem from HUR-L1 Green Glade Station to Lorville on Hurston**. The station has authored pads and instanced hangars. Hurston has a terrain radius, gravity, atmosphere and a named landing destination. The station is about **1,289,045 km from the body centre** [inferred], giving the flight a distinct quantum leg before atmospheric descent. Use the **C2** to test large-hangar clearance and the **Gladius** to test fast local flight. The owner chose this route and these ships on 2026-11-30 (`docs/04-persistent-universe.md` §8).

**Register finding [inferred].** Keep the millimetre lattices for Phase 0. Test the tick and send rates separately. Replace a universal 128 m interest cell with frame-dependent interest. At forward boost the Gladius crosses 128 m in **0.246 s** [inferred]. At rated quantum cruise the C2 crosses it in **0.240 µs** [inferred].

## Scope and evidence

The source was the auto-discovered Star Citizen LIVE install identified by the project as **4.10.2**. Its installed `build_manifest.id` reports `Data.Version = 4.10.201.48085` and `Data.RequestedP4ChangeNum = 13220821` [verified]. All work was read-only. No Cargo or Unreal build ran.

**[verified]** means I ran the query and saw the value. **[inferred]** covers units absent from the source, calculations, interpretations and proposals. A label on a table column or a group of fields applies to every value in it. Decimal displays are rounded where the distinction is only float precision. Vectors retain source `x,y,z` order. Container quaternions use `w,x,y,z`.

### Reproducing the queries

Run these PowerShell definitions from the repository root. Each command in the tables expands to the indicated executable and arguments.

```powershell
$sc = '.\target\release\scviewer.exe'
function N3R($id)   { & $sc --no-cache record $id }
function N3E($name) { N3R "EntityClassDefinition.$name" }
function N3X($path) { & $sc --no-cache p4k-xml $path }

& $sc --help
'record','p4k-xml','ls','search','catalog' | ForEach-Object { & $sc --no-cache $_ --help }
Get-Content -Raw 'C:\Program Files\Roberts Space Industries\StarCitizen\LIVE\build_manifest.id'
```

In field paths, `C[T]` means the entry of `Components[]` whose `__type` is `T`. For ship columns below, the following are the exact record and XML queries.

| Source | C2 | Golem | Gladius |
|---|---|---|---|
| Hull **H** | `N3E CRUS_Starlifter_C2` | `N3E DRAK_Golem` | `N3E AEGS_Gladius` |
| Flight controller **F** | `N3E Controller_Flight_CRUS_Starlifter` | `N3R 5aa2173c-b2a9-4d4f-aa22-809e864984de` | `N3E Controller_Flight_AEGS_Gladius` |
| Quantum drive **Q** | `N3E QDRV_JUST_S03_Kama_SCItem` | `N3R fc3fadaa-cd29-4ac5-a2f5-51d4988d3def` | `N3E QDRV_WETK_S01_Beacon_SCItem` |
| Quantum tank **T** | `N3E QTNK_CRUS_Starlifter` | `N3R 0ac5b393-3462-41a3-ab4f-7940e1de6ac1` | `N3E QTNK_AEGS_Gladius` |
| Vehicle XML **V** | `N3X Data/scripts/entities/vehicles/implementations/xml/crus_starlifter.xml` | `N3X Data/Scripts/Entities/Vehicles/Implementations/Xml/drak_golem.xml` | `N3X Data/scripts/entities/vehicles/implementations/xml/aegs_gladius.xml` |

**One CLI limitation matters for verification.** `scviewer ls` lists geometry and geometry-containing directories. `p4k-xml` reads a top-level archive member. I ran `N3X Data/ObjectContainers/PU/system/stanton/stanton1.socpak` and got `neither CryXmlB nor UTF-8 text` [verified]. The system manifests, physical planet data and placed pads are **inside** those containers. For those values, Appendix B gives the exact supplementary command I used with the already-built SCBridge archive reader, auto-discovery and an in-memory ZIP. No extraction directory is needed.

## 1. Ship flight

### Hull, controller and loadout

The loadout join is `H.C[SEntityComponentDefaultLoadoutParams].loadout.entries[]`, keyed by `itemPortName`. Follow `entityClassName` or `entityClassReference`. The Golem uses a GUID with an empty name for its controller, drive, tank and thrusters [verified]. Its three GUID queries above resolve to `EntityClassDefinition.Controller_Flight_DRAK_Golem`, `EntityClassDefinition.QDRV_JUST_S01_Goliath_SCItem` and `EntityClassDefinition.QTNK_DRAK_Golem` respectively [verified].

`H.C[VehicleComponentParams].vehicleDefinition` supplies **V**. `modification` is empty for all three hulls [verified]. A ship that has one takes its parts, ports and mass from the file as that modification changes it (`starbreaker_3d::vehicle_file`; the M2, the Avenger Titan). The C2 references the shared Starlifter XML [verified]. The mass below is the authored root-part mass. Fuel, cargo and installed equipment can change the mass relevant to flight [inferred].

| Query and field | Unit | C2 [verified] | Golem [verified] | Gladius [verified] |
|---|---|---:|---:|---:|
| `V /Vehicle/Parts/Part[@mass]/@mass`, root animated part | kg [inferred] | 2,339,240.06 | 69,217 | 48,552.06 |
| `H.C[VehicleComponentParams].maxBoundingBoxSize` | m [inferred] | (94,70,23) | (15.5,7,5) | (17.5,21,5.5) |
| `F.C[IFCSParams].scmSpeed` | m/s [inferred] | 160 | 203 | 226 |
| `F.C[IFCSParams].boostSpeedForward` | m/s [inferred] | 320 | 280 | 520 |
| `F.C[IFCSParams].boostSpeedBackward` | m/s [inferred] | 170 | 210 | 268 |
| `F.C[IFCSParams].maxSpeed` | m/s [inferred] | 950 | 1,010 | 1,193 |
| `F.C[IFCSParams].maxAngularVelocity` | °/s [inferred] | (20,30,18) | (43,140,43) | (68,200,52) |
| `F.C[IFCSParams].speedProfile.angularVelocity` | °/s [inferred] | (60,200,60) | (60,200,60) | (77,200,55) |
| `F.C[IFCSParams].authoredMotionLimits.linearMaxAcceleration` | m/s² [inferred] | 400 | 400 | 400 |
| `F.C[IFCSParams].authoredMotionLimits.rotationMaxAcceleration` | °/s² [inferred] | (400,400,400) | (400,400,400) | (400,400,400) |
| `F.C[IFCSParams].afterburner.afterburnAccelMultiplierPositive` | multiplier [inferred] | (1.35,1.5,1.3) | (1.3,1.55,1.3) | (1.3,1.55,1.3) |

The shared acceleration ceilings do little to distinguish these ships. An illustrative **C2 forward acceleration** is **68.03 m/s²** [inferred], using `(4 × 29,810,740 + 2 × 11,395,100 + 2 × 8,554,493) / 2,339,240.06` from its eight `+Y` main ports and root mass. That calculation assumes full aligned thrust, the `thrustCapacity` profile and root mass alone. Loaded mass, power assignment, damage, spool and controller limits are required for an achievable acceleration [inferred].

**Centre of mass and inertia.** No numerical ship-space centre of mass or inertia tensor was exposed in the three hull records or vehicle XMLs inspected [verified within H and V]. Each hull does point to a CGF at `H.C[VehicleComponentParams].physicsGrid.physicsProxy.path` [verified]. A grid proxy, bounding-box midpoint or XML effect helper is insufficient evidence for the rigid body's mass distribution [inferred]. A canonical angular acceleration calculated from torque remains open.

### Thruster force, direction and group

The item fields are `C[SCItemThrusterParams].thrusterType`, `.thrustCapacity` and `.thrustCapacityNew`. Force is **newtons [inferred]**, supported by the adjacent field name `fuelBurnRatePer10KNewton` [verified]. Directions below are the **tokens actually present** in `V //Part[@name=<itemPortName>]/ItemPort/@flags`. A pair such as `+X −Z` identifies authored axis flags. It does not supply a normalized nozzle vector or a lever arm. `main rear` is a literal mounting description.

Each row gives the suffix of the `EntityClassDefinition` record after the stated prefix. **Appendix A** reproduces every port individually, including repeated instances, their exact port names, raw flag spelling and both force fields.

| Hull and record prefix | Item suffix [verified] | Installed count [verified] | Group [verified] | `thrustCapacity` / `thrustCapacityNew` [verified] | Mount flags on those ports [verified] |
|---|---|---:|---|---:|---|
| `CRUS_Starlifter_Thruster_` | `Main` | 4 | Main | 29,810,740 / 0 | +Y |
| C2 | `Main_Aux` | 2 | Main | 11,395,100 / 0 | +Y |
| C2 | `Main_Aux_1` | 2 | Main | 8,554,493 / 0 | +Y |
| C2 | `Retro` | 2 | Retro | 6,697,123 / 0 | −Y, retro |
| C2 | `Mav_Front` | 4 | Maneuver | 5,497,638 / 0 | Left +X, right −X, with bottom +Z or top −Z |
| C2 | `Mav` | 10 | Maneuver | 17,292,570 / 0 | Left +X or right −X, with ±Z on upper/lower ports |
| C2 | `VTOL_Wing_Left`, `VTOL_Wing_Right` | 1 each | Main | 14,116,830 / 0; 13,978,510 / 0 | +Z |
| C2 | `VTOL_Side_Left`, `VTOL_Side` | 1 each | Main | 14,908,770 / 0 each | +Z |
| `DRAK_Golem_Thruster_` | `Main`, `Main_Right` | 1 each | Main | 3,352,000 / 0; 3,350,000 / 0 | `main rear` |
| Golem | `Front_Retro` | 2 | Retro | 1,305,000 / 0 | −Y, retro |
| Golem | `Mav_Fixed_Bottom` | 4 | Maneuver | 1,310,000 / 0 | +Z |
| Golem | `Mav_Fixed_Top` | 4 | Maneuver | 785,000 / 0 | −Z |
| Golem | `Mav_Fixed` | 4 | Maneuver | 2,253,000 / 0 | Left +X, right −X |
| Golem | `Front_VTOL` | 2 | Maneuver | 190,000 / 0 | −Y, retro |
| Golem | `VTOL_Retro_Left`, `VTOL_Retro_Right` | 1 each | Retro | 190,000 / 0 each | −Y, retro |
| Golem | `Main_VTOL`, `Main_VTOL_Right` | 1 each | Main | 380,000 / 0 each | `main rear` |
| `AEGS_Gladius_Thruster_` | `Main` | 2 | Main | 2,324,002 / 2,123,176 | `main rear` |
| Gladius | `Retro` | 2 | Retro | 96,000 / 499,785.3125 | Left +X, right −X, both tagged retro |
| Gladius | `Mav_Joint_01` | 4 | Maneuver | 1,000,000 / 1,399,399 | Left +X, right −X, with −Z on top ports |
| Gladius | `Mav_Joint_02` | 4 | Maneuver | 1,625,000 / 1,334,427 | Left +X, right −X, with top −Z or bottom +Z |

The Golem’s `Front_VTOL` illustrates why both joins matter. Its item group is `Maneuver` and its port is tagged `retro` [verified]. The Gladius provides a second reason to keep it as the third ship. All four of its thruster item types have populated, differing capacity profiles [verified]. The data inspected does not establish the active profile selector. The existing `thrusters.rs` follows `Thrust` and `AfterBurn` effect tags for preview, while `seat_controls.rs` follows controller priority groups for seat authority. Neither supplies the physical thrust axis. [Thruster preview](../../crates/scviewer-core/src/thrusters.rs) · [Seat routing](../../vendor/StarBreaker/crates/starbreaker-3d/src/pipeline/seat_controls.rs) · [Vehicle XML resolution](../../vendor/StarBreaker/crates/starbreaker-3d/src/pipeline/vehicle.rs)

### Atmosphere and aerodynamics

The hull’s `C[AtmosphericFlightDataParams]` contains only its type in these records [verified]. The aerodynamic parameters are on the fitted controller.

| Field under `F.C[IFCSParams]` | Unit | C2 [verified] | Golem [verified] | Gladius [verified] |
|---|---|---:|---:|---:|
| `atmosphericFlightParams.aerodynamicsParams.baseDragCoefficient` | coefficient [inferred] | 1.2 | 1.2 | 1.2 |
| `atmosphericFlightParams.aerodynamicsParams.baseLiftCoefficient` | coefficient [inferred] | 8 | 8 | 8 |
| `atmosphericFlightParams.aerodynamicsParams.controlSurfaceMinLinSpeed` | m/s [inferred] | 30 | 30 | 30 |
| `dragMultiplier`, `liftMultiplier` | multipliers [inferred] | 5, 7 | 5, 7 | 5, 7 |
| `aeroSurfaces[]` count | entries | 8 | 8 | 8 |
| `aeroSurfaces[name=HorizontalFuselage].size` | m × m [inferred] | 27 × 55 | 4.5 × 16 | 6 × 13.8 |
| Same surface, `criticalAngle`, `fullyStalledAngle` | degrees [inferred] | 16, 20 | 16, 20 | 16, 20 |

Surface size distinguishes the airframes even where the base coefficients agree. The surface records also carry `orientation`, `offset`, `peakLift` and `transformParentPartName` [verified, F]. A descent model needs the surface transforms and a density-versus-altitude rule as well as these coefficients [inferred].

## 2. Quantum travel

### Drive profiles, spool and cooldown

These are the stock drives reached through the actual hull loadouts. Paths are under `Q.C[SCItemQuantumDriveParams]`. The `params` and `splineJumpParams` objects carry separate profiles [verified].

| Field | Unit | C2 · Kama [verified] | Golem · Goliath [verified] | Gladius · Beacon [verified] |
|---|---|---:|---:|---:|
| `params.driveSpeed` | m/s [inferred] | 532,468,704 | 219,200,000 | 161,410,896 |
| `params.engageSpeed` | m/s [inferred] | 190,000,000 | 1,500 | 1,500 |
| `params.stageOneAccelRate` | m/s² [inferred] | 4,259,250 | 10,246,910 | 9,393,000 |
| `params.stageTwoAccelRate` | m/s² [inferred] | 5,427,125 | 24,495,000 | 22,045,500 |
| `params.spoolUpTime` | s [inferred] | 9.3 | 5.3 | 4.4 |
| `params.cooldownTime` | s [inferred] | 24 | 14.4 | 11.9 |
| `params.calibrationDelayInSeconds` | s [stated in field name] | 1.5 | 1.5 | 1.5 |
| `splineJumpParams.driveSpeed`, `.engageSpeed` | m/s [inferred] | 400,000; 1,500 | 500,000; 1,500 | 500,000; 1,500 |
| `splineJumpParams.stageOneAccelRate`, `.stageTwoAccelRate` | m/s² [inferred] | 250; 50,000 | 250; 50,000 | 250; 50,000 |
| `splineJumpParams.spoolUpTime`, `.cooldownTime` | s [inferred] | 7, 22 | 4, 10 | 4, 10 |

The Kama’s unusually high `params.engageSpeed` is present in the record [verified]. Substituting the smaller drives’ value would lose a real difference. The records give two acceleration rates and a cruise speed. The phase transition, braking law, short-jump peak speed and choice of spline profile remain unverified. `distance / driveSpeed` describes a cruise segment only [inferred]. [Upstream DataCore query example](../../vendor/StarBreaker/crates/starbreaker-datacore/examples/query_showcase.rs)

### Fuel and range

| Query and field | Unit | C2 [verified] | Golem [verified] | Gladius [verified] |
|---|---|---:|---:|---:|
| `T.C[ResourceContainer].capacity.standardCargoUnits` | SCU [stated by `SStandardCargoUnit`] | 20.9 | 1.0 | 0.6 |
| `Q.C[SCItemQuantumDriveParams].quantumFuelRequirement` | raw coefficient, denominator unresolved | 0.03864 | 0.00580 | 0.01862 |
| `…params.travellingState.deltas[consumption.resource=QuantumFuel].consumption.resourceAmountPerSecond.microResourceUnits` | micro resource units/s [stated in structure] | 36 | 5 | 5 |
| `…jumpRange` | raw range, metres [inferred if interpreted as distance] | 3.40282306×10³⁸ | 3.40282306×10³⁸ | 3.40282306×10³⁸ |
| `…disconnectRange` | m [inferred] | 69,893 | 20,646 | 21,656 |

The quantum-fuel delta has `dynamicAmountOverride.__type = ItemResourceDynamicAmountQuantumTravelFuel` [verified, Q]. The common near-float-maximum `jumpRange` looks like an effectively uncapped record value [inferred]. A tank-limited range in kilometres cannot be justified from these fields alone. The missing link is the runtime conversion between tank content, dynamic consumption and distance. `disconnectRange` is a separately named drive field.

### Destinations and markers

`StarMapObject` supplies the navigational identity, `parent`, `navIcon`, and `quantumTravelData`. The placed object container refers back to it through `Child/@starMapRecord` [verified]. This distinction matters at HUR-L1. The station’s **map parent is the star**, while its **placement parent is the L1 container** [verified].

All radii and offsets below are raw distances in metres [inferred]. Columns abbreviate `quantumTravelData.adoptionRadius`, `.arrivalRadius`, `.obstructionRadius`, and `.arrivalPointDetectionOffset` respectively.

| Exact query | `navIcon` and map parent [verified] | Adoption / arrival / obstruction / detection offset [verified] |
|---|---|---:|
| `N3R StarMapObject.Stanton1` | Planet, `StarMapObject.StantonStar` | 128,354,896 / 1,050,000 / 1,008,900 / 10,000 |
| `N3R StarMapObject.RR_HUR_L1` | Station, `StarMapObject.StantonStar` | 25,000 / 24,000 / 8,000 / 10,000 |
| `N3R StarMapObject.RR_HUR_LEO` | Station, `StarMapObject.Stanton1` | 25,000 / 24,000 / 8,000 / 10,000 |
| `N3R StarMapObject.Stanton1_Lorville` | LandingZone, `StarMapObject.Stanton1` | 0 / 20,000 / 0 / 10,000 |
| `N3R StarMapObject.Stanton1_HurdynMining_HDMSEdmond` | Outpost, `StarMapObject.Stanton1` | 0 / 20,000 / 0 / 10,000 |

`N3R 34ff378f-faee-47bb-b5fe-f505e665c5ca` resolves the star; `N3R 551af60b-7727-4936-acc7-763d25d7a1de` resolves Hurston [verified]. The display-name keys can be reproduced with:

```powershell
N3X Data/Localization/english/global.ini |
    Select-String '^(RR_HUR_L1|Stanton1|Stanton1_Transfer|Stanton1_Lorville|Stanton1_HurDynMining_001)='
```

## 3. Frames, station and body

### Placement tree and distance

The placement source is `ObjectContainer/ChildObjectContainers/Child`, recursively, using `@name`, `@entityName`, `@pos`, `@rot` and `@starMapRecord` [verified]. The following coordinates are relative to the stated parent. Positions are metres [inferred]; rotations are dimensionless quaternions. **M1–M3** are the exact member queries in Appendix B.

| Source and placed child | Placement parent | `@pos` [verified] | `@rot` [verified] |
|---|---|---|---|
| M1 `OOC_Stanton` | `stantonsystem` | (0,0,0) | (1,0,0,0) |
| M1 `OOC_Stanton_1_Hurston` | `OOC_Stanton` | (12,850,457,093, 0, 0) | (1,0,0,0) |
| M1 `OOC_Stanton1_L1` | `OOC_Stanton` | (11,565,411,328, 0, 0) | (1,0,0,0) |
| M2 `LOC_RR_S1_L1`, Green Glade | `stanton1_l1` | (−3,998,772.246343, −262,923.203070, −484,614.272233) | (0.96340883, 0.12298997, −0.15411597, −0.18156298) |
| M3 `ObjectContainer_RestStop`, Everus Harbor | `stanton1` | (−507,742.3125, −903,464.4375, 496,489.0625) | (0.75512326, 0.49328518, 0.14453104, 0.40690213) |
| M3 `ObjectContainer_Lorville_City` | `stanton1` | (−328,989.165269, −752,434.615701, 572,120.273853) | (0.63022727, 0.17366207, −0.43397915, 0.61993325) |

| Candidate | Distance and trade-off [inferred from M1–M3 and terrain radius] |
|---|---|
| **Green Glade → Hurston → Lorville** | **1,289,044.655 km** station pivot to body centre. Compose the actual station offset with the L1 position before subtracting Hurston’s position. This route exercises a system-frame quantum segment, a body-relative arrival, atmosphere and a named landing area. Full rated cruise on this particular leg still depends on the drive profile. |
| **Everus Harbor → Hurston → Lorville** | **1,149.153 km** station pivot to body centre, **149.153 km** above the reference sphere and **245.932 km** straight-line pivot to Lorville. A shorter descent and landing test. Both endpoints are already in Hurston’s placement frame, so this route exercises less of the inter-frame quantum path. |
| **HDMS-Edmond as a surface endpoint** | An authored outpost marker offers a smaller destination than Lorville. Its marker query establishes arrival geometry. Lorville has stronger evidence for a first multi-ship test because its named, sized hangars can also be traced. |

### Hurston’s physical frame and atmosphere

The physical planet payload is `Data/ObjectContainers/PU/system/stanton/stanton1.socpak` → **`stanton1.ale`**, a JSON payload in a `CrCh` member. The atmosphere references come from **`stanton1/pivot.entxml`**. The joins matter: the pivot’s atmosphere behaviour GUID resolves to `AtmosphereBehavior.Pyro1` even though its state and composition both resolve to Stanton1 records [verified].

| Source and exact field | Value [verified] | Unit or use |
|---|---:|---|
| M4 `stanton1.ale`, `data.General.tSphere.fPlanetTerrainRadius` | 1,000,000 | m [inferred], reference terrain sphere |
| M4 `data.General.tSphere.physProperties.fGravity` | −9.81000042 | m/s² [inferred], signed authored gravity |
| M4 `…physProperties.fGravityDecayAltitude` | 10,000 | m [inferred], decay-law parameter |
| M4 `…physProperties.fInteriorGridRadius` | 2,000,000 | m [inferred], grid extent |
| M4 `data.General.fRotationSpeed` | 2.48000002 | Unit and conversion to a rotation period unresolved here → resolved by WP-F3 §5.1: hours per revolution, sourced (register §4, "Hurston rotation") |
| M4 `data.atmoParams.General.AtmoHeight` | 80.0 | Raw atmosphere rendering parameter; physical unit unresolved here → resolved by WP-F5 §4.3: kilometres, world schema 2's `atmosphere_height` (register §4, "World schema 2") |
| M4 pivot `PropertiesDataCore/EntityComponentAtmosphereContainer/state/@stateTemplate` → `N3R AtmosphereStateTemplate.Stanton1`, `state.pressure`, `.temperature`, `.humidity` | 0.9, 323.15, 0.6 | Pressure scale unresolved here → resolved by WP-F3 §5.2 and WP-F5 §4.2: atmospheres, sourced (register §4, "Atmospheric pressure unit"); K and humidity fraction [inferred] |
| M4 pivot `…/atmosphericComposition/@compositionRecord` → `N3R AtmosphericCompositionTemplate.Stanton1`, `composition.gases[].parts` | Nitrogen 78; oxygen 21 | Relative parts [stated by field name]. Gas references resolve with `N3R e6ed8719-3700-457e-b048-e6f5c9ded73a` and `N3R 09fa66b7-6a70-4613-af0b-70b9e338ac10` |
| M4 pivot `…/EntityComponentAtmosphereContainer/@behavior` → `N3R b490afe9-5982-4919-9c51-8090fe7dc8a2`, `enableAtmosphericHeating` | `true` | Boolean, referenced behaviour |
| `N3R StarMapObject.Stanton1`, `size` | 1,000,000 | Map size, m [inferred from its numerical agreement with the terrain radius; the record states no unit] |

Hurston has a surface and an atmosphere [verified]. The binding to a physical gravity value is stronger than an estimate from marker size. A surface height at the touchdown point, the density profile and the spin conversion were still missing here for a deterministic descent [inferred] → the last two resolved by WP-F5 §4.2 and WP-F3 §5.1.

### Station, pads and hangars

Green Glade’s exterior is `Data/objectcontainers/pu/loc/mod/stanton/station/ser/reststop_ext/rs_ext_hur-l1.socpak` [verified, M2]. Use the placed `LandingArea` entities and join their metadata by `EntityCryGUID` ↔ `CryGUID`. StarBreaker’s current visual SOC reader explicitly skips `LandingArea` and `PlanetAreaEntity` [verified in source]. The archive retains the entities and their dimensions. [SOC reader](../../vendor/StarBreaker/crates/starbreaker-3d/src/socpak.rs)

| Source and field | Value [verified] | Interpretation |
|---|---|---|
| `N3R StarMapObject.RR_HUR_L1` → `size`; M5 exterior manifest `ObjectContainer/@radius` | 1,200; 35,000 | m [inferred]. These describe the map object and container respectively. Use placed geometry for collision. |
| M2 `stanton1_l1.xml`, `PhysicsGrid/@inheritGravity`, `@gravity`, `@cellSize` | 1, (0,0,0), 32 | Inheritance flag, grid gravity in m/s² [inferred], engine physics-cell edge in m [inferred]. The exterior’s absolute acceleration was unresolved here → resolved by WP-F5 §3.1: zero (register §4, "Gravity, the grid rule"). |
| M6 station large-hangar instance, `PhysicsGrid/@inheritGravity`, `@gravity`, `@cellSize` | 0, (0,0,−9.8100004), 8 | Local artificial gravity in m/s² [inferred] and physics-cell edge in m [inferred]. |
| M5 `rs_ext_hur-l1/metadata/landingarea.xml`, `LandingArea/Entity` | Two small pads with `shipDockingClass=3`; two medium with `shipDockingClass=4` | Counts and class IDs. The four have `enabled=1`, `allowSpaceships=1`, `AIOnly=0`, `AutoRegister=0`. |
| M5 exterior SOC, `Entity[EntityClass=LandingArea]/PropertiesDataCore/LandingArea/dimensions` | Small (48,48,24); medium (58,88,32) | m [inferred], authored landing volumes |
| M5 example medium pad, `EntityCryGUID=46d590e9-f0bf-7437-7d9d-5db8525235b6`, `@Pos`, `@Rotate` | (1,106.442174, 20.443935, −35.999999); (−0.087156564,0,0,0.9961946) | Station-relative m [inferred] and quaternion. The same GUID identifies the docking-class entry. |
| M5 gateway metadata `Entity/@GatewaySize`, `@instanceClassGuid`; resolve with `N3R 2b2d7a03-058f-4c75-b330-0e56a04d708a`, `N3R 7afc9116-980f-436c-873f-3bda732f57ab`, `N3R 9eee0c31-10c5-48bc-a801-92e5b2ee876c` | 2 → `Hangar_SmallFront_RestStop`; 4 → `Hangar_MediumFront_RestStop`; 5 → `Hangar_LargeFront_RestStop` | Gateway size ID and actual `EntityClassDefinition` |
| `N3E Hangar_LargeFront_RestStop`, `C[InstancedInteriorComponentParams].spawnTransform.Position`; M6 base SOC `LandingArea_ShipElevator_HangarLargeFront/…/dimensions` | (5.9,−208.17,4.51); (72,128,48) | m [inferred]. The instance spawn transform and elevator landing volume serve different purposes. |
| `N3E Hangar_XLTop_Lorville`, `C[InstancedInteriorComponentParams].sizeId`; M6 base SOC `LandingArea_ShipElevator_HangarXLTop/…/dimensions` | 6; (160,272,64) | Size ID and m [inferred]. `& $sc --no-cache catalog` also lists Lorville small, medium, large and XL top hangars. |
| `N3E LandingArea`, `C[LandingAreaComponentParams].dimensions`, `.approachDistance`, `.touchdownHoverAltitude` | (50,50,50), 500, 8 | m [inferred]. These are class defaults. The station instances above override dimensions. |

**Flight selection [inferred].** Start the Golem on a station pad or in a small hangar. Its bounding box and the Gladius’s fit within the small pad’s listed dimensions. For the C2, use the large station hangar and Lorville XL. Its 94 m bounding-box axis exceeds the medium exterior pad’s 88 m long axis. The large hangar has plausible clearance with the ship oriented lengthwise; approach, door, gear and elevator clearance still need a swept-geometry test. The C2 and Golem already have prepared project scenarios. The Gladius adds the largest forward-boost limit and fastest authored angular limits of the three [inferred, comparing the verified H/F values above].

The station exterior is a space approach [inferred]. Its map record has `overrideRotationSpeed=false` [verified]. Its authored orientation is given in M2. I found room metadata, but no measured exterior pressure, room pressure or independent station spin rate in the inspected station records and members. A value for any of those would need a further source.

## 4. Missing or unclear fields and their effect on the slice

| Open question | Evidence and consequence |
|---|---|
| What gives the loaded centre of mass and full inertia tensor? | H and V expose a root mass and a physics-grid proxy. Neither supplied a numerical ship tensor or centre of mass [verified within those queries]. Resolve collision mass properties and moving loadout contributions before claiming physical torque response [inferred]. |
| Which controller and thrust profiles are active? | `maxAngularVelocity` and `speedProfile.angularVelocity` differ. `afterburner` and `afterburnerNew` coexist. Gladius has two populated thrust capacities [verified, F and Appendix A]. Identify the mode selector, resolve mount and gimbal transforms, and compare a measured turn and boost run before implementing the active envelope [inferred]. |
| How does a quantum leg accelerate, stop and consume fuel? | Q supplies spool, cooldown, separate normal/spline rates and a dynamic fuel override [verified]. Stage transitions, braking and restrictions on short legs remained open here → resolved by WP-F6 §2.2, §6.1, §6.4 and §6.6 (register §4: "Travel law and the plan on ticks", "Route geometry", "Abort"); a destination beyond `jumpRange` is refused ("Range refused, not capped"). Fuel conversion, and with it the range a tank allows, is still open (no quantum fuel in Phase 1, `docs/04-persistent-universe.md` §8). Bots need those rules to predict arrival and reserve fuel [inferred]. |
| How does the body frame evolve? | M4 supplies `fRotationSpeed`, signed gravity and decay altitude [verified]. Spin units, epoch, spin axis relative to the placement quaternion, and gravity falloff equation remained open here → resolved by WP-F3 §5.1 and WP-F5 §2.1–§2.2, §3.2 (register §4: "Hurston rotation", "Spin epoch", "Spin axis", "Body gravity law"). M1–M3 support the authored placement distances without those assumptions [inferred]. |
| Where does atmospheric flight begin, and where is the ground? | Physical atmosphere state, terrain radius, rendering height and ship aerodynamic surfaces are separate authored data [verified]. Terrain at the approach → sampled by WP-N7 (`planet-data.md`); density versus altitude → resolved by WP-F5 §4.2 (register §4: "Pressure profile and density"). A spherical radius alone cannot place landing gear on Lorville terrain [inferred]. |
| What must a headless bot receive? | Map arrivals, container poses, gateway links, actual pad bounds and hangar transforms all exist [verified]. The simulation pack should carry the frame chain, swept approach corridor, collision and terrain sample, plus a stable pad identity and occupancy grant. The map marker can guide arrival; touchdown and relog require a pad-relative or surface-relative pose [inferred]. |

## 5. Orrery assumptions register review

The proposed dispositions below are **inputs to the owner’s Phase 0 exit review**. The project register and Orrery source verify the provisional values; the game records supply the scales against which to test them. [Assumptions register and bot requirements](../04-persistent-universe.md) · [Orrery quantization](https://github.com/baadc0de/orrery/blob/afc8eef/crates/orrery_core/src/quantize.rs) · [Orrery interest coordinates](https://github.com/baadc0de/orrery/blob/afc8eef/crates/orrery_protocol/src/cell.rs)

### Time to cross a 128 m cell

For an axis-aligned full cell width at constant speed, `t = 128 m / v`. Boost uses `F.boostSpeedForward`. Quantum uses `Q.params.driveSpeed`. These are cruise stress cases. Starting near a boundary can produce a crossing arbitrarily sooner.

| Ship | SCM [inferred] | Forward boost [inferred] | `maxSpeed` [inferred] | Normal quantum cruise [inferred] |
|---|---:|---:|---:|---:|
| C2 | 0.800 s | 0.400 s | 0.135 s | **0.240 µs** |
| Golem | 0.631 s | 0.457 s | 0.127 s | **0.584 µs** |
| Gladius | 0.566 s | 0.246 s | 0.107 s | **0.793 µs** |

Reproduce the arithmetic directly from the controller and drive records:

```powershell
$ships = @(
    @('Controller_Flight_CRUS_Starlifter','QDRV_JUST_S03_Kama_SCItem'),
    @('Controller_Flight_DRAK_Golem','QDRV_JUST_S01_Goliath_SCItem'),
    @('Controller_Flight_AEGS_Gladius','QDRV_WETK_S01_Beacon_SCItem')
)
foreach ($pair in $ships) {
    $f = (N3E $pair[0] | Out-String | ConvertFrom-Json).Components |
        Where-Object { $null -ne $_.scmSpeed }
    $q = (N3E $pair[1] | Out-String | ConvertFrom-Json).Components |
        Where-Object { $null -ne $_.quantumFuelRequirement }
    [pscustomobject]@{
        Controller=$pair[0]; SCM_s=128/$f.scmSpeed; Boost_s=128/$f.boostSpeedForward
        Max_s=128/$f.maxSpeed; Quantum_us=128e6/$q.params.driveSpeed
        QuantumMetresPerTick=$q.params.driveSpeed/60
        QuantumCellsPerSend=$q.params.driveSpeed/20/128
    }
}
```

| Provisional Orrery value [verified in register] | Disposition and evidence |
|---|---|
| **1 mm position, signed 64-bit per axis** | **Retain provisionally [inferred].** Hurston’s authored system X becomes 12,850,457,093,000 mm [inferred, M1], comfortably representable. Keep frame ID and local pose through docking, touchdown and relog. Test the gear/contact residual and seat alignment; record precision alone cannot establish the contact tolerance. |
| **1 mm/s velocity** | **Retain the quantum and the 64-bit representation provisionally [inferred].** The Kama requires 532,468,704,000 mm/s on an aligned axis [inferred, Q]. A signed 32-bit mm/s representation cannot cover that. At 60 Hz, motion below about 30 mm/s advances less than half a position quantum per tick [inferred]. Repeatedly rounding independent position increments could stall a docking creep. Test residual accumulation and slow reversals. |
| **60 Hz tick** | **Retain for local flight and contact trials [inferred].** At forward boost the C2 advances 5.33 m/tick and the Gladius 8.67 m/tick. At `maxSpeed` the Gladius advances 19.88 m/tick [inferred, F]. Use swept collision for fast approach. At quantum cruise the C2 advances 8,874 km/tick [inferred, Q]. Represent quantum progress along a route and evaluate arrival-boundary crossings explicitly. |
| **20 Hz sends** | **Retain as a nearby active-flight test rate [inferred].** At forward boost the three ships travel 16, 14 and 26 m per send respectively [inferred, F]. Test prediction error at turns, braking and gear contact. Parked ships can publish on state change with a heartbeat. Quantum can publish departure, route/profile, progress corrections and arrival. Uplink and correction error still require the §7 bot test. |
| **128 m interest cells** | **Replace the single global edge at exit review [inferred].** The C2’s authored 94 m box axis is already a substantial fraction of one cell. At cruise the three quantum drives traverse about **207,996, 85,625 and 63,051 cells per 20 Hz send** respectively [inferred, H/Q]. Visiting each intermediate cell would turn an uneventful route into continuous membership work. |

**Cell alternatives to measure [inferred].**

| Frame or speed band | Trial policy and reason |
|---|---|
| Ship interior, hangar, pad, parked traffic | Keep a **128 m** baseline with room, portal or landing-area membership. Subscribe by swept bounds so a hull can occupy adjacent cells. The authored hangar physics grid has `cellSize=8` [verified, M6], an 8 m edge if the unit is metres [inferred]; that field sizes a different system. |
| Atmospheric approach and SCM/boost traffic | Trial **512 m and 1,024 m** edges, retaining finer local interest at the pad. At Gladius forward boost these give **0.985 s and 1.97 s** per edge [inferred]. Measure fan-out and missed contacts in dense station traffic. |
| Open local space at `maxSpeed` | Trial **2–4 km** edges with a forward swept subscription. At 1,193 m/s these last **1.68–3.35 s** [inferred]. Keep contact distance and replication priority independent of edge size. |
| Quantum | Use **route/segment identity plus departure and arrival volumes**. For a spatial comparison, even a **one-second** cruise edge would need **161,411–532,469 km** across these drives [inferred]. Endpoint subscriptions and explicit phase transitions are the better first experiment. |

## Appendix A · Exact per-port reproduction

This joins authored XML ports to the fitted loadout. It catches the Golem’s `hardpoint_vtol_front_*` entries, whose names alone do not identify the item group. The JSON key rename preserves DataCore’s `__type` discriminator in Windows PowerShell.

```powershell
function As-N3Record($lines) {
    (($lines -join "`n") -replace '"__type"\s*:', '"dcType":') | ConvertFrom-Json
}
function Show-N3Thrusters($ship) {
    $hull = As-N3Record (N3E $ship)
    $vehicle = $hull.Components | Where-Object dcType -eq VehicleComponentParams
    [xml]$xml = (N3X ("Data/" + $vehicle.vehicleDefinition)) -join "`n"
    $loadout = $hull.Components | Where-Object dcType -eq SEntityComponentDefaultLoadoutParams
    $items = @{}
    foreach ($e in $loadout.loadout.entries) { $items[$e.itemPortName] = $e }
    $seen = @{}
    foreach ($p in $xml.SelectNodes('//Part[ItemPort/Types/Type[contains(@type,"Thruster")]]')) {
        $e = $items[$p.GetAttribute('name')]
        if (!$e) { continue }
        $id = if ($e.entityClassName) {
            "EntityClassDefinition." + $e.entityClassName
        } else {
            $e.entityClassReference
        }
        if (!$seen.ContainsKey($id)) { $seen[$id] = As-N3Record (N3R $id) }
        $item = $seen[$id]
        $t = $item.Components | Where-Object dcType -eq SCItemThrusterParams
        if ($t) {
            [pscustomobject]@{
                Port=$e.itemPortName; Item=$item.__record_name; Group=$t.thrusterType
                Force=$t.thrustCapacity; ForceNew=$t.thrustCapacityNew; Flags=$p.ItemPort.flags
            }
        }
    }
}
Show-N3Thrusters CRUS_Starlifter_C2 | ConvertTo-Json
Show-N3Thrusters DRAK_Golem | ConvertTo-Json
Show-N3Thrusters AEGS_Gladius | ConvertTo-Json
```

## Appendix B · Exact nested-member reproduction

WP-N7 added `scviewer p4k-member <container> <member>` for these reads. Its Hurston examples cover manifest XML, the CryXmlB pivot, the ALE JSON and the landing-area SOC. [Native CLI reproduction](planet-data.md#reproduce-from-the-worktree)

The helper uses the existing `target/release/scbridge.dll` `sc_p4k_read` entry point, with null archive and cache paths. Python runs isolated with bytecode writes disabled. The XML decoding follows the vendored CryXmlB header, node and attribute layout. The `.soc` calls below select the embedded CryXmlB entity list of the cited members. [SCBridge archive API](../../crates/scbridge-ffi/src/lib.rs) · [CryXmlB layout](../../vendor/StarBreaker/crates/starbreaker-cryxml/src/types.rs)

```powershell
$n3py = "$env:USERPROFILE\UnrealEngine-6-src\Engine\Binaries\ThirdParty\Python3\3.13\Win64\python.exe"
$n3reader = @'
import ctypes as C
import io, json, pathlib, struct, sys, zipfile
import xml.etree.ElementTree as ET

class Blob(C.Structure):
    _fields_ = [("data", C.c_void_p), ("size", C.c_size_t)]

pak, name, selector = sys.argv[1:]
dll = C.CDLL(str(pathlib.Path("target/release/scbridge.dll").resolve()))
handle, blob = C.c_void_p(), Blob()
assert dll.sc_open(None, None, C.byref(handle)) == 0
try:
    assert dll.sc_p4k_read(handle, pak.encode(), C.byref(blob)) == 0, pak
    raw = C.string_at(blob.data, blob.size)
finally:
    dll.sc_free_blob(C.byref(blob))
    dll.sc_close(handle)

with zipfile.ZipFile(io.BytesIO(raw)) as z:
    info = z.getinfo(name)
    try:
        b = z.read(info)
    except zipfile.BadZipFile:
        # Some members use different separators in the central and local headers.
        info.orig_filename = name.replace("/", chr(92))
        b = z.read(info)

if name.endswith(".ale"):
    d = json.loads(b[b.index(b"{"):])["data"]
    print(d["General"]["tSphere"], d["General"]["fRotationSpeed"], d["atmoParams"]["General"])
    sys.exit()

if name.endswith(".soc"):
    b = b[b.index(b"CryXmlB\0"):]
if b.startswith(b"CryXmlB\0"):
    _, nodes_at, count, attrs_at, _, _, _, strings_at, _ = struct.unpack_from("<9I", b, 8)
    def string(offset):
        start = strings_at + offset
        return b[start:b.index(b"\0", start)].decode("utf-8")
    nodes = []
    for i in range(count):
        tag, _, nattrs, _, parent, first, _, _ = struct.unpack_from("<IIHHiiii", b, nodes_at + 28*i)
        attrs = {}
        for j in range(first, first + nattrs):
            k, v = struct.unpack_from("<II", b, attrs_at + 8*j)
            attrs[string(k)] = string(v)
        e = ET.Element(string(tag), attrs)
        nodes.append(e)
        if parent >= 0:
            nodes[parent].append(e)
    root = nodes[0]
else:
    root = ET.fromstring(b)

for e in root.findall(selector):
    print(e.tag, e.attrib)
    for child in e.findall("./PropertiesDataCore/LandingArea/dimensions"):
        print(child.tag, child.attrib)
'@
function N3M($pak,$member,$selector) {
    $n3reader | & $n3py -I -B - $pak $member $selector
}

$sys = 'Data/ObjectContainers/PU/system/stanton'
$ext = 'Data/objectcontainers/pu/loc/mod/stanton/station/ser/reststop_ext'
$hang = 'Data/objectcontainers/pu/loc/mod/common/hangar/util_a'

# M1 — explicit star → body and star → L1 placement
'OOC_Stanton','OOC_Stanton_1_Hurston','OOC_Stanton1_L1' | ForEach-Object {
    N3M "$sys/stantonsystem.socpak" 'stantonsystem.xml' ".//Child[@entityName='$_']"
}

# M2 — actual Green Glade offset and L1 grid
$l1 = "$sys/lagrangepoints/stanton1_l1.socpak"
N3M $l1 'stanton1_l1.xml' ".//Child[@entityName='LOC_RR_S1_L1']"
N3M $l1 'stanton1_l1.xml' './PhysicsGrid'

# M3 — Everus Harbor and Lorville in the body frame
'ObjectContainer_RestStop','ObjectContainer_Lorville_City' | ForEach-Object {
    N3M "$sys/stanton1.socpak" 'stanton1.xml' ".//Child[@entityName='$_']"
}

# M4 — terrain physics, rotation, atmosphere height and actual atmosphere references
N3M "$sys/stanton1.socpak" 'stanton1.ale' '.'
'.//EntityComponentAtmosphereContainer','.//EntityComponentAtmosphereContainer/state',
'.//atmosphericComposition' | ForEach-Object {
    N3M "$sys/stanton1.socpak" 'stanton1/pivot.entxml' $_
}

# M5 — station bound, placed pad poses and volumes, pad permissions, hangar gateways
$station = "$ext/rs_ext_hur-l1.socpak"
N3M $station 'rs_ext_hur-l1.xml' '.'
N3M $station 'rs_ext_hur-l1.soc' ".//Entity[@EntityClass='LandingArea']"
N3M $station 'rs_ext_hur-l1/metadata/landingarea.xml' './Entity'
N3M $station 'rs_ext_hur-l1/metadata/entitycomponentinstancedinteriorgateway.xml' './Entity'
N3M $station 'rs_ext_hur-l1/metadata/entitycomponentroom.xml' './Entity'

# M6 — station large-hangar and Lorville XL instance → base → actual landing area
N3M "$hang/hangar_lrgfrnt_001_rest_occu.socpak" 'hangar_lrgfrnt_001_rest_occu.xml' './PhysicsGrid'
N3M "$hang/hangar_lrgfrnt_001_rest_occu.socpak" 'hangar_lrgfrnt_001_rest_occu.xml' ".//Child[@external='1']"
N3M "$hang/hangar_lrgfrnt_001.socpak" 'hangar_lrgfrnt_001.soc' ".//Entity[@EntityClass='LandingArea']"
N3M "$hang/hangar_xltop_001_lorville.socpak" 'hangar_xltop_001_lorville.xml' ".//Child[@external='1']"
N3M "$hang/hangar_xltop_001.socpak" 'hangar_xltop_001.soc' ".//Entity[@EntityClass='LandingArea']"
```
