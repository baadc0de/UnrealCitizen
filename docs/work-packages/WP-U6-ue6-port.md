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
  names; re-tested on this engine, the cache fills (section 7). `r.Lumen.WorldCache.Supported` stays 0 until the owner
  decides, because it changes the look.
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

One defect that is not the port's was found by its gates and fixed with it:

- **The C2 stood 18.7 m above its floor.** `ASCVehicle::LowestVisibleZ` took the ship's root rig, a skeleton without
  geometry, for its lowest part: since #72 (2026-11-26) a rig's bounds are its mesh's box moved by every bone, and a gear
  bone turned about a hinge far from the origin throws an empty box tens of metres down. The 5.9 logs of 2026-11-29 have
  the same wrong height. A rig without render geometry is no longer a candidate; the C2 rests on its rear gear again
  (`lowest_z=153.4`, the value before #72). The other parts are searched from the lowest box up until a box starts above
  the surface found, in place of the 150 cm above the lowest box that were searched before: the loose box of a rig with
  some skin of its own could still hide a lower part. Test: `SCBridge.Rig.RestHeight`. A prepared level holds the ship
  where prep put it, so the level stamp moves (`FUCPrepared::StampFormat` 35): the next ordinary prep makes every level again.

Left for later, on purpose:

- `UE_LOG` is deprecated in favour of `UE_LOGF` (narrow format string, `%ls` for wide arguments). About 940 calls
  warn; no other code of ours does. The change is mechanical and large: a pull request of its own.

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
- **Signals, looked for at every engine sync.** The report of `scripts/engine_sync.ps1` prints a SIGNAL line when one of
  these changes: the class deprecations (or the class is not in its header any more), the "Temporary" and Blueprint markers of `LevelEntity.h` and `EntityPrefab.h`,
  the plugin's Beta and MassEngine's experimental mark, a Verse file under `Templates`. What each would open, with what
  the script cannot see and a person reads (*by hand*):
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

- `origin/ue6-main`: Epic's. Never committed to. (The script goes by a copy, `refs/engine-sync/ue6-main`, which nothing but its own fetch from Epic's address writes.)
- `scviewer/6.x`: ours. It only moves forward, by promotion.
- `scviewer/6.x-next`: the candidate, a merge of upstream into ours under test. A merge that conflicts, does not
  build or fails a gate is repaired there by further commits.

Upstream comes in by merge, never by rebase (the branch is pushed and pinned; `git rerere` is on in the engine
checkout, so a conflict resolved once is resolved the same way next time). GitHub's "Sync fork" and `gh repo sync` are
not used on our branches: they write an unbuilt merge, or discard our commits.

