#!/usr/bin/env python3
"""Check the public API's shape against the rules in docs/CONVENTIONS.md.

    tools/check_api.py [--self-test]

Reads every public header (libwgf/<layer>/include/*.h) through clang, all of them in one
parse (tools/headers.py), and checks each exported function -- the ones a binding calls:

  name        wgf_<section>_<action>, and is marked WGF_API (exported). A layer
              (math, core, platform, gfx, app...) isn't a section: only the runtime's
              calls in wgf_app.h retain their layer's name. A _priv_ name isn't public
  types       parameters and the return are void, bool, numbers, enums, handles,
              math values (returned by value, never accepted), or const char *; a
              handle is its kind's type (a typedef of wgf_handle_t), but in the
              calls ANY_HANDLE lists; a const unsigned char * is a
              byte span: a parameter followed by `int size`, or returned by a
              _get_data with a _get_data_size beside it; a pointer to a 32-bit number,
              float, int, or unsigned int, or a typedef of one (a handle, a color),
              is a caller-owned array: a parameter followed by `int count`
              (or `int <name>_count`, for a call accepting two). No other pointer, struct, function
              pointer, or `...`, but for the callbacks CALLBACKS_ALLOWED lists
  getters     every set_X has a get_X, is_X, or has_X, unless GETTERS_EXEMPT states why;
              a setter of several values has the getters GETTERS_PAIRED lists;
              a resource created from a file (wgf_X_create accepting `path`) has
              wgf_X_get_path, or wgf_resource_get_path serves it
  predicates  is_, has_, and can_ return bool
  prefixes    a call named for a kind of handle (wgf_<kind>_*), or for one of ACTOR_FACETS
              (a kind of actor, or a component or behavior an actor has), accepts that
              kind first among its handles -- an actor, for a facet -- or, if it doesn't accept
              one, returns one; MADE_FROM lists the calls that accept what they are made from
              (a sprite's texture). A name states what it acts on (CONVENTIONS.md,
              "Naming")
  lists       an entry in GETTERS_EXEMPT, GETTERS_PAIRED, CALLBACKS_ALLOWED, ANY_HANDLE, or MADE_FROM that
              doesn't name a public call fails, and so does an exempt setter with a getter,
              so the lists can't go stale
  macros      every macro a public header defines is WGF_ (or wgf_, for the log
              calls'): every application that includes the header receives the name

static inline functions are C conveniences a binding doesn't see (math's operations are
among them), so they aren't checked. clang comes with Emscripten:
$EMSDK, or the emcc on PATH, or a clang on PATH. Exits 77 (ctest's skip) when there isn't
one. --self-test checks the checker against a header that breaks every rule.
Standard library only.
"""
import argparse
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import headers  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SKIP = 77

# Setters without a getter on purpose, and why. A decision, not a backlog.
UI_OPEN_BOX = 'immediate mode: it describes the open box for this frame alone, and it isn\'t retained to read back'
GETTERS_EXEMPT = {
    'wgf_collider_set_mesh': 'a mesh has no settings of its own: wgf_collider_get_shape reads MESH',
    'wgf_vehicle_set_input': 'the driver\'s intent, a tick\'s: what it did is read back (speed, rpm, gear, slip)',
    'wgf_window_set_icon': 'pixels passed to the window or page, which doesn\'t retain them for reading back',
    'wgf_ui_set_width': UI_OPEN_BOX,
    'wgf_ui_set_height': UI_OPEN_BOX,
    'wgf_ui_set_padding': UI_OPEN_BOX,
    'wgf_ui_set_gap': UI_OPEN_BOX,
    'wgf_ui_set_align': UI_OPEN_BOX,
    'wgf_ui_set_stretch': UI_OPEN_BOX,
    'wgf_ui_set_position': UI_OPEN_BOX,
    'wgf_ui_set_pointer': 'a frame\'s input for the next target\'s UI, spent as it begins: what it pointed at is read '
                          'back from its widgets',
    'wgf_ui_set_color': UI_OPEN_BOX,
}

# The only functions that may accept callbacks, with the callback type and why: each
# may also accept the `void *user` passed back to them. A decision, not a backlog.
CALLBACKS_ALLOWED = {
    'wgf_app_run': ('wgf_app_callback_t', 'sokol_app owns the frame loop: on the web the browser runs it'),
    'wgf_app_start': ('wgf_app_callback_t', 'a headless run stepped by the application (wgf_app_step) calls them'),
}

