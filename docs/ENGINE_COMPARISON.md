# Engines compared: libwgf, Defold, Godot, helix-raylib

For a game developer choosing an engine, and for Rob deciding where libwgf stands: what each engine is, what each has built in, and its size, speed, and limits measured. It describes how each is now; where a number is still to be measured, it states that.

Where each engine's side comes from:

- **libwgf** comes from ARCHITECTURE.md and ROADMAP.md, as of 2026-12-25.
- **Defold** is 1.14.1, read from its manuals and its source on 2026-12-07. Its code isn't copied into libwgf (its license is Apache 2.0 with a clause that stops an engine derived from it from being sold).
- **Godot** is 4.x, from its documentation. It wasn't checked against Godot's source; its size and its robots frame were measured (4.7).
- **helix-raylib** was read from helix's own docs (`../helix`: engines/raylib/README.md and api/, libs/*/README.md, docs/PLATFORM.md, docs/benchmarks.md) on 2026-11-27 and checked by helix's session; it is helix's pushed main unless a line states otherwise.

A gap that libwgf is to close is a ROADMAP item (ROADMAP.md, "Defold as a second floor").

## What each is

- **libwgf** is a game framework in C, retained mode: an application creates actors (sprites, models, text, lights, cameras) in trees under layers, and the library retains them, places them, culls them, and draws them each frame. Games are written in JS or TypeScript through its JS binding, or in C; other languages through bindings of their own. One wasm module in a page; sokol underneath.
- **Defold** is a game engine in C++, retained mode: game objects with components in collections, scripted in Lua and sent messages by URL. A render script in Lua controls every pass. It is built by `bob.jar` or its editor, and native extensions by a build server.
- **Godot** is a game engine in C++ with a full editor, retained mode: nodes in scenes, scripted in GDScript, C#, or C++ through GDExtension. Three renderers (Forward+, Mobile, Compatibility); the web uses Compatibility.
- **helix-raylib** is raylib 5.5's API in Haxe, immediate mode: an application draws what it wants each frame (`DrawTexture`, `DrawModel`) and maintains its own structure. In a page it is JS on WebGL2, without wasm; natively, hxcpp on SDL3 with sokol (GL 4.1) or SDL_GPU (Vulkan, D3D12, Metal). It is one engine over helix's libraries (platform, services, formats, math, geometry, tweens, Jolt, Box2D).
- **A retained engine on helix** would be a second helix engine beside helix-raylib, over the same libraries and adapters. It doesn't exist. helix-legacy was retained (a `Sprite2D` an object, its bunnymark the slow row), and helix-render, the drawing library such an engine would likely require, is set aside: helix-raylib's rebuild on it failed its size and speed gates. It would have helix-raylib's platforms, readers, and libraries; its structure, scenes, 2D and 3D drawing, text layout, UI, and picking are to build.

## Features

One row a feature, one column an engine; the rows are every feature any of the four has, so each engine's gaps show as "none". Each cell states what is built in. "none" means the engine doesn't provide it; "extension" means a separate package provides it, not the engine.