`scripts/engine_sync.ps1`, one step per call. The branches, the two remotes and the repositories they stand for are constants
in it, not parameters; a remote that leads anywhere else, or pushes to more than one place, is refused before anything is
fetched from it or pushed to it. (`-NoFetch` goes by what the script has fetched from Epic's address before, wherever `origin` leads now.) `-Merge`, `-Build` and `-Promote` hold a lock on the engine checkout and on this one, and `ue_tests.ps1 -Full` holds the
same two for its whole run (the engine's together with the tests of other checkouts): a second step stops at once.

| Call | Does |
| --- | --- |
| (no switch) | Fetches and reports: commits to take, how many of our files changed upstream, whether a trial merge conflicts (in git's object store: the checkout is not touched), whether the checkout is at the pin. The only refs it writes are `origin/ue6-main` with the script's copy of it and, when it has to bring that commit here, `fork/scviewer/6.x`. It says, too, when what `-Merge` would build on lacks a commit that was promoted (below, `-Promote`): the branch and the candidate have parted, or this engine checkout is behind. |
| `-Merge` | Merges upstream into the candidate, which starts again from the branch when it holds nothing the branch lacks, and leaves it checked out, also when there is nothing to merge, whatever branch was checked out before. When the candidate lacks a commit that was promoted (the report says so), that one is merged into it first, on its own, and `-Merge` again, with the same `-Upstream`, takes upstream's. `-Upstream <commit>` stops at a named commit when upstream's head is broken; one that does not contain all that the candidate and every promoted commit have of upstream (older, or on another side of one of upstream's merges) is refused before anything changes. A merge takes nothing out: when the candidate has the broken one already, it is put aside by renaming it (`git branch -m scviewer/6.x-next <another name>`), and the merge begun again. Conflicts: exit 2 and the list. A file of the checkout that git does not track and that a file from upstream would overwrite is named, to be moved away, and nothing is merged; one with the very content that comes there stays and is git's from then on. `git merge` does not ask when `.gitignore` names the file, and upstream's names nearly everything; on the way to a finished commit git can be told to refuse that. So the merge is worked out in git's object store, and the checkout then goes to its commit. With conflicts it goes there and back, which shows what is in the way, before `git merge` leaves them in the files; `-Merge` cut off in between leaves the checkout on that commit, whose message says that it is a trial. After one that was cut off, or that could not write a file, `-Merge` again says what to put back. Tracked files hidden from `git status` (assume-unchanged) stop it too: git gives a merge up when upstream has changed one of them, and puts every one back as committed. So does a changed file with its old size and time, which git would overwrite: every tracked file is read first, a minute or two. What was built from a plugin or a C# project that upstream has removed is named: move it away before `-Build`, which leaves no record with it. Runs none of the checkout's hooks: the one that Setup.bat registers runs GitDependencies, with `--force` when Setup.bat was given that. |
| `GitDependencies.exe` | Epic's own tool, not a call of this script: `Engine\Binaries\DotNET\GitDependencies\win-x64\GitDependencies.exe` in the engine checkout, which Setup.bat runs too. It brings what git does not hold, for every platform (no `--exclude`: `-Build` wants all of it). After a merge `-Build` comes first: it looks at the new manifest, and says when the tool has to run. It is run by hand, with nothing else at work on the engine, because it deletes and replaces files, a file of one's own where a download goes among them. One that upstream has moved from the download into git it deletes too: `git -c core.hooksPath=none restore <file>` in the engine brings it back. (Setup.bat's hook runs the tool after a plain `git switch`, `checkout`, `restore`, `merge` or `pull` as well: by hand, `restore`, and `checkout` of a file, are given that option. Switching, merging and pulling are left to the script, which also looks for files in the way: git replaces one that `.gitignore` names without a word.) A download that somebody has changed it names once, enters in its record as good all the same, and replaces without a word when upstream changes that download too; a former one it leaves and forgets; and where a folder has the name of a download it fails: `-Build` names all three before it says to run the tool. A repair of a download is committed (`git add -f`) with the file's line taken out of `Engine/Build/Commit.gitdeps.xml`: with both, git and the tool would each put their own there. |
| `-Build` | Compares the engine with its commit and stops when a download is not what the commit's manifest says; it changes no file of the engine that git or the download has. It stops, too, in the middle of a merge, rebase or bisection, on another branch than these two (what is checked out there, committed, becomes the candidate by its name, without a merge: `git branch -m scviewer/6.x-next <another name>`, `git branch scviewer/6.x-next`, then `-Merge`), and on a commit that lacks a promoted one, all of which `-Promote` would refuse; with `-EngineTargets`, whose build leaves no record, it builds these all the same, but a merge that changes the engine's manifest, as upstream's nearly always do, has to be committed first. Then the repository's two Rust libraries, `ShaderCompileWorker`, `UnrealEditor`, `UnrealCitizenEditor` and `SCViewerEditor`, and the fork's own tests (`System.Renderer.SCViewer`); logs under `out/engine-sync/`. |
| the gates | `scripts/ue_tests.ps1 -Full` (both projects: the viewer's is left out only when the engine is a clean checkout of the commit that both the base's pin and this checkout's name; the verdict says when the engine is not this checkout's pin), and what the change needs (AGENTS.md "Testing"). |
| `-Promote [-Push]` | Fetches upstream, so that the pin names the upstream commit it really contains (`-NoFetch`: as last fetched), writes the backup bundle, moves `scviewer/6.x` forward to the candidate, then writes the pin; `-Push`, given on the owner's word, sends the branch to the fork remote. Refused unless the last `-Build` and the last `ue_tests.ps1 -Full` of this checkout passed on exactly this commit; in a shallow clone, whose history cannot answer; when the existing backup or the committed pin cannot be read; and when `scviewer/6.x`, the pin, in its file or as committed, the existing backup or the fork's branch (which is asked for each time, unless `-NoFetch` is given without `-Push`; the remote `fork` must lead to our repository) is at a commit this one does not contain: an engine checkout that is behind takes none of them back, and `-Merge` brings in what it lacks. In the middle of a merge, rebase or bisection it does nothing either. In that order, each step whole or not at all: a run that is killed or refused leaves nothing without a backup, and `-Promote` again completes it. The commit that this repository's committed pin names was promoted already, here or on another machine: for it `-Promote` asks for no record and completes what is missing, `scviewer/6.x` in this engine checkout, the backup and, with `-Push`, the fork. |

The records below are there against mistakes, a forgotten build, a test run that is out of date, a repair nobody committed; not
against somebody who hides a change. `-Build` and `scripts/ue_tests.ps1 -Full` each leave a record of the engine commit they passed on
(`out/engine-sync/build.json`, `tests.json`; `scripts/lib/engine_evidence.ps1`), and withdraw it when they start again; a
build withdraws the tests' too. The tests' record also names the content of this repository's files, new and uncommitted ones
included, the pin and the documents aside (`docs/`, every `.md` file, the records in `viewer/verification/`): `-Promote` refuses
when they are others by then, because the pin says that these files work on that engine. (The build's does not: `-Full` builds
this repository's part itself.) Files that git ignores count too, because UnrealBuildTool and cargo compile a source file whatever
`.gitignore` says; what is built, prepared, cached or set per machine is left out by its place (the list is in the script; none of what
is compared comes into the repository's object store; with a symbolic link or a repository among them there is no record, because git does not compare what those hold), and a
StarBreaker that lies here without its `.git` is compared like the rest. As a repository of its own it counts with its commit, its
documents, the names and very bytes of its uncommitted new files, and whether git calls it clean too: the exporter's identity, compiled in and part of every cache key, is made of them. NVIDIA's plugins are the exception, which git
ignores and both projects compile. They must be what `scripts/install_dlss.ps1` of this checkout installs (their digests are in
`scripts/lib/dlss.ps1`), at the test and at the promotion: a repair made in `plugins/NVIDIA` by hand would not reach the other
checkouts, and without the plugins nobody would have seen whether they still build. `-Full` says either in its verdict. (The installer
keeps such a repair, in `out/install_dlss-replaced-<time>`, when it replaces the plugins.)

No record is written for a checkout that moved, or whose files at the end of the run are not those of its start, for a `-Build` narrowed by
`-EngineTargets` or `-EngineTests`, for either with further switches (from the environment: `UE-CmdLineArgs`, `UBT_*`, those of cargo and of the compilers, a developer prompt's among them; for `-Full` also `-Extra`, `-ExtraArgs`), for a `-Full` without the
viewer project (the engine is then the one the pins name, which `-Promote` takes without a record, or another `-Base` hides what changed in the viewer), or for a tree that is not the commit's: tracked files that are changed, missing (a sparse
checkout) or hidden from `git status` (assume-unchanged), a folder that was added while it was a repository of its own (the commit has none of its files), or any other file under `Engine/Source`, `Plugins`, `Shaders`,
`Platforms`, `Restricted` or `Build`, or directly in the root or `Engine`, git-ignored ones included. Two kinds of file are the commit's though git does not track them. What builds and IDEs write is told
by its place, directly beside the plugin's descriptor or the C# project it belongs to, in a platform's folder, or as a project generator's file in the root; Python's caches by their name. What Setup.bat downloads is named with its hash in the engine's manifest, `Engine/Build/Commit.gitdeps.xml`,
and each of those files has to be there with that content and in GitDependencies' own record (`.uedependencies`): one that was copied from elsewhere is not. One that the record names and the commit does not have counts as a change too, and so does a missing record:
only a new checkout or the old record helps then, because the tool would begin another one that does not name what former downloads have left (in `Engine/Binaries`, say, where nothing else is looked at).
The manifest itself has to be the commit's, and the only `*.gitdeps.xml` in the checkout (upstream has no other): that tool goes by each that it finds.
Nor may there be a `.gitdepsignore`: the tool leaves out what it names, and forgets what is there of it.

How a file's content is known: `-Build`, before it builds, and `-Promote` read every tracked and every downloaded file of the
engine (about 390,000 files, near 100 GB) and compare it with the commit and the manifest, about two minutes each time.
At the end of `-Build` and at both ends of `-Full` a tracked file counts as unchanged while its time and size are those in
git's index, a downloaded one while its time is that in GitDependencies' record (which has no sizes), and is read
otherwise: under half a minute. So a file replaced
under its old time is found before anything is built or promoted, not by the test run.

Both trees are looked at twice, when the step begins and when it ends: a file that somebody changes and puts back in between is
not noticed, so leave the two checkouts alone while a step runs. And what is compared are the sources, not what was built from them.
UnrealBuildTool and cargo go by times: when a source was edited and built, and then put back from a copy that kept its old time
(Explorer, `Copy-Item` and a renamed backup do that), the objects of the edit stay, and count as the commit's. Put a source back with git,
which gives it a new time. Settings files that neither git nor the
manifest knows (in `Engine/Config`, `BuildConfiguration.xml`) are the machine's and are not looked at. A variable of the environment that
changes a build is looked for by its name (the list is in the script), and only while it is set: what was compiled under one, with `CL` for
instance, stays when it is gone. After such a build delete the products and build again. The other gates a change needs are
named in its pull request; the script does not know them.

**The pin** is `scripts/engine_pin.json`: branch, engine commit, the upstream commit it contains and its date, the day
of promotion. It is committed with whatever the new engine needed changed in this repository, in one pull request, so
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
more than its length, because conflicts in the same files stack. The report mode is cheap and safe to run daily. A
scheduled run is not set up by this work package: it starts hour-long builds on the development machine, which is the
owner's to schedule.

**Backup.** A bundle of `scviewer/6.x` against `origin/ue6-main` is kept beside the engine checkout
(`%USERPROFILE%\UnrealEngine-6-src.bundles`), renewed and verified at each promotion before the branch moves: the
private GitHub fork is deleted by GitHub if the account's link to Epic's organisation ends (section 1.3). Restore into
any clone that has `ue6-main`: `git fetch <bundle> HEAD:scviewer/6.x`.

## 7. Verification

Development machine: RTX 4090 (driver 621.24), 48 GB of memory with a 92.5 GB commit limit, Windows 11, Star Citizen
LIVE `4.10.201.48085`. Engine: the commit in `scripts/engine_pin.json`. The 5.9 values are those recorded by the pull
requests and records named, on the same machine.

### 7.1 Builds, preparation, gates

| Build | Result |
| --- | --- |
| Engine, `UnrealEditor` Win64 Development | stock 67.7 min; with the fork's features 50.1 min; no error |
| `UnrealCitizenEditor`, `SCViewerEditor`, and the Game targets `UnrealCitizen` and `SCViewer` (Win64 Development) | succeed. Two kinds of warning: `UE_LOG`'s deprecation, and UnrealBuildTool's "Unable to find Visual Studio SDK. Editor integration will be disabled" (an optional component of Visual Studio that this machine lacks; it concerns the IDE's link to the editor). Nothing was packaged |
| One sync by the script's first version: `-Merge` (2 upstream commits), `-Build`, the gates, `-Promote -Push` | clean merge; engine 0.7 min; the fork's test passes |
| The script of `90989a88`, on the pinned commit: `-Build`, `ue_tests.ps1 -Full`; `-Promote` before that, with the script of `2adbb688`. Every other path on throwaway repositories and an engine of stubs | built and recorded; promoted, pin unchanged |

The engine is the one the pin names, except that in section 7.2 the comparison with 5.9 and the frame times, and all of 7.3, were measured
one engine merge earlier: two commits to Epic's WidgetExecutor plugin, which neither project uses. This repository changed while the port was
reviewed, and the wide gates ran between the rounds, not after each. Which run is of which commit (some
ran on the working tree just before it was committed: their logs name the commit before):

| Commit | What ran on it |
| --- | --- |
| `ac705662` | the preparation. What changed later is the RPC harness, the route runner, tests, scripts and documents, none of which prep uses |
| `2adbb688` | the Game targets, and every gate below but those of the next three rows |
| `1949f62f` | `SCBridge.Lights` and `SCBridge.RenderGpu.PathTracerProbe`: `PlanarLuminance` and the probe's later cases came with it |
| `dc23f82f` | the route that ends with `waitpt`, on the GPU |
| `90989a88` | `ue_tests.ps1 -Full` once more, with the tests added since: the counts below (on `2adbb688`: 370 and 193) |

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
environment 2, 959.2 mm in environment 1, and refuses the Golem in environment 0. Those are the figures #107 recorded:
the open clearance finding of WP-F7, not a result of this port.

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
were, at no cost. This is one view of one ship. Turning it on is a look decision, with the usual views, and not part of
the port.

### 7.4 Machine notes

- **`-Force` prep needs the commit limit to itself.** It rebuilds every ship and place of a scenario in one editor
  session: `phase1_clearance` passed 85 GB and ended with "Out of video memory", leaving shared content half written. An
  ordinary prep of the four scenarios repaired it. Prefer the ordinary prep; it keeps levels whose stamp is current. After
  a new `StampFormat` it keeps none, so the order matters: `golem_showcase` and `c2_hangar` first, which make the ships,
  the player and the boxes, then `phase1_clearance` (115 GB of commit at its peak even so; the page file grew), then
  `phase1_route`. A run that stops early is run again: it goes on from the levels it saved.
- **The prep that imports the station exits 1 and is complete.** The exporter cannot read one light's texture
  (`lowtech_grate_diff`) and writes a placeholder PNG whose checksums are wrong; the engine logs two errors for it, and an
  editor commandlet with a logged error exits 1. `SC_PREPARE_DONE` is printed and the record is published; the next
  prep, which keeps the level, exits 0. 5.9 did the same (`viewer/verification/WP-F10.md`). The repair belongs in the
  exporter (`create_white_png_fallback`), whose every change makes the archive cache cold.
- **A damaged Zen store crashes the viewer.** The first GPU runs died in `FStaticMeshBuildEvents` with "Failed to recover
  Nanite streaming from DDC", then "A FRenderResource was deleted without being released first!". The local derived-data
  store listed 84 entries whose files had been missing since early December: writes were accepted, reads missed. With no
  editor running, `zen.exe scrub --no-gc` against the store dropped them and the runs passed. 5.9 has the same path.
- **An editor started while UnrealBuildTool runs waits for its lock** without a word in the log. Build, then start.