# Setters that accept several values, and the one getter per value each pairs with.
GETTERS_PAIRED = {
    'wgf_actor_set_transform': ('wgf_actor_get_position', 'wgf_actor_get_rotation', 'wgf_actor_get_scale'),
    'wgf_texture_set_sampling': ('wgf_texture_get_wrap_u', 'wgf_texture_get_wrap_v', 'wgf_texture_get_filter'),
    'wgf_text_set_align': ('wgf_text_get_halign', 'wgf_text_get_valign'),
    'wgf_ui_set_text_align': ('wgf_ui_get_text_align_x', 'wgf_ui_get_text_align_y'),
    'wgf_vehicle_set_wheels': ('wgf_vehicle_get_wheel_count', 'wgf_vehicle_get_wheel'),
    'wgf_vehicle_set_gears': ('wgf_vehicle_get_gear_count', 'wgf_vehicle_get_gear_ratio'),
    'wgf_shape2d_set_rectangle': ('wgf_shape2d_get_shape', 'wgf_shape2d_get_size'),
    'wgf_shape2d_set_circle': ('wgf_shape2d_get_shape', 'wgf_shape2d_get_radius'),
    'wgf_shape2d_set_line': ('wgf_shape2d_get_shape', 'wgf_shape2d_get_line_start', 'wgf_shape2d_get_line_end'),
    'wgf_shape2d_set_polygon': ('wgf_shape2d_get_shape', 'wgf_shape2d_get_point_count', 'wgf_shape2d_get_points'),
    'wgf_collider_set_rectangle': ('wgf_collider_get_shape', 'wgf_collider_get_size'),
    'wgf_arcade2d_set_grid': ('wgf_arcade2d_get_grid_cell',),
    'wgf_arcade2d_set_grid_from_layer': ('wgf_arcade2d_get_grid_cell',),
    'wgf_arcade3d_set_grid': ('wgf_arcade3d_get_grid_cell',),
    'wgf_arcade3d_set_grid_from_heights': ('wgf_arcade3d_get_grid_cell',),
    'wgf_tilemap_layer_set_cell': ('wgf_tilemap_layer_get_cell', 'wgf_tilemap_layer_get_cell_flips'),
    'wgf_collider_set_polygon': ('wgf_collider_get_shape', 'wgf_collider_get_points'),
    'wgf_collider_set_segment': ('wgf_collider_get_shape', 'wgf_collider_get_points'),
    'wgf_emitter2d_set_frames': ('wgf_emitter2d_get_frame_columns', 'wgf_emitter2d_get_frame_rows', 'wgf_emitter2d_get_frame_count',
                          'wgf_emitter2d_get_frame_rate'),
    'wgf_emitter2d_set_size': ('wgf_emitter2d_get_size_key_value', 'wgf_emitter2d_get_size_variance'),
    'wgf_emitter2d_set_color': ('wgf_emitter2d_get_color_key_value',),
    'wgf_emitter3d_set_frames': ('wgf_emitter3d_get_frame_columns', 'wgf_emitter3d_get_frame_rows', 'wgf_emitter3d_get_frame_count',
                          'wgf_emitter3d_get_frame_rate'),
    'wgf_emitter3d_set_size': ('wgf_emitter3d_get_size_key_value', 'wgf_emitter3d_get_size_variance'),
    'wgf_emitter3d_set_color': ('wgf_emitter3d_get_color_key_value',),
    'wgf_decal3d_set_emissive': ('wgf_decal3d_get_emissive_color', 'wgf_decal3d_get_emissive_intensity'),
    'wgf_trail3d_set_edge': ('wgf_trail3d_get_edge_start', 'wgf_trail3d_get_edge_end'),
    'wgf_trail3d_set_color': ('wgf_trail3d_get_start_color', 'wgf_trail3d_get_end_color'),
    'wgf_shape3d_set_cube': ('wgf_shape3d_get_shape', 'wgf_shape3d_get_size'),
    'wgf_shape3d_set_sphere': ('wgf_shape3d_get_shape', 'wgf_shape3d_get_radius'),
    'wgf_shape3d_set_rectangle': ('wgf_shape3d_get_shape', 'wgf_shape3d_get_size'),
    'wgf_shape3d_set_circle': ('wgf_shape3d_get_shape', 'wgf_shape3d_get_radius'),
    'wgf_shape3d_set_line': ('wgf_shape3d_get_shape', 'wgf_shape3d_get_line_start', 'wgf_shape3d_get_line_end'),
    'wgf_shape3d_set_line_strip': ('wgf_shape3d_get_shape', 'wgf_shape3d_get_point_count', 'wgf_shape3d_get_points'),
    'wgf_material_set_alpha_mode': ('wgf_material_get_alpha_mode', 'wgf_material_get_alpha_cutoff'),
    'wgf_layer3d_set_ambient': ('wgf_layer3d_get_ambient_color', 'wgf_layer3d_get_ambient_intensity'),
    'wgf_layer3d_set_tonemap': ('wgf_layer3d_get_tonemap', 'wgf_layer3d_get_exposure'),
    'wgf_layer3d_set_linear_fog': ('wgf_layer3d_get_linear_fog_color', 'wgf_layer3d_get_linear_fog_start',
                                   'wgf_layer3d_get_linear_fog_end'),
    'wgf_layer3d_set_exponential_fog': ('wgf_layer3d_get_exponential_fog_color',
                                        'wgf_layer3d_get_exponential_fog_density'),
    'wgf_layer3d_set_floor_fog': ('wgf_layer3d_get_floor_fog_color', 'wgf_layer3d_get_floor_fog_density',
                                  'wgf_layer3d_get_floor_fog_height', 'wgf_layer3d_get_floor_fog_falloff'),
    'wgf_material_set_texture_sampling': ('wgf_material_get_texture_wrap_u', 'wgf_material_get_texture_wrap_v',
                                          'wgf_material_get_texture_filter'),
    'wgf_debug_set_fps_style': ('wgf_debug_get_fps_font', 'wgf_debug_get_fps_position', 'wgf_debug_get_fps_size',
                                'wgf_debug_get_fps_color'),
}

