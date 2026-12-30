"""The scene file beside a .glb (docs/BUILDING.md, "Scene files"): what glTF doesn't hold. It is a prefab of
the .glb with a block for each node that is hidden, collides, or has a behavior, and an actor of that prefab, so
the file is spawned as a level or its prefab as a piece of one. Its nodes, their paths and sizes, are read from
the .glb itself, so an object that a collection's instances repeat has its lines in each."""
import json
import os
import re
import struct
from dataclasses import dataclass, field

import bpy

from . import bodies, check, links

MARK = '# Written by libwgf\'s Blender add-on'
NAME_MOST, PATH_MOST, DEPTH_MOST = 63, 255, 31  # what a scene file's block accepts
BEHAVIOR = 'behavior'
UNFIT = f'is empty, is over {NAME_MOST} letters, or has a quote, a /, a \\, or a letter outside plain ones'


@dataclass
class Written:
    path: str = ''
    hidden: list = field(default_factory=list)
    bodies: int = 0
    behaviors: int = 0
    linked: int = 0
    problems: list = field(default_factory=list)


def assets(settings, glb):
    """The game's assets folder, which a scene file's paths are relative to: the setting, or the nearest folder
    named assets that the .glb is in; '' for none, or one the .glb isn't in."""
    if settings.assets:
        folder = os.path.abspath(bpy.path.abspath(settings.assets))
    else:
        folder = os.path.dirname(glb)
        while os.path.basename(folder).lower() != 'assets':
            if os.path.dirname(folder) == folder:
                return ''
            folder = os.path.dirname(folder)
    try:
        return folder if os.path.commonpath([folder, glb]) == folder else ''
    except ValueError:  # another drive
        return ''


def quoted(text):
    return '"' + str(text).replace('\\', '\\\\').replace('"', '\\"') + '"'


def number(value):
    return f'{round(value, 5) + 0.0:g}' if abs(value) < 1e5 else f'{value:.0f}'


def numbers(values):
    return ','.join(number(v) for v in values)


def value_text(value):
    """A custom property's value as a scene file writes it; None for one it can't."""
    if isinstance(value, bool):
        return 'true' if value else 'false'
    if isinstance(value, int):
        return str(value)
    if isinstance(value, float):
        return number(value)
    if isinstance(value, str):
        return None if '\n' in value or '\r' in value else quoted(value)
    if hasattr(value, 'to_list'):
        items = [value_text(v) for v in value.to_list()]
        return ','.join(items) if items and all(isinstance(v, (int, float)) for v in value.to_list()) else None
    return None


def behavior_of(obj):
    """An object's behavior line, from its custom properties `behavior` and `behavior.PARAMETER`; '' for none;
    and what is wrong with them."""
    name, wrong, words = obj.get(BEHAVIOR), [], []
    given = {k[len(BEHAVIOR) + 1:]: obj[k] for k in obj.keys() if k.startswith(BEHAVIOR + '.')}
    if not isinstance(name, str) or not name.strip():
        if name is not None:
            wrong.append('its property behavior isn\'t a name')
        elif given:
            wrong.append(f'its property behavior.{next(iter(given))} is of no behavior: it has no property behavior')
        return '', wrong
    for key, value in given.items():
        text = value_text(value)
        if re.fullmatch(r'[A-Za-z_]\w*', key) is None or key == 'name':
            wrong.append(f'its property behavior.{key} isn\'t a parameter\'s name')
        elif text is None:
            wrong.append(f'its property behavior.{key} isn\'t a number, a line of text, true or false, or numbers')
        else:
            words.append(f' {key}={text}')
    return f'behavior name={quoted(name.strip())}{"".join(words)}', wrong


def has_lines(obj, decided):
    """Whether the scene file has something to state of an object."""
    return links.is_link(obj) or obj.name in decided or bool(behavior_of(obj)[0]) or hides(obj)


def hides(obj):
    return obj.type != 'LIGHT' and (obj.hide_render or bodies.is_shape(obj))


