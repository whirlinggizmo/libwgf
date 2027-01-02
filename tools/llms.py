"""libwgf's index for agents, as llms.txt (llmstxt.org; PixiJS's is the model): a line a type
of the JS binding's typed layer (wgf-typed.js) and a line an example, each its link and its doc's first
sentence, from the headers as tools/headers.py reads them and the types as tools/mapping.py
places them, grouped by what a game does with them (TASKS), under a handful of tasks an agent
names in other words (HOW). Beside it, the medium file (guides: the docs a game's developer
reads, whole) and, tools/gen_apidoc.py's, the full file (both, and every call with its comment).
tools/gen_apidoc.py writes them beside the API reference, linking its pages;
tools/run_entrant.py into a trial entrant's docs/, linking its copies. Standard library only."""
from pathlib import Path

import headers
import mapping

ROOT = Path(__file__).resolve().parents[1]


def layer_of(header):
    """libwgf/gfx/include/wgf_model.h -> 'gfx'; include/wgf.h -> 'libwgf'."""
    parts = Path(header).parts
    return parts[1] if len(parts) > 3 and parts[0] == headers.LAYER_ROOT else 'libwgf'


def layer_order():
    return ['libwgf'] + list(headers.LAYERS)


LAYER_ROLES = {  # docs/CONVENTIONS.md's layer table, its "Role" column
    'libwgf': 'the version', 'math': 'vectors, matrices, and the math on them',
    'core': 'handles, logging, time, files, loading, resources, probes, random numbers',
    'platform': 'the window, its events, input, an autopilot\'s input', 'net': 'HTTP requests and WebSockets',
    'asset': 'where a resource\'s file comes from',
    'gfx': 'drawing', 'audio': 'sounds and voices', 'ecs': 'components and behaviors on actors, systems, scene files',
    'physics2d': 'bodies, sensors, and joints in 2D, on Box2D',
    'physics3d': 'bodies, sensors, and wheeled vehicles, on Jolt',
    'nav': 'navmeshes built from a level, paths found on them, and agents steered along them, on Recast and Detour', 'ui': 'layout and widgets',
    'app': 'the runtime: run, the loop, ticks'}


def first_sentence(text, most=180):
    """A doc's first sentence, on one line, cut at a colon or a comma past `most` characters."""
    flat = ' '.join(text.split())
    at = flat.find(': a handle of kind')
    if at > 0:
        flat = flat[:at] + '.'
    at = flat.find('. ')
    if at > 0:
        flat = flat[:at + 1]
    for mark in (': ', ', ', ' '):
        if len(flat) <= most:
            break
        at = flat.find(mark, 60)
        if 0 < at < most:
            flat = flat[:at] + '...'
    return flat


def listed(names, most=8):
    return ', '.join(f'`{n}`' for n in names[:most]) + (', ...' if len(names) > most else '')


def example_doc(path):
    """A C example's own comment: the first block comment in its main.c."""
    text = path.read_text(encoding='utf-8')
    start = text.find('/*')
    return text[start + 2:text.find('*/', start)].replace('\n *', '\n') if start >= 0 else ''