# Calls that accept or return a handle of any kind, as bare wgf_handle_t, and why; every
# other handle is its kind's type (wgf_texture_t). A decision, not a backlog.
ANY_HANDLE = {
    'wgf_handle_get_kind_name': 'names the kind of any handle',
    'wgf_handle_is_alive': 'reports whether any handle is alive',
    'wgf_resource_get_status': 'every resource kind shares it',
    'wgf_resource_get_path': 'every resource kind shares it',
    'wgf_resource_release': 'every resource kind shares it',
    'wgf_resource_set_owner': 'the owner is an actor, which core, below gfx, does not name',
    'wgf_resource_get_owner': 'the owner is an actor, which core, below gfx, does not name',
}

# The resource kinds' types (wgf_resource.h): a call that returns one and is named _create returns
# a new reference, and is marked WGF_API_CREATE (the resource owner's; libwgf's own code calls its
# private function). A new resource kind's type is added here.
RESOURCE_TYPES = {'wgf_sound_t', 'wgf_scene_file_t', 'wgf_environment_t', 'wgf_tilemap_t', 'wgf_mesh_t',
                  'wgf_material_t', 'wgf_sheet_t', 'wgf_shader_t', 'wgf_cubemap_t', 'wgf_texture_t', 'wgf_image_t',
                  'wgf_font_t', 'wgf_document_t', 'wgf_text_buffer_t', 'wgf_blend_space_t', 'wgf_navmesh_t'}

# Sections named for what an actor is, or has, whose calls accept the actor: wgf_sprite_*
# on a sprite, wgf_motion_* on an actor with motion, wgf_layer2d_* on a 2D layer.
ACTOR_FACETS = ('sprite', 'text', 'shape2d', 'shape3d', 'emitter2d', 'model', 'light', 'camera2d', 'camera3d',
                'clip2d', 'collider', 'motion', 'bounds', 'lifetime', 'behavior', 'layer2d', 'layer3d', 'body', 'vehicle',
                'tilemap_layer', 'nav_agent', 'trail3d', 'decal3d', 'light_volume')

# Sections whose names begin with their layer's, each with why; every other section doesn't name its
# layer (CONVENTIONS.md, "Naming"). A decision, not a backlog.
LAYER_NAMED = {
    'nav_agent': 'an agent alone doesn\'t state of what: a navmesh\'s agent, the nav layer\'s other section',
}

# The calls that accept what they are made from, before what they act on: their first handle
# isn't their prefix's kind. A new one is listed here with what it is made from.
MADE_FROM = {
    'wgf_sprite_create': 'a sprite is made from its texture',
    'wgf_sprite_batch_create': 'a sprite batch is made from its texture',
    'wgf_decal3d_create': 'a decal is made from its picture',
    'wgf_sheet_create_grid': 'a sprite sheet is made from its texture',
    'wgf_tween_move': 'a tween is made from the actor it moves',
    'wgf_tween_rotate': 'a tween is made from the actor it turns',
    'wgf_tween_scale': 'a tween is made from the actor it scales',
    'wgf_text_create': 'a text is made from its font',
    'wgf_model_create': 'a model is made from its mesh',
    'wgf_voice_create': 'a voice is made from its sound',
    'wgf_material_create_custom': 'a custom material is made from its shader',
    'wgf_image_create_from_read': 'an image is made from a texture\'s read',
    'wgf_texture_create_from_image': 'a texture is made from its image',
    'wgf_effect_create_filter': 'an effect is made on the bus it is heard on',
    'wgf_effect_create_delay': 'an effect is made on the bus it is heard on',
    'wgf_effect_create_reverb': 'an effect is made on the bus it is heard on',
}

# Math values a public call may return by value: their layout can never change. None is
# ever a parameter: a setter accepts its components (docs/HISTORY.md, "Math values are
# returned, never taken").
# Verbs a queue's call is not named with: it pops (CONVENTIONS.md, "Shape of calls").
QUEUE_VERBS_REFUSED = ('take', 'drain', 'poll')

