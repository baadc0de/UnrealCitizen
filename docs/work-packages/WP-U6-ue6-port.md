# WP-U6 — The engine fork on ue6-main (Unreal Engine 6.0, unreleased)

Branch `wp/U6-ue6-port` (this repository) and `scviewer/6.x` (engine, `%USERPROFILE%\UnrealEngine-6-src`). Plan
decision D24, which supersedes D17's engine version. Started 2026-12-24.

Owner request (2026-12-24): clean up the stale checkouts and the UE 5.x source build; analyse the new licensing of
Unreal Engine forks; if forks of UE 6.x may be hosted on GitHub like 5.9's, port the repository to it ("I would
prefer to jump on 6.x if possible"), as a private repository if they may not be published yet; keep the fork in
constant sync with upstream; expect that Scene Graph and Verse improve or replace some of what the project does or
would do on 5.x.

## 1. Licence

A reading of the agreement's text, not legal advice. Source: the Unreal Engine End User License Agreement "Last
updated: December 10, 2026", the `LICENSE.txt` / `LICENSE.md` at the root of Epic's branches `5.9`, `release`,
`ue5-main` and `ue6-main` (one file, the same on all four; Epic's change log calls it update 23). Section numbers are
that text's.

### 1.1 What changed

- **Epic publishes the source.** `github.com/UnrealEngine/UnrealEngine` is a public repository (created 2026-11-24)
  with the branches `5.9`, `dev-5.9`, `release`, `ue5-main` and `ue6-main`; `ue6-main` reports version 6.0.0. Epic's
  documentation: "Beginning with Unreal Engine 5.9, the Unreal Engine source code repository on GitHub is fully public.
  You do not need to link your Epic Games and GitHub accounts to access it." The account-linked private repository
  `EpicGames/UnrealEngine` stays for versions before 5.9 under the previous terms; today both receive the same commits.
- **Source may be distributed to anyone, modified or not** (section 3). "Distribute" is wide (section 2): to "provide or
  otherwise make a copy of the Licensed Technology or Product available publicly or to any other person or entity", or to
  make "its functionality available on a network". The conditions: a copy of the agreement goes with the source; recipients are told
  they are licensed only under it; nothing is added or restricted (sections 3 and 6: the engine cannot be put under
  MIT, GPL or any other terms).
- **UE 6.x is under the same agreement as 5.9.** `ue6-main` carries the same licence file, and Epic's public
  repository is described as holding "versions starting with UE 5.9 under the updated EULA". UE 6 is unreleased: Epic
  can change that file on the branch before 6.0 ships, and each sync takes whatever it says then (section 8(a): a
  version is governed by the agreement provided with it).

So a fork of ue6-main may be public. Before this agreement an engine fork could only live inside Epic's private
GitHub network.

### 1.2 What a public fork owes

1. **A Release Form before the first Distribution** (section 20: "Before you Distribute a Royalty Product that will
   generate revenue, or any Engine Product, you must give Epic notice ... by submitting the release form found at
   unrealengine.com/release ... in any event prior to the Distribution"). A full engine tree with its editor and tools
   is an Engine Product (section 7), in source form too, with or without revenue. Epic's plain-language summary of the
   fork conditions does not mention the form and the form's documentation is written for revenue products; the
   agreement's text and Epic's change log do require it. Only the licensee can submit it.
2. **The fork notice** (section 7): the Engine Product "must prominently indicate that [it] is a fork of Unreal Engine
   that is independently maintained", in its user interface, primary readme, release notes, download pages and
   user-facing documentation, and for command-line use in the start-up banner or version output. Upstream has no
   mechanism for it: `scviewer/6.x` carries it as an engine change (section 3 below).
3. **A licence to Epic and to every recipient, for good.** Publishing Modified Code in source form grants Epic a
   perpetual, irrevocable, sublicensable licence to it, with a warranty that the publisher holds all the rights
   (section 5) and an uncapped indemnity (section 12); every recipient gets the engine licence to the modifications
   (section 3). GitHub adds its own irreversibility: a fork of a public repository cannot be made private, and commits
   pushed to a fork stay reachable in the fork network after the fork is deleted.
4. **Epic's notices stay** (section 9), including the two header lines of every engine source file.
5. **No seats, no royalties** for a non-commercial individual without revenue from the product (sections 17(b),
   19(b)); whoever takes the fork carries their own.

### 1.3 Where the fork is hosted

- **Public, when the owner decides:** a GitHub fork of `UnrealEngine/UnrealEngine` under a new repository name (the
  account's `UnrealEngine` is the private fork; GitHub cannot change a fork's visibility). Only our commits upload:
  the history is shared. `scviewer/5.9` is never pushed there (its base predates the licence file).
- **Until then: the private fork** `baadc0de/UnrealEngine` (remote `fork`), branch `scviewer/6.x`. Two properties of
  it that "private" hides: Epic's GitHub team "Developers" (every linked licensee, over half a million accounts) can
  read it, and GitHub deletes it if the account's link to Epic's organisation ends. A bundle of the branch is kept on
  the development machine for that reason (section 6 below).
- **Not part of this work package**, because each is the owner's to do or decide: publishing, the Release Form, and what
  sections 3 and 5 ask of anyone who publishes modified engine code.

### 1.4 What it means for this repository

- **MIT covers our code and nothing of Epic's.** Code that calls or links the engine is ours (section 1's last
  sentence, section 2); code "adapted from Epic Code, including by translation into another programming language" is
  Modified Code and cannot carry another licence (sections 1(b), 6).
- **A packaged build that leaves this machine is a Shipping build.** Every non-Shipping game target links Developer
  modules (the engine's own Launch module does, before our plugin's), which makes the package an Engine Product
  (section 7(ii)): fork notice and Release Form. A Shipping package of the game or the viewer is an ordinary product:
  no form without revenue, an end-user licence that disclaims warranties and liability for the engine (section 4), and
  the two credit lines if it has credits (section 9(a)).
- The agreement lets an AI agent act for the licensee (section 8(e)); what the agent downloads, builds or pushes is
  the licensee's act. It has no rule about language models trained on engine code. The engine's own log still cites
  one ("Section 6(e)", in the Model Context Protocol plugin's start line), which this text does not have.

## 2. ue6-main as the engine

Facts of 2026-12-24, at upstream commit `9350a13836a2`.

- **Unreleased and moving.** The branch reports 6.0.0; Epic has announced early access for the end of 2027. It takes
  about 275 commits per working day, publishes no tag or other known-good marker, and Epic says of it that it "may not
  even compile". Section 6 is built on that.
- **It is not 5.9 plus more.** UE 5 work reaches it as separately ported commits (three merge commits among the 29,346 since Epic
  populated the branch from UE 5 on 2026-06-09, that one included),
  and some of 5.9 is absent: the `-AgentMode` switch and `Misc/AgentMode.h` the viewer's RPC start used, for one
  (`Start-SCViewer` now passes the stock switches it implied).
- **Toolchain:** Visual Studio 2026 with MSVC 14.50 (14.51 is refused), Windows SDK 10.0.26100, the bundled .NET 10.
  Targets build as C++23 (`BuildSettingsVersion.V9`, `EngineIncludeOrderVersion.Unreal6_0`: what `Latest` means now).
- **The Engine module is being taken apart** (EngineCore, EngineRuntime, RenderAssets, RenderScene, the editor-only
  MaterialBuild, ...). `FPostProcessSettings` is in RenderAssets, the light scene proxies are in the Renderer module,
  material expression classes are editor-only. Headers forward for now; module dependencies do not.
- **Stock build on this machine:** `UnrealEditor` Win64 Development, 11,757 actions, 67.7 minutes, no warning, no
  error; the stock editor starts under `-nullrhi` in 33 s and lists 28,327 automation tests.

## 3. The engine port

`scviewer/6.x` is Epic's `ue6-main` plus the nine WP-E1 features. It was made by carrying the features, not by
merging the branches: `scviewer/5.9` and `ue6-main` share no usable merge base (the previous point), so the fork's net
change (30 commits, 145 files against `5.9-base`) was applied to `ue6-main` with a three-way merge; the 53 files
that conflicted and the 10 whose code upstream had moved elsewhere were resolved by hand, in six groups (Niagara;
light components and proxies; light rendering and shaders; post-process and exposure; SSDO and Lumen; materials and
distortion). From here on the branch follows upstream by ordinary merges (section 6).

Each group was reviewed on its own against the 5.9 change, then the seams between the groups and the whole diff were
reviewed (a Codex review and an integration check, both before the first build, as the engine rule asks).

What the port had to re-home, because upstream moved the code underneath:

| Fork feature | On 5.9 | On ue6-main |
| --- | --- | --- |
| E1-1 atlas capacity | index on the light proxy | upstream's `FLightFunctionAtlasSceneExtension`, widened to 12 bits there |
| E1-2, E1-3 falloff, spot shape | proxies in the Engine module | `Renderer/Public/Lights`, `Renderer/Private/Lights` (`RENDERER_API`) |
| E1-2 light grid test | `WorldLightGridInjection.usf` | `LightGridCulling.ush`, through a culling buffer |
| E1-4, E1-5, E1-7 settings | `Scene.h` / `Scene.cpp` | `RenderAssets/Public/Engine/PostProcessSettings.h` and its `.cpp` |
| E1-4 compensation-curve lookup | baked by a render-thread task | baked on the game thread (`FExposureCompensationCurveState::Update`) |
| E1-4 exposure readback | `FSceneViewState` | forwarded through upstream's game half, `FSceneViewGameState` |
| E1-8 dispersion | `DistortionRendering.cpp` free functions | `UE::Distortion::Render`, `GetDistortionOffsetFormat` |
| E1-9 unclamped exposure node | builtin in `BaseMaterialExpressions.ini`, runtime class | builtin in `BaseMaterialBuiltins.ini`, editor-only class |

What is not carried, because upstream now does it:

- **The Lumen World Cache seeding from adaptive Substrate** (fork commit `393c8a06888e`). Upstream generates the first
  path ray from the G-buffer in a compute pass of its own (`FLumenWorldCacheGeneratePathsCS`). That was the cause D13
  names; re-tested on this engine, the cache fills (section 7). It is on since 2026-12-29 (section 7.3).
- **The Niagara stateless spawn-info limit and the storage for built expressions** (E1-6). Upstream removed the limit
  (spawn infos live in a dynamic buffer) and builds instance-evaluated expressions itself. The fork still adds the
  exported expression types, the extra float expressions, validation before build and the lookup rule while the asset
  registry is discovering. `fx.Niagara.Stateless.MaxSpawnInfos` and `NiagaraStateless::GetMaxSpawnInfos()` are no
  longer an engine limit.
- **The mobile-forward light function atlas hunks**: upstream removed mobile-forward atlas sampling.

New upstream paths the features were extended to, or knowingly not:

- Lights whose new `LightRenderingQuality` is Medium or Low are drawn by a simplified shader
  (`SimplifiedDeferredLighting.usf`). It uses the fork's falloff and spot shape; the SSDO direct factor is applied
  there as in the full shader.
- On mobile, upstream's instanced Medium and Far light tiers do not carry the spot shape: square-frustum and
  near-clipped spots stay on the per-light path.

Added for this repository, because upstream took the public way away: `Renderer/Public/PathTracingSampleAccess.h`, the
samples the path tracer has accumulated for a view (`FSceneViewStateInterface::GetPathTracingSampleIndex` is a stub that
returns 0 there; the viewer's `waitpt` step waits on the count).

**The fork notice** (section 1.2, item 2) is an engine change of its own (`Misc/EngineForkNotice.h`): the editor's
title bar and About window, one line in every start-up log, the readme and `SCVIEWER_FORK.md` at the root of the
engine tree say that this is the SCViewer fork, independently maintained and not Epic's release.

## 4. This repository on ue6-main

The Rust side does not change. In the Unreal side nothing is redesigned: each call moved to where ue6-main keeps the same
data. What a reader of the older code will look for:

| 5.9 | ue6-main | Where |
| --- | --- | --- |
| `UStaticMesh::GetBodySetup`, `CreateBodySetup` | `Mesh->GetPartial<FStaticMeshEngineData>()` | mesh build, caches, cook |
| `UStaticMesh` source models and mesh descriptions | `GetPartial<FStaticMeshEditorData>()`, editor targets only | mesh build, terrain, cook |
| `UTexture::Source`, `MipGenSettings` | `GetPartial<FTextureBuildData>()`, editor targets only | effects, texture sources |
| `UMaterial::GetExpressions` | `GetPartial<FMaterialBuildData>()`, editor targets only | material tests |
| `UMaterialInstanceConstant` parameter setters | `GetPartial<FMaterialInstanceConstantBuildData>()` | cook, effects, Keep as assets |
| `FStaticMeshRenderData::NaniteResourcesPtr` | `GetNaniteResources()` | mesh build, import |
| `EngineShowFlags.<Flag>` | `EngineShowFlags.As<FPostProcessShowFlags>()`, `As<FLightingShowFlags>()`, `AsMutable<...>` | captures, viewer |
| Slate geometry and pointer positions in `FVector2D` | `FVector2f`; converted where the project's own rules take doubles | HUD, mobiGlas, shell |
| `Component->CreateSceneProxy()` in a `-nullrhi` test | null (the renderer's factory makes proxies): the test builds `FSpotLightSceneProxy` from the description | `SCBridge.Lights.ProjectorShape` |

(A *partial* is ue6-main's way of splitting a class over modules: the same object's memory, reached by type.)

These changes are more than a new address:

- **The RPC listener's address** (security). `FHttpServerModule::SetListenerBindAddress` is gone. The harness now puts
  `(Port=<port>,BindAddress=127.0.0.1)` in front of `[HTTPServer.Listeners] ListenerOverrides` in the running process's
  configuration, keeping what else an entry for the port sets, reads it back, and does not start without it. Once the listener
  has started, the ini's own value is put back: a changed one would be saved to the user's ini with the next change to it.
  The engine's HTTP server reads these entries again after any announced change, so a change that somebody else announces makes the
  harness open its port anew. A listener that is already running keeps its address, so the harness has its port to itself: where
  another module's listener has it, or another program on 127.0.0.1, or another harness runs in the process, it does not start and touches nothing (`WP-H1`).
  `SCBridge.Rpc.Server` opens the port in the ini both ways, by default address and by an entry for the port, and checks that
  neither 127.0.0.2 nor a network adapter answers; that the listener returns on the same address when it is stopped and started;
  that after a foreign change, which puts a listener restarted before the harness's next tick on the ini's address, that tick
  has it on 127.0.0.1 alone again; that nothing of the pin stays in the configuration or in what a save writes, nor in the HTTP server when the
  listener cannot start; and, for each refusal, that the port's owner keeps its address and the callers it has.
- **Area lights are half as bright as on 5.9, and right.** 5.9 divided a rect light's intensity by half its area and so
  drew twice the luminance its candelas stand for; upstream removed that factor (`6c51b5931d2c`, 2026-12-04), and rect lights
  saved before it keep their look through a flag on the component (`Viewer.umap`'s eleven; `create_viewer.py`, which makes that
  level anew, writes the doubled value). Ours are made at import from the game's data as luminance times area
  (`FSCStarEngine::PlanarCandela`, D11), so ue6-main draws the value meant, and 5.9 drew twice that. No factor is added to
  bring 5.9's look back. They are many (the C2 35, its large station hangar 53, the station 1,228) and small beside the other
  lights; section 7.2 has what changes in the picture. Test, on a GPU: `SCBridge.Lights.PlanarLuminance`.
- **The Niagara spawn-info value is a budget.** `fx.Niagara.Stateless.MaxSpawnInfos` no longer limits what the engine
  simulates; `SCFxBuild` still sizes an effect's loops to it, so built effects do not change. Whether to drop it (loops
  of long-lived effects could be shorter, at a cost per spawn info) is a separate decision: it changes built effects and
  needs a new `FxContractVersion`.
- **`waitpt` counts the samples of the route's own viewport.** The count now comes from a scene view extension, which sees
  every path-traced frame of the process: it takes only the frames of the viewport the route plays in, or a finished editor
  viewport beside it would end the wait, and of those the first view, the first local player's. It waits for more than ten frames after the last load, a ship brought
  in beside the first (`sc.Vehicle.Spawn`) included, so that the previous picture's last frames are not taken for the new one's, and a route with a `waitpt` creates its ray tracing pipelines before it
  draws with them (`r.RayTracing.NonBlockingPipelineCreation 0`, until the route has ended): while one is compiled, the engine draws
  new materials black, and those samples count too. (A value typed at the console is above the route's; the log then says so.) Tests: `SCBridge.RenderGpu.PathTracerProbe` on a GPU, `SCBridge.Render.PipelinesFirst`.
- **The light grid estimate's test moved to the engine** (`System.Renderer.SCViewer.LightGridEstimate`), beside the shader
  function it checks. The exposure tests' copies of older fork rules are gone: no build could reach them.
- **No control server but ours, and no agent tools.** ue6-main starts a Model Context Protocol server with every editor
  (127.0.0.1:8000, no authentication; its tools can include a shell). Both `.uproject` files turn off that plugin,
  `FuelRuntime` (on by default, and a hard dependency on that plugin brings it back however the project lists it),
  `AllToolsets` (some 45 plugins of tools for it) and the two debuggers that pull in CommonUI, which logs an error at
  each PIE start of a project with its own viewport client. About 80 fewer plugins load. The harness of this repository is
  the RPC server, which has no authentication either but runs only when asked for (`-SCRpc`, `WP-H1`).
- **No cloth plugin.** `ChaosCloth` is on by default and brings the Water and Buoyancy plugins, whose manager looks through
  a whole actor for every part of it that gains or loses physics: 0.6 s when a C2 is unloaded. Nothing here uses cloth or
  water; both `.uproject` files turn it off.

One defect that is not the port's was found by its gates and fixed with it:

- **The C2 stood 18.7 m above its floor.** `ASCVehicle::LowestVisibleZ` took the ship's root rig, a skeleton without
  geometry, for its lowest part: since #72 (2026-11-26) a rig's bounds are its mesh's box moved by every bone, and a gear
  bone turned about a hinge far from the origin throws an empty box tens of metres down. The 5.9 logs of 2026-11-29 have
  the same wrong height. A rig without render geometry is no longer a candidate; the C2 rests on its rear gear again
  (`lowest_z=153.4`, the value before #72). The other parts are searched from the lowest box up until a box starts above
  the surface found, in place of the 150 cm above the lowest box that were searched before: the loose box of a rig with
  some skin of its own could still hide a lower part. Test: `SCBridge.Rig.RestHeight`. A prepared level holds the ship
  where prep put it, so the level stamp moves (`FUCPrepared::StampFormat` 35): the next ordinary prep makes every level again.

Done later (2026-12-30): `UE_LOG` is deprecated in favour of `UE_LOGF` (narrow format string, `%ls` for wide arguments). All
1,088 calls in our own code are converted; new ones are written that way.

## 5. Scene Graph and Verse

**Verdict: the port stays C++ with no Scene Graph entity and no Verse.** Neither replaces anything this project has
today, and the one possible improvement is unmeasured. What the port does is fix the plugin state and keep the later
move cheap. This section is a reading of the engine source at `9350a13836a2` (five readers, three proposals, each
proposal's load-bearing claims checked against the source by a verifier); nothing in it was built or run. Paths:
`EF/` is `Engine/Plugins/EntityFramework/Source/`, `RT/` is `Engine/Source/Runtime/`.

### 5.1 What ue6-main has

1. **Scene Graph is the Beta plugin EntityFramework, enabled by default** (`Engine/Plugins/EntityFramework/EntityFramework.uplugin`).
   An interactive editor disables it, with VerseContentBrowser and UniversalSearch, unless started with `-ue6` or the
   project lists it; commandlets and `-game` keep it (`Engine/Source/Editor/EditorFramework/Private/Editor/EditorFeatures.cpp:51-52, 104-113`).
   Left unlisted, our automation tests would run without it and prep, `-game` and packaged builds with it.
2. **It stands on what Epic says will go.** Entity trees hang from actors (`ASimulationEntity`, and a per-level
   `ALevelEntity` that calls itself a "Temporary class", `EF/EntityLevel/Public/LevelEntity.h:98-103`), and a prefab is
   a Blueprint (`UEntityPrefab : public UBlueprint`, `EF/Entity/Public/EntityPrefab.h:50-53`). Entities and components
   themselves are plain UObjects.
3. **C++ can build entity trees without project Verse** (`UE::SceneGraphAPI`, "safe to use at runtime too",
   `EF/Entity/Public/Entity.h:1166-1169`), and a mesh built at run time can be bound to the stock mesh component.
   The component classes are bound from engine Verse, so a target without the Verse compiler needs cooked packages
   for them. A material override on such a mesh is not saved without a generated class per asset.
4. **Presentation runs through Mass and saves nothing visible by reading:** an entity mesh is always movable, one
   scene proxy per entity, at least five UObjects per part. MassEngine calls itself experimental and has no skinned
   meshes.
5. **Entity lights cannot carry ours:** lighting channels, light function, IES and temperature are settable only in
   the editor (`EF/Component/Public/LightEntityComponent.h:172-214`), and nothing carries the fork's falloff.
6. **Absent:** a camera, an entity character, an interactable component, Verse UI for licensees; entity sound is
   MetaSound only; VerseInput "only functions inside Fortnite".
7. **Project Verse in a packaged game is unproven.** Stock targets use the Blueprint VM; a Game target has no Verse
   compiler; non-Epic Verse on such a client is a fatal error (`RT/Solaris/VerseNative/Private/VerseStmLibrary.cpp:50-53, 999-1003`);
   the tree has no Verse project, template or sample. Declaring a native Verse class from a licensee module has no
   precedent in the tree and switches the whole module to precise floating point and AutoRTFM
   (`Engine/Source/Programs/UnrealBuildTool/Configuration/Rules/ModuleRules.cs:1740-1744`).
8. **The Actor framework is intact.** No gameplay class we use is deprecated; Epic's statement ("UE 6 won't include
   Blueprints or the Actor Gameplay Framework") shows in the tree only as the editor's `-ue6` profile, which hides
   the creation UI for actors and Blueprints. Nothing converts Blueprints or C++ to Verse, and all 36 templates are
   actor-based.

### 5.2 What that means here

The Unreal side is 427 files and about 118,500 lines of C++ with no Blueprint asset, no UMG and no Enhanced Input:
the removal of Blueprints costs nothing. Exposed to the removal of the Actor framework are the container (one
`ASCVehicle` per ship or place; eight of its saved maps are keyed by component pointers, which is what would make a
later move expensive), `ACharacter` with CharacterMovement (which WP-F8 Part B already plans to leave), about a dozen
thin actor classes, and the tests that build worlds. Not exposed: the Rust core, the subsystems, the Slate UI, the
import pipeline, audio, effects, prep, RPC and cargo.

| Subsystem | Now | What changes |
| --- | --- | --- |
| Ship and place assembly; doors, lifts, panels, interaction | prepare a seam | After the port: a saved part index (instance path to component, both ways) and the pointer-keyed records re-keyed to it; one re-prep. |
| Lights, look, exposure | prepare a seam | Done by the port: the fork's falloff and spot shape are fields of the light proxy descriptions, which is where an entity light would read them. |
| Player, seats, ladders | defer | Nothing. WP-F8 Part B reduces the pawn to a pose presenter and takes anchors by part key. |
| Scenario and module glue | pin | Both `.uproject` files state the three plugins' state, so tests, prep and the game agree (5.3). |
| Import, viewer, HUD and shell, cargo, mobiGlas, Ship Link, Garage, music, audio, RPC, effects, prep, ucsim bridge | keep | Port work only. Cargo's box presenter is chosen when D22 lands (entity rigid bodies are experimental and Epic-internal). |
| Work not built yet (WP-F9, WP-F8 Part B, HUDs, MFDs) | rules | C++ under four rules: a plain model with a thin presenter; ids or part keys across modules, never component pointers; tests on the model; no new engine gameplay family. |

Two designs are held back because they are the shapes these systems are made for: remote players and the bot swarm
(many similar moving things: Mass), and scripted flows such as missions and shops (the natural first Verse pilot,
once an ordinary cook carries Verse).

### 5.3 In this port, and after

- **In the port:** EntityFramework, VerseContentBrowser and UniversalSearch are listed in both projects with one
  stated value (all three, because in a commandlet the two companions bring EntityFramework back through their
  dependencies, `RT/Projects/Private/PluginManager.cpp:2919-2990`). The value is `"Enabled": false`, and no editor test
  run, prep commandlet or `-game` launch of this work package mounted any of the three.
- **After the port is green:** the spike below; then the part index.
- **Signals, looked for at every engine sync**, in the upstream commit that is taken: the class deprecations (or the class is
  not in its header any more), the "Temporary" and Blueprint markers of `LevelEntity.h` and `EntityPrefab.h`, the plugin's
  Beta and MassEngine's experimental mark, a Verse file under `Templates`. What each would open, with what no search for a word
  finds and a person reads (*by hand*):
  - a class-level deprecation on `AActor`, `ACharacter` or `ULevelStreaming`: the container and game-mode move;
  - `LevelEntity.h` no longer "Temporary", `UEntityPrefab` no longer a `UBlueprint`, and material overrides saved (*by
    hand*): prep could write entities;
  - run-time setters for channels, light function and IES on entity lights (*by hand*): lights could move;
  - MassEngine no longer experimental, and skinned meshes in it (*by hand*): the remote-player design;
  - a Verse project or template in the tree, and a cook that carries project Verse (*by hand*): a Verse pilot.

### 5.4 The spike that would change the verdict

One question: do ship-scale rigid parts under a moving root cost less as entities than as Movable components? The
project's recorded pain is exactly that (a moving exterior costs 20 to 22 % at p99 with about 3,900 components,
bound by the render thread). By reading, entities do not help; only a measurement can overturn it.

1. With the plugin enabled in the viewer, run the plugin's own debug command over RPC
   (`SceneGraph.Mass.Test.MaterialParityGrid.Run 8 <png>`, `EF/Component/Private/Debug/MeshMaterialParityTestCommands.cpp`).
   If the engine Verse classes do not bind in the editor binary, the spike ends there.
2. A throwaway module builds N children under one root as Epic's stress test does, with a mesh from `SCMeshBuild`;
   its twin builds N Movable static-mesh components on one actor; both orbit the root every frame.
3. Measure N = 567 and 3,900, still and orbiting, 60 s each: game and draw time (mean, p99), UObjects by class; the
   twin again with the three plugins disabled, which is the plugin's standing cost.

Deciding observation: draw p99 at N = 3,900 while orbiting. Entities at least 15 % below the twin with game time no
worse: rigid parts move behind the part index. Within noise: the seam only. Worse: recorded as a cost of Epic's
direction and repeated at later syncs.

## 6. Keeping level with upstream

The rule: **`scviewer/6.x` is always a state that built and passed this repository's gates**, and this repository
names the engine commit it was tested against. Upstream's head is neither.

Branches in the engine checkout:

- `origin/ue6-main`: Epic's. Never committed to.
- `scviewer/6.x`: ours. It only moves forward, by promotion.
- `scviewer/6.x-next`: the candidate, a merge of upstream into ours under test. A merge that conflicts, does not
  build or fails a gate is repaired there by further commits.

Upstream comes in by merge, never by rebase (the branch is pushed and pinned). GitHub's "Sync fork" and `gh repo sync` are
not used on our branches: they write an unbuilt merge, or discard our commits.

**A sync is an agent's task, not a script's** (the owner, 2026-12-26). Upstream brings something else each time, and what a conflict, a
broken build or a changed default means has to be understood, not matched against a list. A script for it was written twice and dropped:
each review found one more state that it did not know. What follows is the agent's brief: what it is to reach, what holds whatever
happens, and what is known. The way there is its own to find.

**What it is to reach.** `scviewer/6.x` contains a recent commit of `ue6-main`, builds, and passes; the features of our fork (`WP-E1-engine-fork-features.md`)
still do what they did; and this repository has a pull request with the new pin, with whatever had to change here for it, and with the agent's report.

**What holds whatever happens:**

- Nothing is pushed to a remote of the engine, and nothing is published, without the owner's word.
- The work is done on the candidate. A new sync starts it from `scviewer/6.x`; commits of an earlier sync that are still on it are gone on with, or dropped on purpose.
- `scviewer/6.x` only goes forward, to a commit that was built and passed, after the backup (below), and **together with the merge of the pull request that has the new
  pin**. Until then `main` names the old engine, and every other checkout and the nightly run need that one. The pin in the pull request is the candidate's
  commit, which the move does not change.
- Nobody's files are lost. Before it begins: no build, editor or nightly run is going on, no tracked file is changed. A file that git does not track is not
  overwritten or deleted before the agent knows what it is.
- A feature of ours is not dropped, switched off or weakened to make a conflict or a failure go away, and a check is not loosened.
- No code of the engine comes into this repository, which is public (section 1.4).
- A conflict resolved by hand, and every other change of ours to the engine, is reviewed by another model before it is built.
- There is one engine checkout, and nobody else can use it while the candidate is in it. Before the nightly run, before a question to the owner, and
  before it ends without a result, the agent puts it back: the branch `scviewer/6.x`, the downloads of its manifests, and `ShaderCompileWorker` and
  `UnrealEditor` built from it. A switch of the branch alone leaves the candidate's downloads and programs there. The other way it is the same: when it goes on with the candidate,
  or the branch moves to it, after the checkout was put back, the downloads and the two targets are brought to that commit again.

**It stops and asks the owner** when the licence changed in what section 1 rests on; when upstream now has its own version of something that we added,
or both sides of a conflict cannot be kept; when what differs is how the picture looks and not whether something is broken; when the machine
needs a new compiler or SDK; and when the third attempt at the same problem has failed. It says what it found and what it would do, leaves
`scviewer/6.x` and the pin where they are, and puts the checkout back.

**How it usually goes.** Fetch; read what came (the licence, the signals of section 5.3, the files that both sides changed, and what upstream says
about deprecations and changed defaults); merge into the candidate; bring the engine's downloads to the merged commit's manifest; build
`ShaderCompileWorker`, `UnrealEditor`, `UnrealCitizenEditor` and `SCViewerEditor`; run the fork's own tests (`System.Renderer.SCViewer`), then
`scripts/ue_tests.ps1 -Full` and what the change needs; look at the picture when the renderer changed (in SDR, with `-nohdr`: section 7.2); the pull request with the pin, and its review; the backup; the merge, and with it the promotion. When upstream's
head is broken, an older commit of it will do. When a merge is too large to understand, it goes in slices.

With the new pin committed on the pull request's branch, one command makes the builds and runs the tests in that checkout, and compares the engine with the pin before
and after: `scripts/nightly.ps1 -Here -Only engine,build,game-editor,engine-tests,viewer-editor,prep-golem_showcase,prep-c2_hangar,ue-viewer,game-editor-last,ue-game,engine-last`. The two preps are
there because `ue_tests.ps1 -Full` leaves out what it would check on them while they are not prepared, and fails a test on a record of an older stamp format; levels that are current are kept. The first sync
(2026-12-26, four small commits) took 28 minutes to the pull request; an engine that has to be built from nothing takes about 50 more.

**NVIDIA's plugins** have to be in the checkout of this repository in which it builds and tests (`scripts/install_dlss.ps1`; a new worktree has none). Without them, or with
changed ones, both projects build and `ue_tests.ps1 -Full` passes all the same, with a note beside its `PASS`. What the plugins need changed for the new
engine goes into that script, in the same pull request, never into the installed files alone.

**The report**, in the pull request: the range of upstream that was taken; each conflict, and why it was resolved as it was; what changed underneath
our features although it merged cleanly; what ran, with its result; what is worth a card (something of upstream's that replaces something of ours).

**What is known about the engine checkout:**

- `git merge` overwrites a file that `.gitignore` names without asking, and the engine's names nearly everything git does not track. `git merge-tree
  --write-tree` works a merge out without touching a file and names its conflicts, and `git diff --no-renames --name-status` against that tree the files it adds; `git switch` and `git merge --ff-only` take
  `--no-overwrite-ignore`.
- `git switch` can end with exit code 0 although a file that was held open was not written: look at `git status` after it.
- Setup.bat registers git hooks that run GitDependencies after a merge, a switch or a restore, with `--force` when Setup.bat was given that: use
  `git -c core.hooksPath=none ...`, and run `Engine\Binaries\DotNET\GitDependencies\win-x64\GitDependencies.exe` when it is due, that is
  when a `*.gitdeps.xml` or `.gitdepsignore` changed (today there is one manifest, `Engine/Build/Commit.gitdeps.xml`; the tool reads all it finds).
- GitDependencies ends with exit code 0 also when it left files out: a downloaded file that somebody changed, or a file of somebody's where a new download
  belongs. It names them once ("have been modified"), records them as good all the same, and replaces them without a word when upstream changes them again. So read what
  it prints (`--dry-run` only lists), settle each file it names, and keep no change of your own in a downloaded one. When upstream has moved a file from its downloads into git, it deletes that file right after the merge has written it: `git
  status` names it then, and it is restored from the commit.
- The build tools compare file times alone. A source that is put back with an older time is not built again.
- `git rerere` is on: a conflict that was resolved once is resolved the same way next time, also when that was wrong.

**The pin** is `scripts/engine_pin.json`: branch, engine commit, the upstream commit it contains and its date, the day
of promotion (written before it: correct it when the merge comes on a later day). It is committed with whatever the new engine needed changed in this repository, in one pull request, so
every commit of `main` names an engine it builds against.

**After a sync, delete `cache/processed`** in each checkout that uses the new engine. Its key names the engine's mesh and
Nanite derived-data versions, but not the versions of distance fields and Lumen cards, which the engine keeps private;
the version string cannot tell two commits of `ue6-main` apart. The cache refills on the next load or prep.

**A prepared level does not name its engine either.** Prep keeps a level whose stamp has the current `StampFormat` and the
archive's build, whichever engine saved it. A sync, or a change here, that alters what a level holds (import, placement)
moves `StampFormat` in the same pull request (WP-F10 section 3). That does not renew the meshes and textures the levels
share (`game/Content/SC/*/Shared`): prep takes a pooled asset whose key matches, `-Force` or not, and the key names the
source, not the build settings. A change of those settings goes into the key (`USCCookLibrary`), or the `Shared` folders
are deleted before the prep.

How often: upstream moves by about 1,400 commits a week. A weekly sync keeps each merge readable; a longer gap costs
more than its length, because conflicts in the same files stack. A
scheduled run is not set up by this work package: it starts hour-long builds on the development machine, which is the
owner's to schedule.

**Backup.** A bundle of our commits against `origin/ue6-main` is kept beside the engine checkout
(`%USERPROFILE%\UnrealEngine-6-src.bundles`). Before the branch moves, a new one is made of the candidate, the commit that `scviewer/6.x` is about to
name, and verified: with the candidate checked out, `git bundle create <file> origin/ue6-main..HEAD`. The one before goes only then. The reason: the
private GitHub fork is deleted by GitHub if the account's link to Epic's organisation ends (section 1.3). Restore into
any clone that has `ue6-main`: `git fetch <bundle> HEAD:scviewer/6.x` (the bundle names its commit `HEAD` only when it was made as above).

## 7. Verification

Development machine: RTX 4090 (driver 621.24), 48 GB of memory with a 92.5 GB commit limit, Windows 11, Star Citizen
LIVE `4.10.201.48085`. Engine: `3832c5b92261`, the pin when the port was merged; what a later sync ran is in its pull request. The 5.9 values are those recorded by the pull
requests and records named, on the same machine.

### 7.1 Builds, preparation, gates

| Build | Result |
| --- | --- |
| Engine, `UnrealEditor` Win64 Development | stock 67.7 min; with the fork's features 50.1 min; no error |
| `UnrealCitizenEditor`, `SCViewerEditor`, and the Game targets `UnrealCitizen` and `SCViewer` (Win64 Development) | succeed. Two kinds of warning: `UE_LOG`'s deprecation, and UnrealBuildTool's "Unable to find Visual Studio SDK. Editor integration will be disabled" (an optional component of Visual Studio that this machine lacks; it concerns the IDE's link to the editor). Nothing was packaged |
| One sync (2 upstream commits), all steps of section 6, pushed on the owner's private fork | clean merge; engine 0.7 min; the fork's test passes |

The engine is that one, except that in section 7.2 the comparison with 5.9 and the frame times, and all of 7.3, were measured
one engine merge earlier: two commits to Epic's WidgetExecutor plugin, which neither project uses. This repository changed while the port was
reviewed, and the wide gates ran between the rounds, not after each. Which run is of which commit (some
ran on the working tree just before it was committed: their logs name the commit before):

| Commit | What ran on it |
| --- | --- |
| `ac705662` | the preparation. What changed later is the RPC harness, the route runner, tests, scripts and documents, none of which prep uses |
| `2adbb688` | every gate below but those of the next three rows |
| `1949f62f` | `SCBridge.Lights` and `SCBridge.RenderGpu.PathTracerProbe`: `PlanarLuminance` and the probe's later cases came with it |
| `dc23f82f` | the route that ends with `waitpt`, on the GPU |
| `90989a88` | `ue_tests.ps1 -Full` once more, with the tests added since: the counts below (on `2adbb688`: 370 and 193) |
| `81433c39` | the Game targets, built from nothing in the clone of the nightly run. Of the projects' C++ and configuration only a comment has changed since |

The pull request says what ran on its last commit. The complete set on what was merged is the next nightly run's (`AGENTS.md`, "Process").

| Prep (`-run=SCPrepare`) | Result |
| --- | --- |
| `golem_showcase`, `c2_hangar`, `phase1_clearance`, `phase1_route`, in this order | every level made again in stamp format 35 by the UE 6 editor, every record published after its deep check. The rest heights are 5.9's: Golem 85.3, C2 153.4 (section 4). Exit 0, but for the run that imports the station (7.4) |

| Gate | Result |
| --- | --- |
| `scripts/ue_tests.ps1 -Full` | **pass**: game 372 tests, viewer 195, 0 failed. Its 10 prerequisite exits are the dedicated gates below |
| `scripts/test.ps1 -Full` | **pass**: 1,001 tests, 0 failed |
| `UnrealCitizen.Prepare.DeepRefusals` on `golem_showcase`; on `phase1_route` with the changed-vehicle bundle (`-RequireLine`) | pass, no prerequisite exit |
| `UnrealCitizen.Prepare.Witnesses` (`HangarDoor_LargeFront-005`), `Scenario.PIE.WorldCleanup`, `Grants.PIE.Scenario` | pass |
| `game/scripts/record_only_startup.ps1`; `game/scripts/sim-tests.ps1` (2 runs) | pass |
| `scripts/contact_gate.ps1` (`c2_hangar`) | pass: 3,364 queries, 3,314 compared (50 lie behind doors Unreal has no pose for), 0 disagreements, 0 outside tolerance |
| `SCBridge.Materials.PackageRules` (exported Cutlass), `SCBridge.Gangway.PackageContact` (exported C2) | pass |
| On the GPU: `UnrealCitizen.Prepare.TerrainView`, `SCBridge.RenderGpu.FrozenOutputDevice` and `.PathTracerProbe`, `Nvidia.DLSS.ModularFeature`, `SCBridge.Lights` (14 tests; `PlanarLuminance` runs only here) | pass |
| `game/scripts/rpc/scenario-launch.ps1` (`phase1_route`, `c2_hangar`) | pass: running, levels and bundle as recorded |

No file of the replay workspace changed, so the determinism runs and the cost measurement do not apply.

**The clearance runs refuse, as on 5.9.** `contact_gate.ps1 -Scenario phase1_clearance` reports 959.7 mm for the C2 in
environment 2, 959.2 mm in environment 1, and refuses the Golem in environment 0. The first and the Golem's distance are what #107 recorded;
it measured nothing in environment 1. This is the open clearance finding of WP-F7, not a result of this port.

### 7.2 The picture

- **Against 5.9:** `phase1_clearance` starts where `phase1_route` started on 2026-12-01, first person in the C2 in the
  large station hangar, the view of `viewer/verification/wp-f10/phase1_route-start.png`. The same view on ue6-main has
  mean luminance 49.1 (5.9: 49.3), median 36.2 (37.2), and the two pictures correlate at 0.990. The terrain views
  (`UnrealCitizen.Prepare.TerrainView`) have means 147.3 and 98.9 (5.9: 147.3 and 99.1).
- **The area lights** (section 4), measured on ue6-main by drawing every imported one at its value and at twice that, which
  is what 5.9 drew, each view repeated at its value for the noise; auto exposure on, brightness as mean linear luminance. The
  C2 in the large high-tech hangar, five views: the doubled picture is at most 3.3 % brighter; in the hold 11 and 19 % of the
  pixels differ by more than 5 % (repeat: 1 and 2 %), 4 and 6 % by more than 20 %; what no area light reaches does not
  change. The station, ten places spread over its 1,228 area lights: in the main concourse 2 and 10 % brighter, in
  one dark corner 1.4 % (4 % of its pixels by more than 20 %), elsewhere within 1 % of the repeat.
- **Frame times** at 1920 x 1080 with DLAA, uncapped, median: Cutlass cargo bay 8.80 ms, looking aft 8.92, cockpit aft
  8.53, cockpit 8.61 (`routes/cutlass-look-defaults.txt`); the C2 in the large hangar 8.95. There is no 5.9 measurement
  of the same look settings to set beside them.
- **Compare in SDR.** On a Windows desktop in HDR the viewer presents scRGB, and a screenshot saved as PNG then holds
  linear values clipped at reference white: it reads as crushed and far too dark. The screenshot code is the same on
  5.9. Start a comparison run with `-nohdr`.
- **DLSS:** NVIDIA has no plugin for 5.9 or 6; 8.7.2 (written for 5.8) is patched by `scripts/install_dlss.ps1`, and
  DLAA runs in both projects (`Nvidia.DLSS.ModularFeature`, and the feature's creation in the log of each run above).

### 7.3 The Lumen World Cache (D13)

`routes/cutlass-world-cache.txt` with `-ini:Engine:[SystemSettings]:r.Lumen.WorldCache.Supported=1` and the adaptive
Substrate G-buffer. The deciding sign of D13, entries above 0 in the `r.Lumen.WorldCache.Debug 1` overlay, is met:
61,973 allocated, 15,905 used in the frame, 2.8 samples per entry. (Stock 5.9.0
preview-1, WP-U59: 0, 0, 0. The 5.9 fork seeded the cache with a patch of ours from `393c8a06888e` on: 26,501 entries in a
procedural scene; this view was not measured there.)

| Cutlass cargo bay, SDR | World Cache | Surface Cache | World Cache again |
| --- | --- | --- | --- |
| mean / median grey | 24.1 / 11.7 | 23.5 / 9.2 | 24.1 / 11.9 |
| 90th percentile | 53.9 | 55.8 | 53.8 |
| pixels at black | 15.9 % | 25.1 % | 15.8 % |
| GPU, median | 8.15 ms | 8.56 ms | |

It lights what was black (the ceiling structure, the bulkhead's upper half) and leaves lit surfaces about where they
were, at no cost. This is one view of one ship.

**The usual views, 2026-12-29** (`25ebc75c`, D3D12, `r.Lumen.WorldCache.Allowed` 0 / 1 in one session; grey 0 to 255):

| Views | Mean grey, off to on | Pixels at black, off to on |
| --- | --- | --- |
| Cutlass, 4 inside | -0.2 to +1.1 | 17.3 to 35.7 % -> 16.1 to 27.2 % |
| C2, 2 inside, cockpit, outside | +1.1 to +3.4 | 6.7 to 12.1 % -> 6.4 to 9.3 % |
| XL hangar, 5 | +0.9 to +4.0 | 7.0 to 45.0 % -> 6.4 to 35.1 % |

Two pictures of a view without a change differ by at most 0.06 in the mean and 0.2 points at black. Frame time over all views: 7.8 ms
off, 7.7 ms on. The gain is largest in shadow next to lit floor (the C2's landing gear, the hangar's service corners). One loss: in the C2's interior the
bright reflection of a lamp in the glass of two escape pod windows is gone with the cache on. The cause is not known yet.
The owner decided the same day to turn it on.

**The lost GPU device, 2027-01-01.** With the cache on, the viewer sometimes loses the GPU device (`DXGI_ERROR_DEVICE_HUNG`) in the first
seconds of a start: a page fault in a closest-hit shader of the cache's material pass, at an address without a resource. Counted in fresh
starts with the machine to itself (RTX 4090, 1080p, a Gladius outdoors):

| Build | As it was | Every visible record written again in each frame (`r.RayTracing.PersistentSBT.ForceAlwaysDirty=1`) | No persistent table (`r.RayTracing.PersistentSBT=0`) |
| --- | --- | --- | --- |
| `35afe4b7` | 9 lost of 187 | 4 of 80 | **0 of 80** |
| newer (`1b716c57`, `997f2fe9`) | 1 of 155 | - | 0 of 65 |

So the address stands in a hit record that no visible mesh owns. For a day both projects set `r.RayTracing.PersistentSBT=0`: the table is made
new in each frame. It costs 1.3 ms per frame (8.6 to 9.9 ms) with a C2 in the large hangar and nothing outdoors with one small ship (three
profiles each, RTX 4090, 1080p). The engine's likely fault: it lets go of what a cleared record points to without emptying the record
(`ClearHitRecordData` in `D3D12RayTracing.cpp`), and never clears the records of the last frame's dynamic meshes. The fork repairs both, and the
copy of a record that inline ray tracing reads (WP-E1 rows E1-14 and E1-15). Counted in turn in one build (`35afe4b7`) with the persistent table
on: 2 lost of 80 with the old behaviour (`r.D3D12.RayTracing.NullClearedRecords=0`), 0 of 80 with the first repair, then 0 of 75 with both. 160
starts were planned for the last count; the owner ended it at 75 and took it as passed. All 155 clean would happen by chance about once in 50 times
at the old behaviour's 2 in 80. So the setting is gone since 2027-01-01 and the 1.3 ms are back. **When a start loses the device again**, the
setting is the way out: `-dpcvars=r.RayTracing.PersistentSBT=0` for one session, the line in both `DefaultEngine.ini` for everybody. The starts of a
packaged viewer are not counted yet.

### 7.4 Machine notes

- **`-Force` prep needs the commit limit to itself.** It rebuilds every ship and place of a scenario in one editor
  session: `phase1_clearance` passed 85 GB and ended with "Out of video memory", leaving shared content half written. An
  ordinary prep of the four scenarios repaired it. Prefer the ordinary prep; it keeps levels whose stamp is current. After
  a new `StampFormat` it keeps none, so the order matters: `golem_showcase` and `c2_hangar` first, which make the ships,
  the player and the boxes, then `phase1_clearance` (115 GB of commit at its peak even so; the page file grew), then
  `phase1_route`. A run that stops early is run again: it goes on from the levels it saved.
- **The prep that imports the station exited 1 and was complete.** One light names a projector texture that the archive
  does not have (`lowtech_grate_diff`). The exporter writes a white image in its place, whose checksums were wrong; the
  engine logs two errors for that, and an editor commandlet with a logged error exits 1. 5.9 did the same
  (`viewer/verification/WP-F10.md`). Repaired since: the image is valid, that light is a square projector like the
  others, and the level stamp is 36 for it.
- **A damaged Zen store crashes the viewer.** The first GPU runs died in `FStaticMeshBuildEvents` with "Failed to recover
  Nanite streaming from DDC", then "A FRenderResource was deleted without being released first!". The local derived-data
  store listed 84 entries whose files had been missing since early December: writes were accepted, reads missed. With no
  editor running, `zen.exe scrub --no-gc` against the store dropped them and the runs passed. 5.9 has the same path.
- **An editor started while UnrealBuildTool runs waits for its lock** without a word in the log. Build, then start.