TASKS = [  # what a game does: a title, and the headers (wgf_<name>.h) whose types are for it, each header once
    ('Start, run, and fit the screen', ['wgf', 'app', 'loop', 'window', 'presentation', 'render', 'time', 'log']),
    ('Actors: the tree everything a game shows is in', ['actor', 'layer2d', 'layer3d', 'world', 'handle', 'identity',
                                                         'play_state']),
    ('Draw in 2D: sprites, shapes, text, tile maps, particles',
     ['sprite', 'sprite_batch', 'sheet', 'shape2d', 'draw', 'text', 'font', 'tilemap', 'tilemap_layer', 'camera2d',
      'clip2d', 'emitter2d', 'color', 'image']),
    ('Draw in 3D: models, materials, lights, shadows',
     ['model', 'blend_space', 'mesh', 'material', 'shader', 'light', 'light_volume', 'environment', 'cubemap', 'camera3d', 'shape3d',
      'emitter3d', 'trail3d', 'decal3d']),
    ('Move things over time: cameras that follow, tweens, curves', ['follow', 'fly', 'tween', 'easing', 'spline']),
    ('Input: keys, mouse, touch, gamepads, actions', ['input', 'action', 'keyboard', 'mouse', 'gamepad', 'touch', 'tilt',
                                                      'pointer']),
    ('Sound and music', ['audio', 'sound', 'voice', 'bus', 'effect']),
    ('Game logic on actors: behaviors and components', ['behavior', 'component', 'motion', 'bounds', 'lifetime']),
    ('Collisions and physics', ['collider', 'collide2d', 'collide3d', 'arcade2d', 'arcade3d', 'physics2d', 'body2d',
                                'joint2d', 'physics3d', 'body3d', 'vehicle']),
    ('Finding a way: paths around walls, click to move, a crowd that chases', ['navmesh', 'nav_agent']),
    ('UI: menus, HUD, health bars, skinned widgets', ['ui', 'document']),
    ('Scenes, levels, and prefabs: a game\'s structure, in files', ['stage', 'scene', 'scene_file']),
    ('Loading, files, saves, and downloads', ['resource', 'asset', 'texture', 'fs', 'text_buffer']),
    ('The network: web services, online play, a server', ['http', 'websocket', 'webtransport', 'net']),
    ('Testing and debugging without watching', ['probe', 'replay', 'debug']),
    ('Math and random numbers', ['vec2', 'vec3', 'vec4', 'mat4', 'quat', 'scalar', 'trig', 'rng'])]