MATH_VALUES = {'wgf_vec2_t', 'wgf_vec3_t', 'wgf_vec4_t', 'wgf_quat_t', 'wgf_mat4_t'}

NUMBERS = {'_Bool', 'bool', 'char', 'signed char', 'unsigned char', 'short', 'unsigned short', 'int',
           'unsigned int', 'long', 'unsigned long', 'long long', 'unsigned long long', 'float', 'double'}


def classify(written, canonical, handles):
    """'math', 'handle', 'any-handle', 'value', 'text', 'span', or None (not allowed).
    `handles` is every handle type: a typedef of wgf_handle_t."""
    plain_written = written.replace('const ', '').strip()
    if plain_written in MATH_VALUES:
        return 'math'
    if plain_written == 'wgf_handle_t':
        return 'any-handle'
    if plain_written in handles:
        return 'handle'
    plain = canonical.replace('const ', '').strip()
    if plain == 'void' or plain in NUMBERS or plain.startswith('enum '):
        return 'value'
    if canonical.replace(' ', '') == 'constchar*':
        return 'text'
    if canonical.replace(' ', '') == 'constunsignedchar*':
        return 'span'
    if written.count('*') == 1 and written.endswith('*'):
        # a 32-bit number, by what the element is through its typedefs (wgf_api.h asserts the widths);
        # clang reports a pointer's type as written, so the element's typedefs are followed here
        element = written[:-1].replace('const ', '').strip()
        while element in TYPEDEFS:
            element = TYPEDEFS[element]
        if element in ('float', 'int', 'unsigned int'):
            return 'array'
    return None


def check_function(fn, errors, callbacks, handles, any_handle):
    name = fn.name
    where = f'{fn.header}: {name}'
    layer = fn.header.split('/')[1]  # libwgf/<layer>/include/...: headers.LAYER_ROOT, then the layer
    if not name.startswith('wgf_'):
        errors.append(f'{where}: a public function is named wgf_<section>_<action>')
    elif (name.startswith(f'wgf_{layer}_') and not fn.header.endswith(f'/wgf_{layer}.h') and
          not any(name.startswith(f'wgf_{section}_') and fn.header.endswith(f'/wgf_{section}.h')
                  for section in LAYER_NAMED)):
        errors.append(f'{where}: a public function is named wgf_<section>_<action>; {layer} is a layer, '
                      'not a section')
    if '_priv_' in name:
        errors.append(f'{where}: a private name (_priv_) in a public header')
    for verb in QUEUE_VERBS_REFUSED:
        if f'_{verb}_' in name:
            errors.append(f'{where}: a queue\'s items are peeked (peek_) or popped (pop_), not {verb}_ '
                          '(CONVENTIONS.md, "Values are got and set; a queue\'s items are peeked and popped")')
    fills = any(classify(p.type, p.canonical, handles) == 'array' and not p.canonical.startswith('const ')
                for p in fn.params)
    if name.endswith('_events') and fills and '_peek_' not in name and '_pop_' not in name:
        errors.append(f'{where}: a call that fills an array of a queue\'s events is peek_ (they stay) or pop_ '
                      '(they go) (CONVENTIONS.md, "Values are got and set; a queue\'s items are peeked and popped")')
    if not fn.exported:
        errors.append(f'{where}: not marked WGF_API, so it is not exported')
    creates = fn.returns in RESOURCE_TYPES and '_create' in name
    if creates and not fn.creates:
        errors.append(f'{where}: returns a new reference to a resource, so it is marked WGF_API_CREATE, and is the '
                      'shell of a private function (wgf_api.h)')
    if fn.creates and not creates:
        errors.append(f'{where}: marked WGF_API_CREATE, but it is not a resource kind\'s _create (RESOURCE_TYPES)')
    if fn.variadic:
        errors.append(f'{where}: takes "...": a binding can\'t pass it; accept finished text')
    if fn.returns_canonical is None:
        errors.append(f'{where}: returns a function pointer')
    else:
        kind = classify(fn.returns, fn.returns_canonical, handles)
        if kind == 'any-handle' and name not in any_handle:
            errors.append(f'{where}: returns wgf_handle_t: a handle is its kind\'s type (wgf_<kind>_t), '
                          'unless ANY_HANDLE states why')
        if kind is None or kind == 'array':
            errors.append(f'{where}: returns {fn.returns}, which the hard rule doesn\'t allow')
        elif kind == 'span' and not name.endswith('_get_data'):
            errors.append(f'{where}: returns bytes, which only a _get_data with a _get_data_size may')
    for i, param in enumerate(fn.params):
        kind = classify(param.type, param.canonical, handles)
        pname = param.name or f'#{i + 1}'
        if name in callbacks and param.type in (callbacks[name][0], 'void *'):
            continue
        if kind == 'math':
            errors.append(f'{where}: parameter {pname} is {param.type}: a math value is only returned; '
                          'accept its components')
        elif kind == 'any-handle' and name not in any_handle:
            errors.append(f'{where}: parameter {pname} is wgf_handle_t: a handle is its kind\'s type '
                          '(wgf_<kind>_t), unless ANY_HANDLE states why')
        if kind is None:
            errors.append(f'{where}: parameter {pname} is {param.type}, which the hard rule doesn\'t allow')
        elif kind == 'span':
            following = fn.params[i + 1] if i + 1 < len(fn.params) else None
            if following is None or following.canonical.replace('const ', '') != 'int' or following.name != 'size':
                errors.append(f'{where}: byte span {pname} must be followed by `int size`')
        elif kind == 'array':
            following = fn.params[i + 1] if i + 1 < len(fn.params) else None
            if following is None or following.canonical.replace('const ', '') != 'int' or \
                    not (following.name == 'count' or following.name.endswith('_count')):
                errors.append(f'{where}: array {pname} must be followed by `int count` (or `int <name>_count`)')


