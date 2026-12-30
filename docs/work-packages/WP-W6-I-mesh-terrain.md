# WP-W6 I — Mesh Terrain trial

Keep the native tiles. The part that makes the terrain exists in the editor only, and planet tiles must be made while the
game runs. Apart from that, on the pinned UE 6 fork the trial stopped at **c, weight fidelity**.
The branch authors 16 bases of 128 m, one Boolean rock overhang, and the same 512 m square beside it as 64 native 64 m tiles.
Both use the prepared ground material inputs. Mesh Partition feeds four texture channels into a copy of the ground graph.

- **a passed.** The offline compiler required World Partition. The trial map disabled streaming.
  The compiler saved six sections across three variants after disabling asset registry refresh on load for that process.
  Fresh unattended PIE drew the saved sections with on-demand section builds disabled and synchronous static-mesh compilation.
  The stock compiler and PIE both hit a static-mesh bulk-data assertion before their respective launch settings were applied.
- **b passed.** 10,000 rays through saved Nanite LOD0 source geometry, outside the rock, had zero misses.
  The maximum difference from the bake's triangles was 0.000195 cm.
- **c failed.** At 64 points on the high-end sections, mip 0 missed the 1/255 tolerance at 61 points.
  Worst error was 165.46/255 at the definition's 100 cm texel setting and 161.04/255 after rebuilding at 25 cm.
  Both launches bound 64 by 64 arrays with four slices. The finer setting left the observed mip dimensions unchanged.
  The trial ended before d–g.

The six PIE pictures show the original build at ground level, 60 m and 300 m. The soil's colour texture was missing in the
trial's copy: the white ground and its lines on both sides come from that. The uncooked `-game`
picture launch hit a World Partition component-class assertion. The `valley_min` editor fixture passed with one base and four native tiles.

**Run time [code].** `FMeshBuilder` and the modifier compiler live in MeshPartitionEditor.
`ACompiledSection` loads built resources at run time, so the public pipeline cannot generate planet tiles in a packaged session at 300 m/s.

**Round ground [code].** Mesh providers accept double-precision geometry and transformed bases, so authored meshes may curve.
The heightmap importer is XY with Z up and channel plane projection has configurable normals.
Planet-scale precision and radial streaming across independent tile frames remain unverified.

**Collision [code].** `FCollisionTransformer` derives and simplifies the collision mesh on workers during section compilation.
It installs a collision component and builds the Chaos body synchronously for saved sections. The trial stopped before trace and pawn checks.

**Geometry [seen and code].** The saved Boolean union produced a visible overhang.
The editor can also subtract or trim terrain, which gives authored caves and cuts a shared mesh and collision pipeline.

**Revisit [judgment].** Require an unattended compiler that reopens reliably and meets the height and weight marks.
For planets, require a packaged section-generation API with patch-local frames and demonstrated throughput at 300 m/s.