# A handful of tasks an agent names in words libwgf's types don't: (the task, what does it, a C
# example or None). Only where the words differ; a type's own line states the rest. Each call is
# written by its C name, in backticks, which every binding's index replaces with its own
# (`wgf_ui_set_skin` is the typed JS layer's `Ui.setSkin`).
HOW = [
    ('A health bar or a name tag over a character',
     'the UI placed each frame where the actor shows: `wgf_layer2d_world_to_screen` in 2D or '
     '`wgf_camera3d_world_to_screen` in 3D, then `wgf_ui_set_position` and `wgf_ui_progress`, the bar\'s size the '
     'style\'s (`wgf_ui_set_style_value`)', 'ui-pinned'),
    ('Buttons, panels, and bars drawn from the game\'s own art (nine-slice)',
     'a skin a widget: `wgf_ui_set_skin`, `wgf_ui_set_skin_borders`, `wgf_ui_set_skin_patch`', 'ui-pinned'),
    ('A part of a loaded model: a wheel, a hand, a turret',
     '`wgf_model_find_node` returns the glTF node\'s actor by its name, moved and parented to as any actor; a '
     'scene file addresses it by path (`actor car/wheel_fl`)', 'gfx-model'),
    ('A sound at each footstep, or damage as a swing lands: something at a moment of an animation',
     'an event in the clip: a marker on the action in Blender, exported by libwgf\'s add-on; a custom property of '
     'its glTF animation (`event.step`, a time or an array of them), which any tool may write; or '
     '`wgf_mesh_add_animation_event`; its name comes from `wgf_model_pop_animation_event`, called each frame until it '
     'returns ""; a sprite\'s clip has them by its frames, `wgf_sheet_add_clip_event`, from `wgf_sprite_pop_clip_event`',
     'gfx-blend-space'),
    ('Show a character behind a wall, or outline what is selected',
     '`wgf_model_set_outline` on the model (a file\'s root for all of it), where it is hidden, in plain '
     'view, or both; its line by `wgf_model_set_outline_color` and `wgf_model_set_outline_width`, a '
     'silhouette by `wgf_model_set_outline_fill_color`; a hero shows through an outlined horde by '
     '`wgf_model_set_outline_priority`', 'gfx-outline'),
    ('A hall of torches: many lights, and which of them count',
     'each with a range (`wgf_light_set_range`), a model lit by the 8 that reach it most; one that must always '
     'count raised by `wgf_light_set_priority`, how many shadow a model by `wgf_model_set_max_shadows`, how many '
     'light it by `wgf_model_set_max_lights` (2 or 3 for a hall\'s small things), and small lights made cheaper by '
     '`wgf_light_set_specular` at 0; a light that is to leave some models out by '
     '`wgf_light_set_light_mask` and `wgf_model_set_light_layer`', None),
    ('The shadows of a crowd, cheaply',
     '`wgf_model_set_shadow_mesh` on each character: one lighter mesh of the same skeleton for all of them, so that '
     'a light draws them at once, however each is dressed; or a soft blob under each, '
     '`wgf_model_set_shadow_shape` with WGF_SHADOW_SHAPE_BLOB', None),
    ('A loading screen that lifts once everything is there, without a stop as something first appears',
     'create what the scene requires and wait until `wgf_resource_get_pending_count` is 0 '
     '(`wgf_resource_get_failed_count` for what is missing); then `wgf_layer3d_prepare_shaders` with what may change '
     'in play, draw the scene behind the cover, and lift it once `wgf_render_get_waiting_count` is 0', None),
    ('A settings menu\'s graphics: smooth edges on or off, sharp or fast, without a restart',
     'the window opened without WGF_WINDOW_FLAG_MSAA, then `wgf_render_set_3d_msaa_samples` at 4 or 1 and '
     '`wgf_render_set_3d_scale` below 1, whenever the player changes them; the 2D and the UI stay sharp', None),
    ('A phone whose display is so dense that the game draws slowly',
     '`wgf_window_set_max_dpi_scale` at 2 before the run, for the whole window; or `wgf_render_set_3d_scale` for the '
     '3D alone, as the game runs, with the text and the UI at the full density', None),
    ('A glow around flames and lamps (bloom), or a mood for the whole scene',
     '`wgf_layer3d_set_bloom` on the 3D layer, over what is lit brighter than white: an "emissive" color '
     'past 1, '
     'a strong light, ADD particles; `wgf_layer3d_set_contrast`, `wgf_layer3d_set_saturation`, and '
     '`wgf_layer3d_set_color_filter` grade it, and the UI stays as it is', 'gfx-bloom'),
    ('Many still lights, a hall of torches or a street of lamps, for about what one costs',
     '`wgf_light_set_baked` on each, a `wgf_light_volume_create` box around the place, and `wgf_light_volume_bake` once '
     'its files are loaded; what moves or flickers stays live', 'gfx-light-volume'),
    ('Many lights that overlap on a floor in pieces, where a light ends in a straight line at a piece\'s border',
     '`wgf_layer3d_set_lighting` at PER_PIXEL: each pixel is lit by the lights that reach it most', ''),
    ('Fog: a far edge hidden, a haze over the distance, or a mist on the floor',
     '`wgf_layer3d_set_linear_fog` (clear to one distance, whole from another), `wgf_layer3d_set_exponential_fog`, or '
     '`wgf_layer3d_set_floor_fog`, any of them at once, then `wgf_layer3d_set_linear_fog_enabled` and its likes; its '
     'color the clear color\'s, so the distance ends in it', 'gfx-fog'),
    ('A custom shader that changes one thing and is lit as everything else: a hole, a dissolve, a tint',
     'a surface shader (`wgf_shader_create`, `wgf_material_create_custom`) that ends with '
     '`wgf_output(wgf_lit(albedo, metallic, roughness, normal), alpha)`, its functions listed at the top of '
     '`shaders/wgf.glsl`', 'gfx-shaders'),
    ('Blood, scorch marks, or a spell\'s marker on the ground (decals)',
     '`wgf_app_enable_decals`, then `wgf_decal3d_create` of a picture, placed on the ground as any actor: '
     '`wgf_decal3d_set_size`, wet by `wgf_decal3d_set_roughness`, glowing by `wgf_decal3d_set_emissive`, faded by '
     '`wgf_decal3d_set_tint`; `wgf_layer3d_set_decal_mode` draws them simpler on a weaker GPU', 'gfx-decals'),
    ('A wound that stays on a character as it moves',
     'a decal under the nearest of its joints (`wgf_model_find_node`, `wgf_actor_set_parent`), out of the surface '
     'where `wgf_layer3d_pick` hit it; kept off the others by `wgf_model_set_decal_layer` and '
     '`wgf_decal3d_set_decal_mask`', 'gfx-wounds'),
    ('Smoke or dust that has the color of the torch beside it, and is dark in the dark',
     '`wgf_emitter3d_set_lit` at 1 on the emitter, with `wgf_emitter3d_set_alpha_mode` at BLEND (ADD, the default, '
     'is for what glows); an emitter for each place, as its particles are lit by the 16 lights that reach them '
     'most', 'gfx-lit-particles'),
    ('An explosion, or a ring of fire that widens over the floor',
     '`wgf_emitter3d_set_normal_velocity`: each particle goes outward from the spawn shape where it is born; for the '
     'ring a flat ellipsoid (`wgf_emitter3d_set_spawn_ellipsoid` at 0.4, 0, 0.4) and its rim alone '
     '(`wgf_emitter3d_set_spawn_shell`), then `wgf_emitter3d_burst`', 'gfx-particles'),
    ('Find an actor, or walk the tree',
     '`wgf_actor_find` by a path from a parent, `wgf_layer2d_find_actor` and `wgf_layer3d_find_actor` by a name anywhere on '
     'a layer, `wgf_actor_find_with_behavior`, and `wgf_actor_get_child_count` with `wgf_actor_get_child`', None),
    ('A level, a menu, or a whole scene as a file, not code',
     'a scene file: `wgf_scene_create_from_file` for a whole scene, `wgf_scene_file_spawn` for content, '
     '`wgf_prefab_spawn` for what is created during play, and `from "props/torch.scene" torch` for a prefab of '
     'another file; Blender\'s add-on writes a level\'s', 'ecs-scene-from-file'),
    ('A pause menu',
     'the game suspended and a modal over it: `wgf_loop_set_suspended`, then `wgf_ui_begin_modal`, its buttons, and '
     '`wgf_ui_end_modal`, closed where `wgf_ui_is_modal_cancelled`; or a scene of its own pushed over play '
     '(`wgf_stage_push_scene`), not opaque (`wgf_scene_set_opaque`)', 'ui-widgets'),
    ('A title screen, game over, the next level',
     'scenes on the stage: `wgf_stage_push_scene`, `wgf_stage_pop_scene`, `wgf_stage_replace_scene`, with a '
     'transition (`wgf_stage_set_transition`) and a loading scene (`wgf_stage_set_loading_scene`)', 'ecs-scenes'),
    ('One layout for a phone and a desktop',
     '`wgf_presentation_set`: a design size fitted to any window, and the safe area for a HUD '
     '(`wgf_presentation_get_safe_visible`)', None),
    ('Check the game without watching it',
     'an autopilot file plays it headless, expecting on what the game publishes with '
     '`wgf_probe_set_value` and `wgf_probe_set_text`', None)]