def check_prefix(fn, errors, handles, made_from, facets=ACTOR_FACETS):
    """A call named for a kind, or an actor's facet, acts on that kind: its first handle
    parameter, or without one the handle it returns, is of that kind (an actor, for a facet),
    unless MADE_FROM lists it."""
    kinds = {h[len('wgf_'):-len('_t')] for h in handles} - {'handle'}
    prefix = next((k for k in sorted(kinds | set(facets), key=len, reverse=True) if fn.name.startswith(f'wgf_{k}_')),
                  None)
    if prefix is None or fn.name in made_from:
        return
    def kind_of(ctype):
        base = ctype.replace('const ', '').replace('*', '').strip()
        return base[len('wgf_'):-len('_t')] if base in handles else None
    found = next((k for k in (kind_of(p.type) for p in fn.params) if k is not None), None)
    what = 'takes'
    if found is None:
        found, what = kind_of(fn.returns), 'returns'
    if found is None or found == 'handle' or found == prefix or (prefix in facets and found == 'actor'):
        return
    expected = 'an actor (wgf_actor_t)' if prefix in facets else f'wgf_{prefix}_t'
    errors.append(f'{fn.header}: {fn.name}: named for {prefix}, it {what} wgf_{found}_t first: a call accepts what '
                  f'its name states, {expected}; rename it for what it acts on, or list it in MADE_FROM with why')


def check_functions(functions, errors, exempt, paired):
    for name, fn in sorted(functions.items()):
        for verb in ('is', 'has', 'can'):
            if f'_{verb}_' in name and fn.returns_canonical not in ('_Bool', 'bool'):
                errors.append(f'{name}: a predicate ({verb}_) returns bool')
        if name in paired:
            for getter in paired[name]:
                if getter not in functions:
                    errors.append(f'{name}: GETTERS_PAIRED lists {getter}, which a public header doesn\'t declare')
        elif '_set_' in name:
            head, value = name.rsplit('_set_', 1)
            getters = [f'{head}_get_{value}', f'{head}_is_{value}', f'{head}_has_{value}']
            if not any(g in functions for g in getters) and name not in exempt:
                errors.append(f'{name}: no {getters[0]} (or is_/has_); add one, or list it in '
                              'GETTERS_EXEMPT with the reason')
            elif name in exempt and any(g in functions for g in getters):
                errors.append(f'{name}: listed in GETTERS_EXEMPT, but it has a getter now; take it off')
        # a resource's path is wgf_resource_get_path's (wgf_resource.h), for every kind
        if name.endswith('_create') and any(p.name == 'path' for p in fn.params) and \
                name[:-len('_create')] + '_get_path' not in functions and 'wgf_resource_get_path' not in functions:
            errors.append(f'{name}: made from a file, without a {name[:-len("_create")]}_get_path '
                          '(or wgf_resource_get_path) beside it')
        if name.endswith('_get_data') and name + '_size' not in functions:
            errors.append(f'{name}: returns bytes with no {name}_size beside it')


def check_lists(functions, errors, exempt, paired, callbacks, any_handle, made_from):
    """A list entry that doesn't name a public call fails, so the lists can't go stale."""
    for list_name, entries in (('GETTERS_EXEMPT', exempt), ('GETTERS_PAIRED', paired),
                               ('CALLBACKS_ALLOWED', callbacks), ('ANY_HANDLE', any_handle),
                               ('MADE_FROM', made_from)):
        for name in sorted(set(entries) - set(functions)):
            errors.append(f'{name}: listed in {list_name}, but no public header declares it; take it off')


def check_macros(api, errors):
    """Every macro a public header defines is a libwgf name: every application that includes
    the header receives it."""
    for name, (_, header) in sorted(api.defines.items()):
        if not name.startswith('WGF_'):
            errors.append(f'{header}: {name}: a public macro is WGF_<SECTION>_*')
    for name, header in sorted(api.macros.items()):
        if not name.lower().startswith('wgf_'):
            errors.append(f'{header}: {name}: a public macro is wgf_ or WGF_')


