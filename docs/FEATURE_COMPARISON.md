# Features compared: libwgf, Defold, Godot, helix-raylib

One row a feature, one column an engine, for what each has now. Each cell states what is built in. "none" means the engine doesn't provide it; "extension" means a separate package provides it, not the engine. The sizes and speeds are measured (HISTORY.md, "Defold measured", and COMPARISON.md).

Where each column comes from:

- **libwgf** comes from ARCHITECTURE.md and ROADMAP.md, as of 2026-12-07.
- **Defold** is 1.14.1, read from its manuals and its source on 2026-12-07. Its code isn't copied into libwgf (its license is Apache 2.0 with a clause that stops an engine derived from it from being sold).
- **Godot** is 4.x, from its documentation. It wasn't checked against Godot's source, but its wasm size and its robots frame were measured (4.7).
- **helix-raylib** comes from COMPARISON.md, which was read from helix's docs on 2026-11-27. COMPARISON.md also compares libwgf with helix in depth: sizes, speeds, limits, and the same task on each.

A gap that libwgf is to close is a ROADMAP item (ROADMAP.md, "Defold as a second floor").

## The engine

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **License** | zlib | Defold License (Apache 2.0 with 4(a)): games may be sold, an engine derived from it may not | MIT | its own repository's |
| **Engine written in** | C (C++ only for Jolt and RmlUi) | C++ | C++ | Haxe |
| **Games written in** | JS and TypeScript (the JS binding), C; other languages through their own bindings of `libwgf-api.json` | Lua (LuaJIT natively, Lua 5.1 on the web); C and C++ in native extensions | GDScript, C# (not on the web), C++ through GDExtension, and others through GDExtension bindings | Haxe |
| **Retained or immediate** | both: actors on stages, and immediate drawing | retained: game objects, components, collections | retained: nodes in scenes | immediate (raylib's API) |
| **Editor** | none: text files (scenes, prefabs), `wgf new` and `wgf serve` | a scene editor (2D, 3D, GUI, particles), curves, a code editor, a debugger | a full editor: scenes, scripts, shaders (visual too), animation, a debugger, a profiler | none |
| **Build** | CMake; the `wgf` tool for games | `bob.jar` or the editor; native extensions on a build server (Extender) | the editor's export templates | Haxe's compilers (JS, hxcpp) |

## Platforms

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

## Size and speed

Measured; the method is in HISTORY.md ("Defold measured") and COMPARISON.md.

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **The robots' wasm** (a skinned glTF, 3D, lit) | 134 KB | 945 KB with brotli as bundled; 538 KB stripped by an app manifest | 6.9 MB (4.7) | not measured |
| **The smallest page, gzip** (a window cleared) | 70.6 KB | not measured | not measured | 35.5 KB |
| **200 skinned robots, moto g power 2021, a frame** | 19.6 to 20.1 ms (the GPU sets it) | 20.5 to 20.8 ms | 228 ms | not measured |
| **The same, main thread busy** | 65 to 68% | 64 to 67%; 77 to 79% with bones as game objects | not measured | not measured |

## 2D

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Sprites** | actors: size, pivot, tint, alpha modes, nine-slice, trimmed atlas frames; batches | components: atlas or tile source images, flipbooks, flips, shader constants | Sprite2D, AnimatedSprite2D, nine-patch | `DrawTexture`; the Sprites extra's instanced draw |
| **Atlases** | a grid, TexturePacker or Aseprite JSON | atlases and tile sources built by bob (paged too) | AtlasTexture, SpriteFrames | TexturePacker JSON, Starling XML |
| **Immediate shapes** | rectangles (rounded), lines, circles, triangles, polylines, polygons | `draw_debug` lines only | CanvasItem's `draw_*` calls | raylib's shapes and splines |
| **Shapes as objects** | rectangles, circles, lines, polygons as actors | none | Polygon2D, Line2D | none |
| **Tilemaps** | Tiled maps whole: four grids, infinite maps, terrain, objects, image layers, reload | its own tilemap component: layers, tiles set and read at run time | TileMapLayer: grids, terrain, physics, navigation | none |
| **2D lights and shadows** | none | none built in (a custom shader) | Light2D, LightOccluder2D | none |
| **2D cameras** | an actor: turn, zoom, follow with a dead zone and bounds | the camera component, orthographic | Camera2D: limits, smoothing | `Camera2D` |

## 3D

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Models** | glTF as actor trees; generated meshes; heightmaps | glTF (the model component); meshes from buffers | glTF, FBX, `.blend`, OBJ | glTF, OBJ; par_shapes; heightmaps |
| **Materials** | glTF metallic-roughness (five textures), unlit, custom | glTF PBR (metallic-roughness, normal, occlusion, emissive), unlit; extensions parsed, not drawn | StandardMaterial3D (PBR, clearcoat, subsurface, refraction), ORM, custom | the Lighting extra's Phong and PBR shaders |
| **Lights** | directional, point, spot | ambient, directional, point, spot, up to 64; a shader must apply them | directional, omni, spot; many per object (Forward+ clustered) | the Lighting extra's |
| **Shadows** | directional and spot, soft or hard; blobs for a crowd | none built in | directional (split), omni, spot, soft | up to 4 lights |
| **Image-based light** | an environment from a panorama: diffuse light and reflections, a sky | none built in | sky, reflection probes, VoxelGI, SDFGI, LightmapGI | a skybox from a cubemap |
| **Tone mapping** | Khronos PBR Neutral, ACES, none; exposure | none built in | Linear, Reinhard, Filmic, ACES, AgX | none |
| **Post-processing** | a screen effect: a custom shader over the finished frame | none built in: render targets and a quad drawn by the render script | glow, SSAO, SSR, SSIL, fog, volumetric fog, depth of field, adjustments | render textures and shaders |
| **Instancing** | automatic: parts that share a mesh and material are one draw | instanced and instanced skinned materials | MultiMesh; automatic in Forward+ | instanced meshes |
| **Culling** | the camera's view; casters out of view culled from shadows | frustum culling in the render script | frustum, occlusion culling, visibility ranges | none |
| **LOD** | none | none | automatic mesh LOD | none |
| **Lightmaps** | none (ROADMAP: deferred) | none | LightmapGI | none |
| **Fog** | none | none built in | depth, height, volumetric | none |
| **Decals** | none | none | Decal | none |
| **3D sprites and text** | sprites and text on a 3D stage, billboarded or not | the label component (world-space text) | Sprite3D, Label3D | raylib's billboards |
| **Render targets** | 8-bit, as textures, with a stencil | color and depth, MSAA, resized | SubViewport, any format | render textures |
| **Custom shaders** | a `.wgfshader` (GLSL through sokol-shdc), surface or screen | GLSL `.vp`/`.fp`, translated per backend | Godot's shading language, visual shaders | raylib's shaders |
| **Compute shaders** | none | `render.dispatch_compute` | RenderingDevice (not in Compatibility) | none |
| **Render pipeline** | fixed: stages drawn in order | a Lua render script controls every pass | Forward+, Mobile, Compatibility; a compositor | the application's own calls |

## Animation

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Skeletal** | glTF on the GPU: layers, blends, masks, clips shared between files; joints as actors | glTF, baked: crossfades, layers with masks, cursor tweened | AnimationPlayer, AnimationTree: state machines, blend spaces | glTF on the GPU: a two-clip blend, bone masks |
| **Morph targets** | none | weights set; drawn by a custom vertex shader | blend shapes | not documented |
| **Inverse kinematics** | none | none | SkeletonModifier3D: look-at, IK solvers | none |
| **Sprite animation** | sheet clips, their tags and frame times | flipbooks | AnimatedSprite2D, SpriteFrames | none |
| **Tweens** | numbers and an actor's place, turn, scale; Penner's eases | `go.animate`: any property, eases, custom curves | Tween: any property | the tweens extra |
| **Spine, Rive** | none | extensions | extension (Spine) | none |

## Text

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Fonts** | TTF and OTF, BMFont, image fonts | TTF glyphs made at run time, bitmap, distance field | TTF, OTF, WOFF, bitmap, MSDF | TTF, OTF, BMFont, image fonts, SDF |
| **Outlines and shadows** | none | outline and shadow | outline and shadow | none |
| **Shaping** | none: a glyph a code point | HarfBuzz, line breaking by libunibreak | HarfBuzz, bidirectional text, ICU line breaks | none |
| **Layout** | wrapping, alignment on each axis | wrapping, alignment | Label, RichTextLabel (BBCode) | raylib's measuring |
| **Rich text** | RmlUi documents | a manual's markup | RichTextLabel | none |

## Audio

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Formats** | WAV, MP3, Ogg Vorbis; whole or streamed | WAV, Ogg Vorbis, Opus (by the manifest); streamed | WAV, Ogg Vorbis, MP3 | WAV, Ogg, MP3, QOA |
| **Mixing** | voices (pitch, pan, segments), buses with fades, up to 64 | groups with gain, RMS and peak meters; pan, speed | buses with effects (reverb, EQ, compressor, delay, and more) | groups with fades (helix-services) |
| **Positional audio** | spatial voices and a listener | none: pan only | AudioStreamPlayer2D and 3D, doppler | none |
| **Generated sound** | voices pushed samples | none | AudioStreamGenerator | procedural streams |
| **Microphone** | none | none | AudioStreamMicrophone | none |

## Input

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Keyboard and mouse** | keys, typed text, pointer lock, cursor shapes | keys, text, IME's marked text, mouse lock | all, IME | raylib's |
| **Gamepads** | 4, SDL mappings, rumble | mappings file, raw input | SDL mappings, vibration | SDL mappings, vibration |
| **Touch** | fingers, two-finger gestures, taps, swipes, holds, an on-screen stick | multitouch | multitouch, gestures (pan, magnify) | raylib's gestures, VirtualGamepad extra |
| **Tilt** | the page's orientation, Android's gravity sensor | accelerometer (iOS, Android) | accelerometer, gyroscope, magnetometer | tilt (web only) |
| **Actions** | names bound to keys, pads, axes, touch regions; remapping | input bindings file | InputMap | helix-services' actions |
| **On-screen keyboard** | shown at a UI field's caret | `gui.show_keyboard` | shown for a focused field | none |
| **IME** | none | marked text | yes | none |

## UI

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Game UI** | immediate mode on Clay: buttons, sliders, tabs, lists, dropdowns, modals, tooltips, text fields, skins; focus by keys and pads | the GUI component: boxes, text, pies, templates, layouts per profile, stencil clipping | Control nodes, containers, themes, focus navigation | raygui and its styles |
| **Documents** | RmlUi: RML and RCSS | none | none | none |
| **Localization** | none | none built in | CSV and gettext translations | none |

## Physics

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **2D** | Box2D: bodies, sensors, joints, characters, queries, as components | Box2D (2.x, or 3.1 by the manifest) | Godot Physics 2D | Box2D as a library, its own wasm |
| **3D** | Jolt: bodies, sensors, characters, vehicles (being built) | Bullet 3.25 | Godot Physics or Jolt | Jolt as a library, its own wasm |
| **Joints** | 2D: Box2D's | fixed, hinge, slider, spring, weld, wheel | 2D and 3D joints | the libraries' |
| **Soft bodies** | none | none | SoftBody3D | none |
| **Collision math without a world** | 2D and 3D: shapes, rays, sweeps | none | Geometry2D and 3D; a shape's `collide` calls | raylib's collision checks |

## Particles

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Emitters** | 2D and 3D on the GPU: rates, bursts, curves, spin, stretch, wander, orbits | emitters on the CPU: five shapes, modifiers (acceleration, drag, radial, vortex), flipbooks | GPUParticles and CPUParticles, 2D and 3D: collisions, attractors, sub-emitters | the Particles extra: 3D on the GPU, 2D on the CPU |

## Structure

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Objects** | actors in trees under stages; enabled, visible, paused | game objects with components in collections | nodes in scenes | none: the game's own |
| **Behaviors** | components and their systems; behaviors (a game's code on actors, by name) | scripts on game objects; messages by URL | scripts on nodes; signals | none |
| **Scenes and prefabs** | text scene files, prefabs spawned | collections, factories, collection proxies | scenes instanced | none |
| **Picking** | the topmost 2D actor (texel-accurate), a ray against a 3D stage; hover and press | ray casts in physics | input events on objects, ray casts | raylib's ray tests |
| **Navigation** | none (ROADMAP: milestone 3) | none | NavigationServer 2D and 3D: navmeshes, avoidance | none |
| **Timers** | on the tick clock, ended with their owner | `timer` | Timer, `create_timer` | none |

## Resources and files

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Loading** | on create, prepared on workers natively; a per-frame budget | built into archives; loaded with collections | ResourceLoader, threaded loads | the Assets extra: async |
| **Compressed textures** | KTX: BC7, ASTC, ETC2 | Basis Universal, ASTC; texture profiles | VRAM compression (S3TC, BPTC, ETC2, ASTC), Basis Universal | none |
| **Saves** | `user:` files | `sys.save` and `sys.load` | `user://` files, ConfigFile | per company and product |
| **Downloads and content updates** | fetched and cached on the web; manifests, groups; natively an application's download hook (ROADMAP) | live update: archives mounted at run time | PCK files loaded at run time | the Assets extra's hosts and cache |
| **Encrypted archives** | none | an encryption plugin | PCK encryption | none |
| **Feature stripping** | automatic: an application links only the parts it calls | an app manifest, by hand | export templates built without modules | per adapter |

## Networking

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **HTTP** | on the web, the browser's; natively, the application's download hook (ROADMAP: downloads natively) | `http.request` | HTTPRequest, HTTPClient | helix's HTTP adapter |
| **Sockets** | none | LuaSocket (TCP, UDP) | TCP, UDP, ENet | an adapter |
| **WebSockets** | none | extension | WebSocketPeer | not documented |
| **Multiplayer** | none (ROADMAP: milestone 3) | none | RPCs, synchronizers, spawners, WebRTC | none |

## Services

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Ads, purchases, push** | none | extensions (AdMob, AppLovin, IAP, push, Firebase) | plugins | none |
| **Web portals** | none | Poki, CrazyGames, Facebook Instant Games | plugins | none |

## Development

| | libwgf | Defold | Godot | helix-raylib |
|---|---|---|---|---|
| **Hot reload** | changed files reloaded in place (textures, maps, scenes); the page reloaded on a code change | scripts, shaders, GUI, particles, on device too | scripts, scenes, resources | a dev build's assets and shaders (web) |
| **Profiling** | a frame-rate overlay; probes | an on-screen profiler, a web profiler (Remotery) | the editor's profiler, monitors, a visual profiler | the Debug extra's frame stats |
| **Automated testing** | autopilot runs: input recorded and replayed, expectations, headless or in a browser | a testing guide; no recorder | none built in (GUT, a plugin) | raylib's automation events; parity suites |
| **Debugger** | the platform's (gdb, the browser's) | a Lua debugger | the editor's | Haxe's |