def how_calls(how):
    """The C calls a worked line's text names: its backticked words that are a call's name."""
    return [word for word in how.split('`')[1::2] if word.startswith('wgf_') and ' ' not in word]


def stem_of(header):
    """libwgf/gfx/include/wgf_model.h -> 'model'; include/wgf.h -> 'wgf'."""
    return Path(header).stem[4:] or 'wgf'


def task_of(api):
    """Each public header's place in TASKS, by its stem. Fails naming a header without one, one
    placed twice, and a name that isn't a header: a new header is placed as it is added."""
    stems = {stem_of(h) for h in api.headers}
    place = {}
    for at, (_, names) in enumerate(TASKS):
        for name in names:
            if name in place:
                raise SystemExit(f'llms.py: wgf_{name}.h is in two of TASKS\' groups')
            if name not in stems:
                raise SystemExit(f'llms.py: TASKS names wgf_{name}.h, which isn\'t a public header')
            place[name] = at
    missing = sorted(stems - set(place))
    if missing:
        raise SystemExit('llms.py: place in TASKS (what a game does with it): ' + ', '.join(f'wgf_{m}.h' for m in missing))
    return place


def header_leads(api):
    """Each header's comments that may state what it is for, each (which, its first sentence):
    its overview, its first comment, its first documented enum's, and its first documented call's."""
    leads = {}
    for header, text in api.overviews.items():
        leads.setdefault(header, []).append(('overview', first_sentence(text)))
    for header, text in api.leads.items():
        leads.setdefault(header, []).append(('lead', first_sentence(text)))
    seen = set()
    for e in api.enums.values():
        if e.doc and (e.header, 'enum') not in seen:
            seen.add((e.header, 'enum'))
            leads.setdefault(e.header, []).append(('enum', first_sentence(e.doc)))
    for f in api.functions.values():
        if f.doc and (f.header, 'call') not in seen:
            seen.add((f.header, 'call'))
            leads.setdefault(f.header, []).append(('call', first_sentence(f.doc)))
    return leads