### The engine

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **License** | zlib | Defold License (Apache 2.0 with 4(a)): games may be sold, an engine derived from it may not | MIT | its own repository's |
| **Engine written in** | C (C++ only for Jolt and RmlUi) | C++ | C++ | Haxe |
| **Games written in** | JS and TypeScript (the JS binding), C; other languages through their own bindings of `libwgf-api.json` | Lua (LuaJIT natively, Lua 5.1 on the web); C and C++ in native extensions | GDScript, C# (not on the web), C++ through GDExtension, and others through GDExtension bindings | Haxe |
| **Retained or immediate** | both: actors on layers, and immediate drawing | retained: game objects, components, collections | retained: nodes in scenes | immediate (raylib's API) |
| **Editor** | none: text files (scene files, prefabs), `wgf new` and `wgf serve` | a scene editor (2D, 3D, GUI, particles), curves, a code editor, a debugger | a full editor: scenes, scripts, shaders (visual too), animation, a debugger, a profiler | none |
| **Build** | CMake; the `wgf` tool for games | `bob.jar` or the editor; native extensions on a build server (Extender) | the editor's export templates | Haxe's compilers (JS, hxcpp) |
| **XR** | none | none | OpenXR, WebXR | raylib's VR stereo |

### Platforms

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Web** | wasm on WebGL2 | wasm on WebGL2 or WebGPU (WebGL1 as a fallback) | wasm on WebGL2 (Compatibility renderer) | JS on WebGL2, without wasm |
| **Windows** | GL 4.1 (MSVC, MinGW) | GL 3.3, Vulkan, DX12 | Vulkan, D3D12, GL 3.3 | SDL3: GL 4.1, or SDL_GPU (D3D12, Vulkan) |
| **Linux** | GL 4.1 (x86-64) | GL 3.3, Vulkan (x86-64, ARM64) | Vulkan, GL 3.3 (x86-64, ARM64) | SDL3: GL 4.1, or SDL_GPU (Vulkan) |
| **macOS** | none (ROADMAP) | Metal, GL 3.3, Vulkan through MoltenVK | Metal, Vulkan through MoltenVK, GL 3.3 | SDL3 (SDL_GPU: Metal) |
| **Android** | GLES 3 | GLES 3, Vulkan (GLES 2 as a fallback) | Vulkan, GLES 3 | a branch, not pushed |
| **iOS** | none | GLES 3, Metal, MoltenVK | Metal, Vulkan through MoltenVK | none |
| **Consoles** | none | Switch, PS4, PS5, Xbox (licensed, not in the public source) | through third parties (W4 Games) | none |
| **Headless** | a build for tests and servers | a null graphics backend | `--headless` | none |


### 2D

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Sprites** | actors: size, pivot, tint, alpha modes, nine-slice, trimmed atlas frames; batches | components: atlas or tile source images, flipbooks, flips, shader constants | Sprite2D, AnimatedSprite2D, nine-patch | `DrawTexture`; the Sprites extra's instanced draw |
| **Atlases** | a grid, TexturePacker or Aseprite JSON | atlases and tile sources built by bob (paged too) | AtlasTexture, SpriteFrames | TexturePacker JSON, Starling XML |
| **Immediate shapes** | rectangles (rounded), lines, circles, triangles, polylines, polygons | `draw_debug` lines only | CanvasItem's `draw_*` calls | raylib's shapes and splines |
| **Shapes as objects** | rectangles, circles, lines, polygons as actors | none | Polygon2D, Line2D | none |
| **Tilemaps** | Tiled maps whole: four grids, infinite maps, terrain, objects, image layers, reload | its own tilemap component: layers, tiles set and read at run time | TileMapLayer: grids, terrain, physics, navigation | none |
| **2D lights and shadows** | none | none built in (a custom shader) | Light2D, LightOccluder2D | none |
| **2D cameras** | an actor: turn, zoom, follow with a dead zone and bounds | the camera component, orthographic | Camera2D: limits, smoothing | `Camera2D` |
| **Fitting the screen** | a design resolution, five fit modes, a portrait design, the safe area | the camera's orthographic modes; the GUI's adjust modes, safe area | stretch modes and aspects | the Screen extra's stretch modes |
| **Blend modes** | blend, mask, opaque, add | alpha, add, multiply, screen | mix, add, subtract, multiply, premultiplied | raylib's blend modes |
| **Clipping** | nested clip rectangles; clip masks with rounded corners | the GUI's stencil clipping | clip children, CanvasGroup | scissor mode |
| **Paths** | splines as math: linear, B-spline, Catmull-Rom, Bezier | none | Path2D, PathFollow2D | raylib's splines |
| **2D skeletons** | none | Spine (extension) | Skeleton2D, polygons with bones | none |
| **Parallax** | none: layers moved by the game | none | Parallax2D | none |

### 3D

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Models** | glTF as actor trees; generated meshes; heightmaps | glTF (the model component); meshes from buffers | glTF, FBX, `.blend`, OBJ | glTF, OBJ; par_shapes; heightmaps |
| **Materials** | glTF metallic-roughness (five textures), unlit, custom | glTF PBR (metallic-roughness, normal, occlusion, emissive), unlit; extensions parsed, not drawn | StandardMaterial3D (PBR, clearcoat, subsurface, refraction), ORM, custom | the Lighting extra's Phong and PBR shaders |
| **Lights** | directional, point, spot: up to 256 in view, 8 a model, or 8 to 16 a pixel where a layer is set to it (clustered), or as few as a model is set to, picked by priority and strength; light layers | ambient, directional, point, spot, up to 64; a shader must apply them | directional, omni, spot; many per object (Forward+ clustered) | the Lighting extra's |
| **Shadows** | directional, point, and spot, soft or hard, up to 16 lights at once; a lighter mesh in a model's place, or a blob, for a crowd | none built in | directional (split), omni, spot, soft | up to 4 lights |
| **Outlines** | a line or a fill around a model, where hidden, in plain view, or both | none built in | a material's stencil mode: outline, x-ray (4.5) | none |
| **Image-based light** | an environment from a panorama: diffuse light and reflections, a sky | none built in | sky, reflection probes, VoxelGI, SDFGI, LightmapGI | a skybox from a cubemap |
| **Tone mapping** | Khronos PBR Neutral, ACES, none; exposure | none built in | Linear, Reinhard, Filmic, ACES, AgX | none |
| **Post-processing** | bloom, contrast, saturation, and a color filter on a 3D layer, its UI left out; custom shaders over the finished frame | none built in: render targets and a quad drawn by the render script | glow, SSAO, SSR, SSIL, fog, volumetric fog, depth of field, adjustments | render textures and shaders |
| **Instancing** | automatic: parts that share a mesh and material are one draw | instanced and instanced skinned materials | MultiMesh; automatic in Forward+ | instanced meshes |
| **Culling** | the camera's view; casters out of view culled from shadows | frustum culling in the render script | frustum, occlusion culling, visibility ranges | none |
| **LOD** | none | none | automatic mesh LOD | none |
| **Baked light** | still lights into a grid over a box, at load, walls stopping them: for whatever is in it, moving or not (`wgf_light_volume.h`); no lightmaps (ROADMAP: deferred), nor light that bounces | none | LightmapGI, with probes for what moves; bounced light | none |
| **Fog** | linear, exponential, and on the floor, of one color each, any at once; on every material, particle, and custom shader | none built in | depth, height, volumetric | none |
| **Decals** | lit with the surface, with a normal map, roughness, and light, 8 on a model; or simpler and cheaper, cut from the surface | none | Decal | none |
| **3D sprites and text** | sprites and text on a 3D layer, billboarded or not | the label component (world-space text) | Sprite3D, Label3D | raylib's billboards |
| **Render targets** | 8-bit, as textures, with a stencil | color and depth, MSAA, resized | SubViewport, any format | render textures |
| **Custom shaders** | a `.wgfshader` (GLSL through sokol-shdc), surface or screen | GLSL `.vp`/`.fp`, translated per backend | Godot's shading language, visual shaders | raylib's shaders |
| **Compute shaders** | none | `render.dispatch_compute` | RenderingDevice (not in Compatibility) | none |
| **Render pipeline** | fixed: layers drawn in order | a Lua render script controls every pass | Forward+, Mobile, Compatibility; a compositor | the application's own calls |
| **Generated meshes** | plane, cube, sphere, cylinder, cone, capsule, torus; meshes from arrays, changed in place | meshes from buffers | primitive meshes, ArrayMesh, SurfaceTool, ImmediateMesh | `GenMesh*`, par_shapes |
| **Global illumination** | the environment's light only | none | VoxelGI, SDFGI, LightmapGI | none |
| **Reflection probes** | none | none | ReflectionProbe | none |
| **Anti-aliasing** | MSAA (4 samples): the window's, or the 3D's and each render target's own, changed at any time | MSAA | MSAA, FXAA, TAA, FSR 2 | MSAA |
| **Debug drawing** | shapes as actors (lines, cubes, spheres), immediate 3D | `draw_debug3d`, lines | none built in | raylib's 3D shapes |
| **CSG** | none | none | CSG shapes | none |
| **Grid maps (3D tiles)** | none | none | GridMap | none |

### Animation

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Skeletal** | glTF on the GPU: layers, blends, masks, clips shared between files; joints as actors | glTF, baked: crossfades, layers with masks, cursor tweened | AnimationPlayer, AnimationTree: state machines, blend spaces | glTF on the GPU: a two-clip blend, bone masks |
| **Morph targets** | none | weights set; drawn by a custom vertex shader | blend shapes | not documented |
| **Inverse kinematics** | none | none | SkeletonModifier3D: look-at, IK solvers | none |
| **Events in a clip** | names at times, from markers in Blender (an add-on), the glTF file, or code | none: a callback as one ends | AnimationPlayer: a method called by a key | none |
| **Sprite animation** | sheet clips, their tags and frame times, named events on their frames | flipbooks | AnimatedSprite2D, SpriteFrames | none |
| **Tweens** | numbers and an actor's place, turn, scale; Penner's eases | `go.animate`: any property, eases, custom curves | Tween: any property | the tweens extra |
| **Spine, Rive** | none | extensions | extension (Spine) | none |
| **Keyed tracks on any property** | none: tweens only | none: `go.animate` tweens | AnimationPlayer: properties, method calls, audio | none |
| **State machines and blend spaces** | 2D blend spaces; state machines none | none | AnimationTree: state machines, 1D and 2D blend spaces | none |

### Text

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Fonts** | TTF and OTF, BMFont, image fonts | TTF glyphs made at run time, bitmap, distance field | TTF, OTF, WOFF, bitmap, MSDF | TTF, OTF, BMFont, image fonts, SDF |
| **Outlines and shadows** | a text actor's outline and hard shadow | outline and shadow | outline and shadow | none |
| **Shaping** | none: a glyph a code point | HarfBuzz, line breaking by libunibreak | HarfBuzz, bidirectional text, ICU line breaks | none |
| **Layout** | wrapping, alignment on each axis | wrapping, alignment | Label, RichTextLabel (BBCode) | raylib's measuring |
| **Rich text** | RmlUi documents | a manual's markup | RichTextLabel | none |

### Audio

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Formats** | WAV, MP3, Ogg Vorbis; whole or streamed | WAV, Ogg Vorbis, Opus (by the manifest); streamed | WAV, Ogg Vorbis, MP3 | WAV, Ogg, MP3, QOA |
| **Mixing** | voices (pitch, pan, segments), buses with fades and effects, up to 64 | groups with gain, RMS and peak meters; pan, speed | buses with effects (reverb, EQ, compressor, delay, and more) | groups with fades (helix-services) |
| **Positional audio** | spatial voices and a listener | none: pan only | AudioStreamPlayer2D and 3D, doppler | none |
| **Generated sound** | voices pushed samples | none | AudioStreamGenerator | procedural streams |
| **Microphone** | none | none | AudioStreamMicrophone | none |
| **Effects** | on any bus, in order, up to 8: filters (low, high, and band pass), delay, reverb (Freeverb); the same natively and in a browser | none (FMOD as an extension) | reverb, EQ, compressor, delay, chorus, distortion, filters | specified, not built |
| **Meters** | none | RMS and peak per group | peak per bus, a spectrum analyzer | none |
| **Video playback** | none | none (an extension) | VideoStreamPlayer (Theora) | none |

### Input

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Keyboard and mouse** | keys, typed text, pointer lock, cursor shapes | keys, text, IME's marked text, mouse lock | all, IME | raylib's |
| **Gamepads** | 4, SDL mappings, rumble | mappings file, raw input | SDL mappings, vibration | SDL mappings, vibration |
| **Touch** | fingers, two-finger gestures, taps, swipes, holds, an on-screen stick | multitouch | multitouch, gestures (pan, magnify) | raylib's gestures, VirtualGamepad extra |
| **Tilt** | the page's orientation, Android's gravity sensor | accelerometer (iOS, Android) | accelerometer, gyroscope, magnetometer | tilt (web only) |
| **Actions** | names bound to keys, pads, axes, touch regions; remapping | input bindings file | InputMap | helix-services' actions |
| **On-screen keyboard** | shown at a UI field's caret | `gui.show_keyboard` | shown for a focused field | none |
| **IME** | none | marked text | yes | none |
| **Cursor** | shapes, hidden, locked | locked | shapes, custom images, hidden, captured | raylib's cursor calls |
| **Clipboard** | the system's text | none (an extension) | text and images | raylib's clipboard text |
| **MIDI** | none | none | MIDI input | none |
| **Recorded input** | recorded and replayed (autopilot) | none | none | raylib's automation events |

### UI

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Game UI** | immediate mode on Clay: buttons, sliders, tabs, lists, dropdowns, modals, tooltips, text fields, skins; focus by keys and pads | the GUI component: boxes, text, pies, templates, layouts per profile, stencil clipping | Control nodes, containers, themes, focus navigation | raygui and its styles |
| **Documents** | RmlUi: RML and RCSS | none | none | none |
| **Localization** | none | none built in | CSV and gettext translations | none |
| **Text fields** | with selection, the clipboard, undo | none built in | LineEdit, TextEdit, CodeEdit | raygui's text box |
| **UI in the world** | a render target's UI, panels in the world answering a pointer | none: screen space | a SubViewport on a mesh | none |
| **Dialogs** | modals | none | AcceptDialog, FileDialog, ConfirmationDialog | raygui's message box |
| **Accessibility** | none | none | screen readers (AccessKit) | none |

### Physics

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **2D** | Box2D: bodies, sensors, joints, characters, queries, as components | Box2D (2.x, or 3.1 by the manifest) | Godot Physics 2D | Box2D as a library, its own wasm |
| **3D** | Jolt: bodies, sensors, characters, vehicles; without it, capsules and mesh colliders | Bullet 3.25 | Godot Physics or Jolt | Jolt as a library, its own wasm |
| **Joints** | 2D: Box2D's | fixed, hinge, slider, spring, weld, wheel | 2D and 3D joints | the libraries' |
| **Soft bodies** | none | none | SoftBody3D | none |
| **Collision math without a world** | 2D and 3D: shapes, rays, sweeps | none | Geometry2D and 3D; a shape's `collide` calls | raylib's collision checks |
| **Characters** | 2D and 3D characters | none: kinematic bodies resolved by the game | CharacterBody2D and 3D | Jolt's |
| **Vehicles** | Jolt's wheeled vehicles | none | VehicleBody3D | Jolt's |
| **Ragdolls** | none | none | PhysicalBone3D | Jolt's |
| **Queries** | rays, swept shapes, overlaps, 2D and 3D | ray casts, sync and async | ray casts, shape casts, point and shape queries | the libraries' |
| **Layers and masks** | a body's and a collider's layer and mask | groups and masks | layers and masks | the libraries' |
| **Determinism** | Box2D's and Jolt's cross-platform determinism; trig the same on every target | none stated | none | the libraries' |

### Particles

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Emitters** | 2D and 3D on the GPU: from a box or an ellipsoid, its surface alone, and outward from it; rates, bursts, curves, spin, stretch, wander, orbits | emitters on the CPU: five shapes, modifiers (acceleration, drag, radial, vortex), flipbooks | GPUParticles and CPUParticles, 2D and 3D: collisions, attractors, sub-emitters | the Particles extra: 3D on the GPU, 2D on the CPU |
| **Lit by the scene's lights** | 3D: a particle at a time, by 16 lights and the ambient light, or a share of it; without shadows | none built in | by a material: a vertex or a pixel at a time, with shadows | none |
| **Collisions, attractors, sub-emitters** | none | none (radial and vortex modifiers) | all three (GPUParticles) | none |

### Structure

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Objects** | actors in trees under layers; enabled, visible, paused | game objects with components in collections | nodes in scenes | none: the game's own |
| **Behaviors** | components and their systems; behaviors (a game's code on actors, by name) | scripts on game objects; messages by URL | scripts on nodes; signals | none |
| **Scene files and prefabs** | text scene files, prefabs spawned; a file's lines are any actor kind (cameras and lights among them), components, and behaviors; a glTF file's nodes addressed by path; collider layers by name; prefabs of other files; a level's written from Blender (an add-on), its linked files placed | collections, factories, collection proxies | scenes instanced | none |
| **Picking** | the topmost 2D actor (texel-accurate), a ray against a 3D layer; hover and press | ray casts in physics | input events on objects, ray casts | raylib's ray tests |
| **Navigation** | 3D navmeshes built from a level (Recast and Detour), paths, and agents steered in a crowd | none | NavigationServer 2D and 3D: navmeshes, avoidance | none |
| **Timers** | on the tick clock, ended with their owner | `timer` | Timer, `create_timer` | none |
| **Events** | triggers, polled events | messages by URL | signals | none |
| **Time** | a tick clock, a time scale, suspended and paused trees | a collection proxy's time step, `fixed_update` | process modes, a time scale, physics ticks | none |
| **Scenes in a stack** | the stage: a stack of scenes, with transitions and a loading scene; a whole scene (its layers, cameras, lights, and settings) made from one file | collection proxies | scene changes | none |
| **Cameras that follow** | follow (2D and 3D: chase, fixed, orbit), fly (free, first person) | none | Camera2D's smoothing and limits; none in 3D | raylib's camera modes |
| **Random numbers** | seeded PCG32, the same on every platform; a game's own generators | Lua's `math.random` | RandomNumberGenerator | raylib's `GetRandomValue` |

### Resources and files

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Loading** | on create, prepared on workers natively; a per-frame budget | built into archives; loaded with collections | ResourceLoader, threaded loads | the Assets extra: async |
| **Compressed textures** | KTX: BC7, ASTC, ETC2 | Basis Universal, ASTC; texture profiles | VRAM compression (S3TC, BPTC, ETC2, ASTC), Basis Universal | none |
| **Saves** | `user:` files | `sys.save` and `sys.load` | `user://` files, ConfigFile | per company and product |
| **Resources freed** | counted references; a resource created while a scene is on top is freed with that scene, without a release | counted; a collection's resources freed as its proxy unloads | counted (RefCounted), freed with the last reference | the game's own unloads |
| **Downloads and content updates** | fetched and cached; manifests, groups; a file made local with the files it names (a scene file's, a glTF file's, a map's); on the web the browser's fetch, on Windows, Linux, and Android the system's HTTP client; macOS an application's download hook (ROADMAP) | live update: archives mounted at run time | PCK files loaded at run time | the Assets extra's hosts and cache |
| **Encrypted archives** | none | an encryption plugin | PCK encryption | none |
| **Feature stripping** | automatic: an application links only the parts it calls | an app manifest, by hand | export templates built without modules | per adapter |

### Networking

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **HTTP** | requests of any method, as tasks (not on macOS) | `http.request` | HTTPRequest, HTTPClient | helix's HTTP adapter |
| **Sockets** | none but WebSockets (the row below) | LuaSocket (TCP, UDP) | TCP, UDP, ENet | an adapter |
| **WebSockets** | text and bytes; the web, Windows, Linux, Android | extension | WebSocketPeer | not documented |
| **Multiplayer** | none (ROADMAP: milestone 3) | none | RPCs, synchronizers, spawners, WebRTC | none |

### Services

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Ads, purchases, push** | none | extensions (AdMob, AppLovin, IAP, push, Firebase) | plugins | none |
| **Web portals** | none | Poki, CrazyGames, Facebook Instant Games | plugins | none |

### Development

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Hot reload** | changed files reloaded in place (textures, maps, scene files); the page reloaded on a code change | scripts, shaders, GUI, particles, on device too | scripts, scenes, resources | a dev build's assets and shaders (web) |
| **Profiling** | a frame-rate overlay; probes | an on-screen profiler, a web profiler (Remotery) | the editor's profiler, monitors, a visual profiler | the Debug extra's frame stats |
| **Automated testing** | autopilot runs: input recorded and replayed, expectations, headless or in a browser | a testing guide; no recorder | none built in (GUT, a plugin) | raylib's automation events; parity suites |
| **Debugger** | the platform's (gdb, the browser's) | a Lua debugger | the editor's | Haxe's |
| **Logging** | levels, the last lines retained for the application | logs, `print` | `print`, push_error and push_warning | `TraceLog` |
| **Inspecting a running game** | probes, dumps | the engine service | the remote scene tree | none |
| **Recording video** | none | video recording | Movie Maker mode | the Debug extra's recording |
| **On a device** | a served page opened in the device's browser; an APK built and installed | a mobile dev app | one-click deploy, remote debugging | none |

## Size

The robots (a skinned glTF, 3D, lit) built on each, its wasm as each engine bundles it (HISTORY.md, "Defold measured"):

| | libwgf | Defold | Godot | helix-raylib |
|---|---:|---:|---:|---:|
| the robots' wasm | 134 KB | 945 KB with brotli as bundled; 538 KB stripped by an app manifest | 6.9 MB (4.7) | not measured |

libwgf and helix-raylib, a page's code gzipped (the page, its JS, its wasm), as helix counts it, without assets.

| | libwgf | helix-raylib |
|---|---:|---:|
| the smallest application (a window cleared) | 70.6 KB (app-skeleton) | 35.5 KB (1-window, main, 2026-11-25) |
| a game's features, one of each (helix's game rung, the same application on each) | 234.2 KB (game-rung, in JS: its wasm 200.0, the host's JS 24.8, the binding 5.5 (its typed layer 1.4), the application 3.4, the page 0.5) | 142.0 KB (10-game, main) |
| everything linked | not measured | 363.8 KB (11-everything, main) |
| Asteroids (2D, UI, sound, particles) | 216.5 KB | not written |
| Wardens (the same spec on both) | 268.5 KB | **to measure** |
| the racer (3D, Jolt) | 565.5 KB | not written |

Physics weighs differently: libwgf links Jolt into its one module (about 264 KB gzip), helix-raylib's page fetches `jolt.wasm` (260.8 KB) or `box2d.wasm` (119.1 KB) beside the game.

## Speed

The robots on the moto g power 2021 in Chrome, 200 of them, three rounds each (HISTORY.md, "Defold measured", "A rig's bones posed in arrays"):

| | libwgf | Defold | Godot | helix-raylib |
|---|---:|---:|---:|---:|
| a frame | 19.6 to 20.1 ms (the GPU sets it) | 20.5 to 20.8 ms | 228 ms | not measured |
| the main thread busy | 65 to 68% | 64 to 67%; 77 to 79% with bones as game objects | not measured | not measured |

libwgf and helix-raylib on coinspinner (i9-13900HX, RTX 4080 laptop), pages with helix's `run_page.cjs`, frame to frame in ms. The bunnymark rows were taken in one session on 2026-11-27, round-robin, the median of 3 runs: libwgf at e85f661, helix-raylib on its robots-perf branch at 9bf08391, not yet pushed (its bulk sprite batch, `SetSpriteBatchPositions` and one `DrawSpriteBatch` a frame); the load 1.1 to 1.4, helix and other sessions holding their work (a first run, under another session's tests at a load of 3.4 to 4.1, came within 10% of it).

| | libwgf | helix-raylib |
|---|---:|---:|
| bunnymark, a sprite batch on each, 10k / 50k / 200k | 0.09 / 0.39 / 1.80 | 0.16 / 0.44 / 1.98 |
| bunnymark, a call a bunny: an actor each (libwgf) or `DrawTexture` each (helix), 10k / 50k / 200k | 0.31 / 1.75 / stops at 65k actors | 0.29 / 1.11 / 4.45 |
| robots 400, one session | 2.76 | 2.52 (before helix-raylib's culling, which is landing: 2.70 with every robot in view) |
| natively | about level | about level |

Batch against batch, libwgf's is 9 to 42% faster. A call a bunny, helix-raylib's immediate `DrawTexture` is 1.1 to 1.6 times faster than libwgf's actors: an actor is retained, placed in its tree, culled, and pickable, and costs that each frame.

## Limits

- **libwgf:** 65,535 live objects of each kind (actors, textures, voices); emitters, batches, and tile layers contain their many things inside one. One graphics layer, sokol's. Its smallest page is larger than helix-raylib's.
- **helix-raylib:** no structure but what the game writes. Unsupported: IQM, VOX, and M3D models, morph targets, compressed images, loads from memory, shaders from GLSL at run time (they are compiled ahead), FLAC; 87 rlgl calls (raw GL handles and buffers). A call that waits (`EndDrawing`, a file read) is refused in a function used as a value (a lambda), pointing to its `...Async` call.
- **Defold:** each kind of component is capped per collection by `game.project` (game objects 1024 by default), raised there. Lua 5.1 without JIT on the web. Shadows, image-based light, and post-processing are the game's own render script and shaders.
- **Godot:** a page's wasm is megabytes (6.9 MB for the robots). C# doesn't run on the web. The web is limited to the Compatibility renderer: no compute, no SDFGI or VoxelGI.

## An agent's learning cost

helix-raylib's API is raylib 5.5's, which a model already knows; libwgf's is learned from its headers and docs. The Wardens trial (2026-11-20, HISTORY.md, "The comparison") gave the same spec to fresh agents under the same conditions:

| | cost a run | cache read | failed builds | items met, of 37 |
|---|---:|---:|---:|---:|
| raylib C | $2.40 | | | 36.7 |
| helix-raylib | $2.51 | 7.3M | 4 to 5 | 35.0 |
| libwgf (in Haxe, 2026-11-20) | $2.87 | 11.3M | 1 to 2 | 36 |

- **The known API saved reading:** helix-raylib's runs read about a third less and cost about 13% less.
- **It didn't save mistakes:** its runs failed to build most often and met the fewest items. Where helix-raylib differs from the raylib a model remembers (`...Async` loads, a waiting call refused in a lambda, shaders compiled ahead), what the model knows points the wrong way.
- **Told where the extras are, helix-raylib's agents were cheaper still.** helix's own trial (2026-11-13, `docs/trials/results/2026-11-13-wardens-extras.md`, its findings in helix's commit `65a19b02`): Wardens built natively by 18 fresh agents, 3 on raylib's docs alone and 15 with one line pointing at the extras and their API page. With the extras: $2.17 a run against $2.61, 18.4 minutes against 22.1, 66 turns against 77, every run using them (`Models`, `Lighting`, `GuiSkins`, `VirtualGamepad`, `Device`), all 18 built natively and in a page. Without the pointer, agents built their own; libwgf's did the same with libwgf's parts (bars over actors, skinned menus, a model's nodes walked by hand).

**The comparison still missing** is libwgf's under the same terms: its Wardens entrants given an index of what libwgf has, beside helix's $2.17. libwgf's three runs (2026-11-20) had its docs but not an index, nearer helix's blind runs than its runs with the extras.

**The model for that index is PixiJS's** ([pixijs.com/llms](https://pixijs.com/llms)), better laid out than either engine's docs: `llms.txt`, an index of every page by group with a line on what each is for, loaded first; a medium file of the guides without the reference; the full reference; and skills for coding agents, its preferred route, installed in one command. Its site places core concepts first, opens each area with an overview and then a page a class, and separates guides, tutorials, examples, a playground, and the API. libwgf's own is on its ROADMAP (jam-ready's "Docs for agents", and Distribution's docs site).

## Worked examples

The same small task on each: libwgf's in JS, on its typed layer; helix-raylib's in Haxe.

### An actor on a moving platform

**libwgf:** the platform is the rider's parent. Moved, turned, or scaled, the platform carries the rider and everything under it (a held item, a name tag); the world position is the library's to work out, so picking, culling, and collisions observe the rider where it is.

```js
// landing: under the platform, where it was (today worked out by hand,
// for a platform that doesn't turn or scale; a call for it is on the ROADMAP)
const at = player.getWorldPosition(), base = platform.getWorldPosition();
player.setParent(platform);
player.setPosition(at.x - base.x, at.y - base.y, at.z - base.z);

// each frame: move only the platform
platform.setPosition(x, y, 0);

// leaving: back on the layer, where it is
const now = player.getWorldPosition();
player.setParent(layer);
player.setPosition(now.x, now.y, now.z);
```

**helix-raylib:** no tree, so the game carries its riders itself, each frame.

```haxe
// each frame: move the platform, and every rider by as much
final dx = platform.x - platform.lastX, dy = platform.y - platform.lastY;
for (rider in platform.riders) {
	rider.x += dx;
	rider.y += dy;
}
// a turning platform also turns each rider's offset about its center;
// a rider's own children (a held item) are the game's to carry too
DrawTexture(platformTexture, Std.int(platform.x), Std.int(platform.y), WHITE);
for (rider in platform.riders) DrawTexture(rider.texture, Std.int(rider.x), Std.int(rider.y), WHITE);
```

Or draw the riders under `rlPushMatrix` with the platform's transform: that moves what is drawn, not where the game thinks the rider is.

## Still to measure

1. The game rung's wasm, taken apart (HISTORY.md, "Text formatted and read without the C library's printf"): what is left to cut, fonts rasterized by the browser next.
2. Wardens' page on helix-raylib, beside libwgf's 268.5 KB.
3. The robots again, in one session, once helix-raylib's culling is on its main.
4. More worked examples: a menu with pad focus, a Tiled level, a skinned character with a blended run, a save.
5. libwgf's Wardens entrants with an index of what libwgf has, as helix's had the extras' page (its 2026-11-13 trial), beside its $2.17 a run.