def check_enums(api, functions, errors):
    """An enum is named by a typedef, or its values reach no binding (libwgf-api.json doesn't
    carry them). One whose values are combined is named *_flag_t, which libwgf-api.json states
    as "flags" for a binding to emit as values that combine: each value is 0 or one bit. A call
    accepts or returns them as an unsigned int, a parameter named flags or a call named
    *_get_flags: a combination isn't one of the enum's values, so the enum isn't the type."""
    for header, first in sorted(api.loose_enums):
        errors.append(f'{header}: the enum of {first}: an enum is a typedef (typedef enum wgf_x_t {{ ... }} wgf_x_t), '
                      'or its values reach no binding')
    for name, enum in sorted(api.enums.items()):
        if not name.endswith('_flag_t'):
            continue
        for value_name, value in enum.values.items():
            if value < 0 or value & (value - 1):
                errors.append(f'{enum.header}: {value_name}: a *_flag_t enum\'s value is 0 or one bit, as they are '
                              'combined')
    for name, fn in sorted(functions.items()):
        for param in fn.params:
            if param.name == 'flags' and param.canonical != 'unsigned int':
                errors.append(f'{name}: parameter flags: flags are accepted as an unsigned int')
            elif _names_flag_enum(param.type):
                errors.append(f'{name}: parameter {param.name}: flags are accepted as an unsigned int named flags, '
                              'not as the enum')
        if _names_flag_enum(fn.returns):
            errors.append(f'{name}: flags are returned as an unsigned int, not as the enum')
        elif name.endswith('_get_flags') and fn.returns_canonical != 'unsigned int':
            errors.append(f'{name}: flags are returned as an unsigned int')


def _names_flag_enum(spelling):
    return spelling.replace('const ', '').replace('enum ', '').strip().endswith('_flag_t')


# Every typedef the headers declare (name -> what it names), and <stdint.h>'s 32-bit ones,
# so an array's element is known through them: check_tree sets the headers'.
TYPEDEFS = {}
STDINT = {'uint32_t': 'unsigned int', 'int32_t': 'int'}


def handle_types(api):
    """Every handle type: a typedef of wgf_handle_t."""
    return {name for name, (spelling, _) in api.typedefs.items() if spelling == 'wgf_handle_t'}


def check_tree(root, exempt=None, paired=None, callbacks=None, any_handle=None, made_from=None):
    """Every rule broken in the public headers under `root`, and the public functions,
    or None when there isn't a clang."""
    exempt = GETTERS_EXEMPT if exempt is None else exempt
    paired = GETTERS_PAIRED if paired is None else paired
    callbacks = CALLBACKS_ALLOWED if callbacks is None else callbacks
    any_handle = ANY_HANDLE if any_handle is None else any_handle
    made_from = MADE_FROM if made_from is None else made_from
    api = headers.read(root)
    if api is None:
        return None
    errors = []
    # static inline functions are C sugar a binding doesn't see
    functions = {name: fn for name, fn in api.functions.items() if not fn.static}
    handles = handle_types(api)
    TYPEDEFS.clear()
    TYPEDEFS.update(STDINT)
    TYPEDEFS.update({name: target for name, (target, _) in api.typedefs.items()})
    for fn in functions.values():
        check_function(fn, errors, callbacks, handles, any_handle)
        check_prefix(fn, errors, handles, made_from)
    check_functions(functions, errors, exempt, paired)
    check_lists(functions, errors, exempt, paired, callbacks, any_handle, made_from)
    check_macros(api, errors)
    check_enums(api, functions, errors)
    return errors, functions