VERBS = ('Returns', 'Sets', 'Gets', 'Shows', 'Creates', 'Adds', 'Marks', 'Draws', 'Reads', 'Writes')


def thin(line):
    """Whether a comment's first sentence doesn't state what a thing is for: none, what kind of
    handle it is ("A voice is an object."), or what one call does ("Returns the seconds...")."""
    return (not line or line.endswith((' is an object.', ' is a resource.', ', a resource.'))
            or 'a handle of kind' in line or line.split(' ')[0] in VERBS)


def purpose(typed, doc, leads, stem):
    """What a type is for, in a line: its own doc's first sentence, unless that is thin. Then the
    first of its header's comments (header_leads) that isn't and names it or its header
    ("Voices: a voice is one playing of a sound."); and for the type its header is named for, the
    first that isn't thin."""
    line = first_sentence(doc)
    if not thin(line):
        return line
    words = {typed.lower(), typed.lower().rstrip('y'), stem.replace('_', '')}  # "Buses:", "A body:"
    for _, lead in leads:
        head = lead[:max(len(w) for w in words) + 30].lower().replace(' ', '')
        if not thin(lead) and any(w in head for w in words):
            return lead
    if typed.lower() == stem.replace('_', ''):
        for which, lead in leads:
            if which in ('lead', 'overview') and not thin(lead):
                return lead
    return '' if thin(line) else line


def header_purpose(api, header, leads=None):
    """What a header is for, in a line (purpose, for the type the header is named for); '' where
    its comments don't state it."""
    leads = header_leads(api) if leads is None else leads
    stem = stem_of(header)
    return purpose(stem.replace('_', ''), '', leads.get(header, []), stem)


def shared(api):
    """What every binding's index has in common, for libwgf-api.json (tools/apijson.py): each
    header's group (TASKS' title) and its purpose, the groups in order, and the worked lines
    (HOW), their calls by their C names."""
    place, leads = task_of(api), header_leads(api)
    for task, how, _ in HOW:
        for call in how_calls(how):
            if call not in api.functions:
                raise SystemExit(f'llms.py: HOW names {call}, which isn\'t a public call')
    return {
        'headers': {h: {'group': TASKS[place[stem_of(h)]][0], 'purpose': header_purpose(api, h, leads)}
                    for h in api.headers},
        'groups': [title for title, _ in TASKS],
        'how': [{'task': task, 'how': how, 'calls': how_calls(how), 'example': example or ''}
                for task, how, example in HOW]}


def receiver(binding, typed):
    """How a type's object is written before one of its methods: an actor's facet through its
    actor's getter (actor.collider), any other object as its class's name in camel case
    (texture, sceneFile)."""
    facets = binding.facets()
    if typed in facets:
        return f'actor.{facets[typed]}'
    return typed[:1].lower() + typed[1:]


def typed_call(binding, f):
    """(type, member, method?, its name as written) for an exported call in the typed layer: a
    method on its object (texture.getWidth, actor.collider.setRadius), a static or a namespace's
    function on its type (Texture.create, Draw.text)."""
    typed, member, _ = binding.place(f)
    method = binding.instance(typed, f, member)
    return typed, member, method, f'{receiver(binding, typed) if method else typed}.{member}'


def js_example_doc(path):
    """A JS example's own comment: the // lines its main.js starts with."""
    lines = []
    for line in path.read_text(encoding='utf-8').splitlines():
        if not line.startswith('//'):
            break
        lines.append(line[2:].strip())
    return ' '.join(lines)