def problems(settings, objects, linked, glb):
    """What Check states of the scene file, before it is written."""
    if not assets(settings, glb):
        yield check.Found('The .glb isn\'t in the assets folder, which the scene file\'s paths are relative to'
                          if settings.assets else 'The .glb isn\'t in a folder named assets: name the game\'s (Assets)')
    decided, notes = bodies.decide(objects)
    for obj in objects:
        if unfit(obj.name) and has_lines(obj, decided):
            yield check.Found(f'{obj.name} isn\'t in the scene file: its name {UNFIT}', obj.name)
        if obj.hide_render and obj.type == 'LIGHT':
            yield check.Found(f'{obj.name} is a light hidden in renders, which a scene file can\'t hide: a game shows '
                              'it', obj.name)
    for name, link in linked.items():
        if link.note:
            yield check.Found(f'{name}: {link.note}', name)
    for obj, text in notes:
        yield check.Found(f'{obj.name}: {text}', obj.name)
    for obj in objects:
        for text in behavior_of(obj)[1]:
            yield check.Found(f'{obj.name}: {text}', obj.name)


def document(glb):
    with open(glb, 'rb') as file:
        size, = struct.unpack('<12xI4x', file.read(20))
        return json.loads(file.read(size))


def nodes_of(gltf):
    """Each node that isn't a bone, parents first: its path's names, its glTF record, and its scale in the file."""
    nodes, bones = gltf.get('nodes', []), {j for skin in gltf.get('skins', []) for j in skin['joints']}
    waiting = [(i, (), (1, 1, 1)) for i in reversed(gltf['scenes'][gltf.get('scene', 0)].get('nodes', []))]
    while waiting:
        index, above, scale = waiting.pop()
        node = nodes[index]
        names = (*above, node.get('name', ''))
        scale = tuple(a * b for a, b in zip(scale, node.get('scale', (1, 1, 1))))
        if index not in bones:
            yield names, node, scale
        waiting += [(child, names, scale) for child in reversed(node.get('children', []))]


def bounds_of(gltf, node, obj):
    """The least and the most corner of a node's mesh, or of an empty drawn as a cube or a sphere, in its own
    space; None for anything else."""
    if 'mesh' in node:
        held = [gltf['accessors'][p['attributes']['POSITION']] for p in gltf['meshes'][node['mesh']]['primitives']]
        return [min(a['min'][i] for a in held) for i in range(3)], [max(a['max'][i] for a in held) for i in range(3)]
    if obj.type == 'EMPTY' and obj.empty_display_type in ('CUBE', 'SPHERE'):
        return [-obj.empty_display_size] * 3, [obj.empty_display_size] * 3
    return None


def body_line(body, bounds, scale, layered, model):
    """A body3d line; None where the node hasn't what its shape is measured from."""
    words = [f'body3d type={body.type} shape={body.shape}']
    if model:
        words.append(f'model={quoted("@./" + model)}')
    if bounds is None:
        return None
    if body.shape in ('box', 'sphere', 'capsule'):  # which aren't scaled with their actor
        size = [abs((most - least) * s) for least, most, s in zip(*bounds, scale)]
        offset = [(most + least) / 2 * s for least, most, s in zip(*bounds, scale)]
        if body.shape == 'box':
            words.append(f'size={numbers(size)}')
        elif body.shape == 'sphere':
            words.append(f'radius={number(max(size) / 2)}')
        else:  # along its own z in Blender, which is y here
            words.append(f'radius={number(max(size[0], size[2]) / 2)} height={number(size[1])}')
        if any(abs(v) > 1e-4 for v in offset):
            words.append(f'offset={numbers(offset)}')
    rigid = body.settings
    if rigid is not None and body.type != 'sensor':
        words.append(f'friction={number(rigid.friction)} bounce={number(rigid.restitution)}')
        if body.type == 'dynamic':
            words.append(f'mass={number(rigid.mass)} damping={numbers((rigid.linear_damping, rigid.angular_damping))}')
    if layered and rigid is not None:  # one without a rigid body meets every layer, as libwgf's do
        words.append(f'collision_layer={bodies.layers(body)} collision_mask={bodies.layers(body)}')
    return ' '.join(words)