BAD_HEADER = r'''
#ifndef WGF_BAD_H
#define WGF_BAD_H
#include <stdbool.h>
#include "wgf.h"
#include "wgf_handle.h"
#include "wgf_quat.h"
#include "wgf_vec2.h"
typedef struct wgf_bad_record_t { int a; } wgf_bad_record_t;
typedef void (*wgf_bad_fn)(void *user);
typedef wgf_handle_t wgf_good_t;
typedef wgf_handle_t wgf_tool_t;
WGF_API void wgf_good_mend(wgf_good_t good, wgf_tool_t tool);
typedef wgf_handle_t wgf_widget_t;
WGF_API void wgf_widget_takes_tool(wgf_tool_t tool);
WGF_API wgf_tool_t wgf_widget_makes_tool(void);
WGF_API wgf_good_t wgf_good_make(wgf_tool_t tool);
WGF_API void bad_unprefixed(void);
void wgf_bad_not_exported(void);
WGF_API void wgf_bad_printf(const char *format, ...);
WGF_API void wgf_bad_struct_pointer(wgf_bad_record_t *record);
WGF_API wgf_bad_record_t wgf_bad_record(void);
WGF_API void wgf_bad_callback(wgf_bad_fn fn, void *user);
WGF_API int wgf_bad_take_events(int *out, int count);
WGF_API int wgf_bad_get_events(int *out, int count);
WGF_API int wgf_good_peek_events(int *out, int count);
WGF_API void wgf_bad_span(const unsigned char *data, unsigned size);
WGF_API const unsigned char *wgf_bad_bytes(void);
WGF_API const unsigned char *wgf_bad_lonely_get_data(void);
WGF_API void wgf_bad_set_speed(float speed);
WGF_API int wgf_bad_is_ready(void);
WGF_API void wgf_bad_vec_pointer(wgf_vec3_t *v);
WGF_API wgf_good_t wgf_bad_create(const char *path);
WGF_API wgf_good_t wgf_good_create(const char *path);
WGF_API const char *wgf_good_get_path(wgf_good_t good);
WGF_API void wgf_good_span(const unsigned char *data, int size);
WGF_API bool wgf_good_set_position(float x, float y, float z);
WGF_API wgf_vec3_t wgf_good_get_position(void);
WGF_API wgf_quat_t wgf_bad_rotation(wgf_quat_t a, const wgf_vec2_t b);
WGF_API wgf_handle_t wgf_bad_any_create(void);
WGF_API void wgf_bad_any_use(wgf_handle_t thing);
WGF_API void wgf_good_any_use(wgf_handle_t thing);
WGF_API int wgf_good_fill(const wgf_good_t *goods, int count, float *out_xy, int out_count);
WGF_API int wgf_good_read(const float *values, int count);
WGF_API void wgf_bad_array(const float *values, int n);
WGF_API void wgf_bad_array_alone(int *values);
WGF_API float *wgf_bad_array_return(void);
WGF_API void wgf_bad_double_array(const double *values, int count);
WGF_API void wgf_bad_bool_array(const bool *flags, int count);
WGF_API void wgf_bad_byte_array(const signed char *values, int count);
WGF_API void wgf_good_set_volume(float volume);
WGF_API void wgf_core_bad_layer_name(void);
WGF_API float wgf_good_get_volume(void);
WGF_API bool wgf_good_is_open(void);
WGF_API void wgf_bad_priv_leak(void);
WGF_API void wgf_bad_set_loud(float loud);
WGF_API float wgf_bad_get_loud(void);
enum { WGF_BAD_LOOSE_A = 1, WGF_BAD_LOOSE_B = 2 };
typedef enum wgf_bad_mix_flag_t { WGF_BAD_MIX_FLAG_NONE = 0, WGF_BAD_MIX_FLAG_ONE = 1, WGF_BAD_MIX_FLAG_BOTH = 3 }
    wgf_bad_mix_flag_t;
typedef enum wgf_good_flag_t { WGF_GOOD_FLAG_NONE = 0, WGF_GOOD_FLAG_A = 1, WGF_GOOD_FLAG_B = 4 } wgf_good_flag_t;
WGF_API bool wgf_good_set_flags(unsigned int flags);
WGF_API unsigned int wgf_good_get_flags(void);
WGF_API bool wgf_bad_signed_set_flags(int flags);
WGF_API int wgf_bad_signed_get_flags(void);
WGF_API void wgf_bad_typed_open(wgf_good_flag_t how);
WGF_API wgf_good_flag_t wgf_bad_typed_current(void);
#define BAD_UNPREFIXED 1
#define bad_unprefixed_macro(x) (x)
#define WGF_GOOD_CONSTANT 2
static inline void wgf_good_sugar(const char *format, ...) { (void)format; }
#endif
'''