def index(api, type_link, example_link, readme_link, root=ROOT, js_example_link=None, guide_link=None,
          full_link=None, c_link=None, feature_link=None):
    """The index's text for the API `api` (headers.read's), grouped by what a game does (TASKS):
    type_link(name), example_link(name) for a C example, js_example_link(name) for a JS one, and
    readme_link (the JS binding's README, which states what its runtime provides) are the links;
    guide_link and full_link are the medium and the full files\', and c_link the C index's, where
    they are written beside it; feature_link is the feature test's, which makes every call;
    `root` is the checkout whose examples it reads."""
    binding = mapping.Binding(api)
    members, enum_types = {}, {typed: cname for cname, typed in binding.enums.items()}
    place, groups, header_of, leads, placed = task_of(api), {}, {}, header_leads(api), {}
    for f in binding.functions:
        if f.name in mapping.SKIPPED:
            continue
        try:
            typed, member, _, written = typed_call(binding, f)
        except mapping.MapError:
            continue
        if typed not in members:
            groups.setdefault(place[stem_of(f.header)], []).append(typed)
            header_of[typed] = f.header
        members.setdefault(typed, []).append(written)
        placed[f.name] = (typed, written)
    for typed, cname in enum_types.items():
        if typed not in members:
            groups.setdefault(place[stem_of(api.enums[cname].header)], []).append(typed)
    class_docs = binding.class_docs()
    shared(api)  # each call a worked line names exists
    lines = ['# libwgf', '',
             '> libwgf is a C framework for games, natively and on the web. This is its JS binding\'s typed layer, '
             '`wgf-typed.js` (`import { Sprite, Texture, Window, attach } from "./wgf-typed.js";`), with TypeScript\'s '
             'declarations beside it: each handle is an object, its calls its methods (`sprite.setPosition(x, y, z)`), a '
             'create a static (`Texture.create(path)`, `Sprite.create(texture)`), an actor\'s kind a subclass of `Actor`, '
             'and a component a facet on every actor (`actor.collider.setRadius(8)`); each header\'s other calls are an '
             'object of its own (`Window.setTitle`, `Keyboard.isDown`), and each enum an object of its values '
             '(`KeyboardKey.SPACE`). A handle that isn\'t there is null. An application creates the web host (`createWgfHost` from '
             '`./wgf-host.js`), attaches the binding to it (`attach(host)`), and starts with '
             '`App.run(init, tick, frame, shutdown)`.', '',
             'This is the index: what libwgf has, by what a game does with it. Look here before writing something a '
             'game usually needs; it is likely a call. Each line names a type, links its page (every call there with '
             'its doc comment), and states what it is for. A type has more than its line states: for what isn\'t '
             'named here, search the full file for the word (pausing is the loop\'s, a point on the screen a '
             'layer\'s). The names are the C calls\' own (`wgf_sprite_set_texture` is '
             '`sprite.setTexture`, `wgf_texture_create` is `Texture.create`).', '']
    if guide_link:
        lines.append(f'- [The guides]({guide_link}): starting a game, the `wgf` tool, behaviors, scene files, autopilot '
                     'files, and a release, in one file.')
    if full_link:
        lines.append(f'- [Everything]({full_link}): this index, the guides, and every type\'s calls with their '
                     'comments, in one file.')
    if c_link:
        lines.append(f'- [The same index for C]({c_link}): a line a header, the calls by their C names.')
    lines.append(f'- [The JS binding]({readme_link}): creating the host and attaching to it, `App.run`, a behavior (a '
                 'class extending `Behavior` on an actor), vectors filled in place, and what a release trims.')
    lines += ['', '## How do I...', '']
    for task, how, example in HOW:
        types = []
        for call in how_calls(how):  # each call by its name in the typed layer, its type linked once
            typed, written = placed[call]
            how = how.replace(f'`{call}`', f'`{written}`')
            if typed not in types:
                types.append(typed)
        links = ', '.join(f'[{t}]({type_link(t)})' for t in types)
        shown = f' Example: [{example}]({example_link(example)}).' if example else ''
        lines.append(f'- **{task}**: {how}. {links}.{shown}')
    for at, (title, _) in enumerate(TASKS):
        if at not in groups:
            continue
        lines += ['', f'## {title}', '']
        said, enums = set(), []
        for typed in sorted(groups[at]):
            if typed in enum_types:
                enums.append(typed)
                continue
            stem, own = stem_of(header_of[typed]), class_docs.get(typed) or ''
            # the type its header is named for: what the header is for, where it states so
            line = purpose(typed, '', leads.get(header_of[typed], []), stem) if typed.lower() == stem.replace('_', '') \
                else ''
            line = line or purpose(typed, own, leads.get(header_of[typed], []), stem)
            calls = listed(members.get(typed, []))
            line = line if line and line not in said else f'Calls: {calls}.'
            said.add(line)
            lines.append(f'- [{typed}]({type_link(typed)}): {line}')
        if enums:
            lines.append('- Enums: ' + ', '.join(f'[{t}]({type_link(t)})' for t in enums) + '.')
    if js_example_link:
        lines += ['', '## Examples, in JS', '']
        if feature_link:
            lines.append(f'- [the feature test]({feature_link}): every call made at least once: search it for a '
                         'call to see it made.')
        for example in sorted(p for p in (root / 'examples' / 'js').iterdir() if (p / 'main.js').exists()):
            line = first_sentence(js_example_doc(example / 'main.js'))
            lines.append(f'- [{example.name}]({js_example_link(example.name)}): {line}')
    lines += ['', '## Examples, in C (the same calls, under their C names)', '']
    for example in sorted(p for p in (root / 'examples' / 'c').iterdir() if (p / 'main.c').exists()):
        lines.append(f'- [{example.name}]({example_link(example.name)}): {first_sentence(example_doc(example / "main.c"))}')
    return '\n'.join(lines) + '\n'