def lines_of(gltf, node, scale, obj, body, layered, model, made):
    """An object's lines, for one of its nodes."""
    lines = []
    if hides(obj) and 'mesh' in node:
        lines.append('model visible=false')
        made.hidden.append(obj.name)
    if body is not None:
        line = body_line(body, bounds_of(gltf, node, obj), scale, layered, model)
        if line is None:
            made.problems.append(check.Found(f'{obj.name} has no mesh to collide as, nor is it an empty drawn as a cube '
                                             'or a sphere: it has no body', obj.name))
        else:
            lines.append(line)
            made.bodies += 1
    behavior = behavior_of(obj)[0]
    if behavior:
        lines.append(behavior)
        made.behaviors += 1
    return lines


def unfit(name):
    """Whether a scene file can't name an object so: a game reads its letters outside ASCII, and quotes, as codes."""
    return not name or not name.isascii() or len(name) > NAME_MOST or any(c in name for c in '/"\\')


def refusal(names):
    """Why a scene file can't name a node by this path; '' where it can."""
    if any(unfit(n) for n in names):
        return f'a name in its path {UNFIT}'
    if len('/'.join(names).encode()) > PATH_MOST or len(names) > DEPTH_MOST:
        return f'its path is over {PATH_MOST} bytes, or deeper than {DEPTH_MOST - 1}'
    return ''


def write(settings, glb, objects, linked):
    """Writes the scene file beside `glb`, which is written already, without what the objects in `linked` place."""
    made, gltf = Written(os.path.splitext(glb)[0] + '.scene'), document(glb)
    top = os.path.splitext(os.path.basename(glb))[0]
    decided, named = bodies.decide(objects)[0], {o.name: o for o in objects}
    layered = any(bodies.layers(b) != 1 for b in decided.values())
    blocks, seen, placed, nodes = [], set(), set(), list(nodes_of(gltf))
    for names, node, scale in nodes:
        obj = named.get(names[-1])
        if obj is None:
            continue
        placed.add(obj.name)
        if unfit(obj.name):
            continue  # Check's
        body, link, path = decided.get(obj.name), linked.get(obj.name), (top, *names)
        model = next(('/'.join(n[len(names):]) for n, _, _ in nodes if body is not None and body.model == n[-1]
                      and n[:len(names)] == names), '')
        lines = lines_of(gltf, node, scale, obj, body, layered, model, made)
        if not lines and link is None:
            continue
        why = refusal(path) or ('another beside it has its name' if path in seen else '')
        if why:
            made.problems.append(check.Found(f'{obj.name} isn\'t in the scene file: {why}', obj.name))
            continue
        seen.add(path)
        if lines:
            blocks.append(('/'.join(path), lines))
        if link is not None:  # under the object's own node, whose place, parent, and motion are its
            x, y, z = link.offset
            moved = [f'transform position={numbers((-x, -z, y))}'] if any(link.offset) else []
            blocks.append(('/'.join((*path, link.prefab)), [f'from {quoted(link.file)} {quoted(link.prefab)}', *moved]))
            made.linked += 1
    for obj in objects:
        if obj.name not in placed and (obj.name in decided or behavior_of(obj)[0]):
            made.problems.append(check.Found(f'{obj.name} has a body or a behavior, and isn\'t in the .glb (is it '
                                             'hidden from the view layer?)', obj.name))
    source = os.path.basename(bpy.data.filepath) or 'a file not saved'
    model = os.path.relpath(glb, assets(settings, glb)).replace(os.sep, '/')
    text = ['wgf-scene 2', f'{MARK} from {source}: an export replaces it.']
    for path, lines in [(top, [f'model path={quoted(model)}']), *blocks]:
        text += [f'prefab {quoted(path)}', *(f'  {line}' for line in lines), 'end']
    text += [f'actor {quoted(top)}', f'  from {quoted(top)}', 'end', '']
    with open(made.path, 'w', encoding='utf-8', newline='\n') as file:
        file.write('\n'.join(text))
    return made


def replaceable(path):
    """Whether there isn't a scene file at `path` but one written here."""
    try:
        with open(path, encoding='utf-8') as file:
            return file.readline().strip() == 'wgf-scene 2' and file.readline().startswith(MARK)
    except FileNotFoundError:
        return True
    except (OSError, ValueError):
        return False