EXPECTED = ['bad_unprefixed: a public function is named', 'wgf_bad_not_exported: not marked WGF_API',
            'wgf_bad_take_events: a queue\'s items are peeked',
            'wgf_bad_get_events: a call that fills an array of a queue\'s events',
            'wgf_bad_printf: takes "..."', 'wgf_bad_struct_pointer: parameter record',
            'wgf_bad_record: returns', 'wgf_bad_callback: parameter fn',
            'wgf_bad_callback: parameter user', 'wgf_bad_span: byte span data',
            'wgf_bad_bytes: returns bytes', 'wgf_bad_lonely_get_data: returns bytes with no',
            'wgf_bad_set_speed: no wgf_bad_get_speed', 'wgf_bad_is_ready: a predicate',
            'wgf_bad_vec_pointer: parameter v', 'wgf_bad_create: made from a file', 'wgf_core_bad_layer_name: a public function is named',
            'wgf_bad_priv_leak: a private name', 'the enum of WGF_BAD_LOOSE_A: an enum is a typedef',
            'WGF_BAD_MIX_FLAG_BOTH: a *_flag_t enum\'s value is 0 or one bit', 
            'wgf_bad_signed_set_flags: parameter flags: flags are accepted as an unsigned int',
            'wgf_bad_signed_get_flags: flags are returned as an unsigned int',
            'wgf_bad_typed_open: parameter how: flags are accepted as an unsigned int named flags',
            'wgf_bad_typed_current: flags are returned as an unsigned int, not as the enum',
            'BAD_UNPREFIXED: a public macro', 'bad_unprefixed_macro: a public macro',
            'wgf_bad_set_loud: listed in GETTERS_EXEMPT, but it has a getter',
            'wgf_bad_gone_set_x: listed in GETTERS_EXEMPT, but no public header',
            'wgf_bad_gone_set_y: listed in GETTERS_PAIRED, but no public header',
            'wgf_bad_gone_run: listed in CALLBACKS_ALLOWED, but no public header',
            'wgf_bad_gone_any: listed in ANY_HANDLE, but no public header',
            'wgf_bad_rotation: parameter a is wgf_quat_t', 'wgf_bad_rotation: parameter b is const wgf_vec2_t',
            'wgf_bad_any_create: returns wgf_handle_t', 'wgf_bad_any_use: parameter thing is wgf_handle_t',
            'wgf_bad_array: array values must be followed by `int count`',
            'wgf_bad_array_alone: array values must be followed', 'wgf_bad_array_return: returns float *',
            'wgf_bad_double_array: parameter values is const double *',
            'wgf_bad_bool_array: parameter flags is const bool *',
            'wgf_bad_byte_array: parameter values is const signed char *',
            'wgf_widget_takes_tool: named for widget, it takes wgf_tool_t first',
            'wgf_widget_makes_tool: named for widget, it returns wgf_tool_t first',
            'wgf_bad_gone_made: listed in MADE_FROM, but no public header']

# The self-test's own lists: one entry each that doesn't name a call, and one exempt setter with a getter
SELF_TEST_EXEMPT = {'wgf_bad_set_loud': 'it has a getter', 'wgf_bad_gone_set_x': 'the call doesn\'t exist'}
SELF_TEST_PAIRED = {'wgf_bad_gone_set_y': ('wgf_bad_gone_get_y',)}
SELF_TEST_CALLBACKS = {'wgf_bad_gone_run': ('wgf_bad_fn', 'the call doesn\'t exist')}
SELF_TEST_ANY = {'wgf_good_any_use': 'takes any kind', 'wgf_bad_gone_any': 'the call doesn\'t exist'}
SELF_TEST_MADE = {'wgf_good_make': 'a good is made from a tool', 'wgf_bad_gone_made': 'the call doesn\'t exist'}


def self_test():
    """The checker against a header that breaks every rule: each break is caught, and
    what conforms to the rules isn't."""
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        (tree / 'libwgf' / 'core' / 'include').mkdir(parents=True)
        shutil.copytree(ROOT / 'include', tree / 'include')
        shutil.copy(ROOT / 'libwgf' / 'core' / 'include' / 'wgf.h', tree / 'libwgf' / 'core' / 'include')
        shutil.copy(ROOT / 'libwgf' / 'core' / 'include' / 'wgf_handle.h', tree / 'libwgf' / 'core' / 'include')
        shutil.copytree(ROOT / 'libwgf' / 'math' / 'include', tree / 'libwgf' / 'math' / 'include')
        (tree / 'libwgf' / 'core' / 'include' / 'wgf_bad.h').write_text(BAD_HEADER)
        errors, _ = check_tree(tree, SELF_TEST_EXEMPT, SELF_TEST_PAIRED, SELF_TEST_CALLBACKS, SELF_TEST_ANY,
                               SELF_TEST_MADE)
    errors = [e for e in errors if 'wgf_bad.h' in e or e.startswith('wgf_bad_') or e.startswith('wgf_core_bad_')]
    missed = [e for e in EXPECTED if not any(e in found for found in errors)]
    false = [e for e in errors if 'good' in e.split(':', 2)[1 if 'wgf_bad.h' in e else 0]]
    for e in missed:
        print(f'check_api self-test: missed: {e}')
    for e in false:
        print(f'check_api self-test: flagged a good one: {e}')
    if missed or false:
        return 1
    print(f'check_api self-test: all {len(EXPECTED)} kinds of break caught, the good ones not flagged')
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--self-test', action='store_true', help='check the checker against a header that breaks every rule')
    opts = parser.parse_args()
    if headers.find_clang()[0] is None:
        print('check_api: SKIPPING the public API check (no clang: none from Emscripten, $EMSDK, or PATH)')
        return SKIP
    if opts.self_test:
        return self_test()
    errors, functions = check_tree(ROOT)
    for e in errors:
        print(f'check_api: {e}')
    if errors:
        print(f'check_api: {len(errors)} broken rule(s) in {len(functions)} public functions')
        return 1
    print(f'check_api: {len(functions)} public functions conform to the rules')
    return 0


if __name__ == '__main__':
    sys.exit(main())