GUIDES = [  # the medium file: (the file, a section's heading or None for the whole file, its title there)
    ('bindings/js/README.md', None, 'The JS binding: the host, the typed layer, behaviors, a release'),
    ('templates/js/README.md', None, 'A game\'s folder, as `wgf new` creates it'),
    ('docs/BUILDING.md', 'Games: the `wgf` tool', 'The `wgf` tool, autopilot files, and scene files')]


def section(text, heading):
    """A Markdown file's `## heading` section, its subsections with it, without the heading's
    line; None where the file doesn't have it."""
    lines, out, inside, fenced = text.splitlines(), [], False, False
    for line in lines:
        if line.startswith('```'):
            fenced = not fenced
        if not fenced and line.startswith('## '):
            if inside:
                break
            inside = line[3:].strip() == heading
            continue
        if inside:
            out.append(line)
    return '\n'.join(out).strip() if inside or out else None


FORMATS = [  # what staging writes to docs/: (its file, the file cut from, a `### ` section there, its title)
    ('scene-files.md', 'docs/BUILDING.md', 'Scene files', 'Scene files: the `wgf-scene` format'),
    ('autopilot-files.md', 'docs/BUILDING.md', 'Autopilot files', 'Autopilot files: the `wgf-autopilot` format'),
    ('blender-addon.md', 'docs/BUILDING.md', 'The Blender add-on', 'The Blender add-on')]


def subsection(text, heading):
    """A Markdown file's `### heading` section, to the next heading of its level or above,
    without the heading's line; None where the file doesn't have it."""
    out, inside, fenced = [], False, False
    for line in text.splitlines():
        if line.startswith('```'):
            fenced = not fenced
        if not fenced and line.startswith(('### ', '## ', '# ')):
            if inside:
                break
            inside = line.startswith('### ') and line[4:].strip() == heading
            continue
        if inside:
            out.append(line)
    return '\n'.join(out).strip() if inside or out else None


def formats(version, root=ROOT):
    """The guides to libwgf's file formats, which are the same in every language a game is
    written in: {file name: its text}, each a section cut whole from libwgf's docs (FORMATS), for
    the staged tree's docs/, where a binding outside libwgf reads them at the version it is
    pinned to. Fails naming a file or a section that is gone."""
    out = {}
    for name, file, heading, title in FORMATS:
        path = root / file
        text = subsection(path.read_text(encoding='utf-8'), heading) if path.exists() else None
        if text is None:
            raise SystemExit(f'llms.py: FORMATS names "{heading}" in {file}, which doesn\'t have that section')
        out[name] = (f'# {title}\n\nFrom libwgf {version}\'s `{file}`, "{heading}", as it is there: a file it names '
                     f'(a tool, another doc) is libwgf\'s repository\'s.\n\n{text}\n')
    return out


def deeper(text):
    """Markdown whose headings are each a level deeper, outside its code blocks: a file's `#`
    becomes `##` under the guides' own title."""
    out, fenced = [], False
    for line in text.splitlines():
        if line.startswith('```'):
            fenced = not fenced
        out.append('#' + line if not fenced and line.startswith('#') else line)
    return '\n'.join(out)


def guides(root=ROOT):
    """The medium file's text: the guides a game's developer reads (GUIDES), whole, without the
    reference. Fails naming a file or a section that is gone."""
    parts = ['# libwgf: the guides', '',
             '> How a game on libwgf is started, written, checked, and released, from libwgf\'s own docs: the JS '
             'binding, a game\'s folder, the `wgf` tool, autopilot files, and the scene file format. What libwgf '
             'has, a line a type, is the index (llms.txt); every call with its comment is the full file '
             '(llms-full.txt).']
    for file, heading, title in GUIDES:
        path = root / file
        if not path.exists():
            raise SystemExit(f'llms.py: GUIDES names {file}, which is gone')
        text = path.read_text(encoding='utf-8')
        if heading is not None:
            text = section(text, heading)
            if text is None:
                raise SystemExit(f'llms.py: GUIDES names "{heading}" in {file}, which doesn\'t have that section')
        else:
            text = '\n'.join(line for line in text.splitlines() if not line.startswith('# ')).strip()  # its own title
        parts += ['', f'## {title}', '', f'From `{file}`.', '', deeper(text) if heading is None else text]
    return '\n'.join(parts) + '\n'


def index_c(api, header_link, example_link, root=ROOT):
    """The index for C: a line a public header, by what a game does with it (TASKS), its link
    and what it is for, under the worked lines (HOW), then a line a C example.
    header_link(file name) and example_link(name) provide the links."""
    data = shared(api)
    lines = ['# libwgf', '',
             '> libwgf is a C framework for games, natively and on the web. An application includes the headers it uses '
             '(`#include "wgf_app.h"`), and starts with `wgf_app_run(init, tick, frame, shutdown, user)`. A handle is '
             'an integer typed by its kind (`wgf_actor_t`, `wgf_texture_t`); 0 is none.', '',
             'This is the index: what libwgf has, by what a game does with it. Look here before writing something a '
             'game usually needs; it is likely a call. Each line names a header, links it (every call there with its '
             'comment above it), and states what it is for. A header has more than its line states: for what '
             'isn\'t named here, search the headers for the word (pausing is the loop\'s, a point on the screen a '
             'layer\'s).', '', '## How do I...', '']
    for entry in data['how']:
        shown = f' Example: [{entry["example"]}]({example_link(entry["example"])}).' if entry['example'] else ''
        lines.append(f'- **{entry["task"]}**: {entry["how"]}.{shown}')
    for title in data['groups']:
        lines += ['', f'## {title}', '']
        for header in sorted((h for h in api.headers if data['headers'][h]['group'] == title),
                             key=lambda h: Path(h).name):
            name, line = Path(header).name, data['headers'][header]['purpose']
            lines.append(f'- [{name}]({header_link(name)}): {line}' if line else f'- [{name}]({header_link(name)})')
    lines += ['', '## Examples', '']
    for example in sorted(p for p in (root / 'examples' / 'c').iterdir() if (p / 'main.c').exists()):
        lines.append(f'- [{example.name}]({example_link(example.name)}): {first_sentence(example_doc(example / "main.c"))}')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('llms.py: a module the other tools import: there isn\'t anything to run')
