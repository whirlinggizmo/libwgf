"""What a game wouldn't load as it looks in Blender, found before the file is written."""
import os
from dataclasses import dataclass

import bpy

from . import events

MOST_BONES = 4  # that move a vertex: libwgf's skinning


@dataclass
class Found:
    text: str
    object: str = ''
    action: str = ''
    frame: int = -1


def exported_objects(settings, scene):
    """The objects the settings export."""
    if settings.what == 'SELECTED':
        return [o for o in scene.objects if o.select_get()]
    if settings.what == 'COLLECTION':
        return list(settings.collection.all_objects) if settings.collection is not None else []
    return list(scene.objects)


def with_instanced(objects, links=()):
    """`objects`, and those of the collections they are instances of, which are written too; but for the objects named
    in `links`, which place another file's export."""
    found, waiting = [], list(objects)
    while waiting:
        obj = waiting.pop(0)
        if obj in found:
            continue
        found.append(obj)
        if obj.instance_type == 'COLLECTION' and obj.instance_collection is not None and obj.name not in links:
            waiting += obj.instance_collection.all_objects
    return found


def moves_bones(action):
    """Whether an action moves a bone: its curves are in slots from Blender 4.4 on."""
    curves = [c for layer in getattr(action, 'layers', ()) for strip in layer.strips for bag in strip.channelbags
              for c in bag.fcurves] or getattr(action, 'fcurves', ())
    return any(c.data_path.startswith('pose.bones[') for c in curves)


def actions_in_use(objects):
    """The actions Blender's exporter makes clips of, in its mode of the actions in use: each object's active
    one, and those on its NLA tracks; and each that moves a bone, where one armature alone is exported."""
    used = set()
    rigs = [o for o in objects if o.type == 'ARMATURE']
    if len(rigs) == 1 and rigs[0].animation_data is not None:
        used.update(a for a in bpy.data.actions if moves_bones(a))
    for obj in objects:
        keys = getattr(obj.data, 'shape_keys', None)
        for holder in (obj, keys):
            data = holder.animation_data if holder is not None else None
            if data is None:
                continue
            if data.action is not None:
                used.add(data.action)
            used.update(s.action for t in data.nla_tracks for s in t.strips if s.action is not None)
    return used


def images_of(material):
    """The images a material's nodes show, those of its groups too."""
    trees, seen, found = [material.node_tree] if material is not None else [], set(), []
    while trees:
        tree = trees.pop()
        if tree is None or tree in seen:
            continue
        seen.add(tree)
        for node in tree.nodes:
            if node.type == 'TEX_IMAGE' and node.image is not None:
                found.append(node.image)
            elif node.type == 'GROUP':
                trees.append(node.node_tree)
    return found


def true_name(path):
    """`path`'s file as its folder has it, where only the capitals differ; '' where it isn't there at all."""
    folder, name = os.path.split(path)
    try:
        names = os.listdir(folder)
    except OSError:
        return ''
    if name in names:
        return name
    return next((n for n in names if n.lower() == name.lower()), '')


def check_images(objects):
    users = {}
    for obj in objects:
        for slot in obj.material_slots:
            for image in images_of(slot.material):
                users.setdefault(image, obj)
    for image, obj in users.items():
        if image.source != 'FILE':
            if image.source != 'GENERATED':
                yield Found(f'Image {image.name} is a {image.source.lower()}: only its first picture is written',
                            obj.name)
            continue
        if image.packed_file is not None:
            continue
        path = bpy.path.abspath(image.filepath, library=image.library)
        name = true_name(path)
        if not image.filepath.startswith('//'):
            yield Found(f'Image {image.name} is at {image.filepath}, a path of this computer\'s: it won\'t be found '
                        'on another (File, External Data, Make Paths Relative)', obj.name)
        if name == '':
            yield Found(f'Image {image.name} is missing: {path}', obj.name)
        elif name != os.path.basename(path):
            yield Found(f'Image {image.name} is named {os.path.basename(path)} here and {name} on the disk: it won\'t '
                        'be found where capitals count', obj.name)


def check_models(objects, scene_file):
    for obj in objects:
        if obj.type != 'MESH':
            continue
        if obj.data.shape_keys is not None:
            yield Found(f'{obj.name} has shape keys, which libwgf doesn\'t read: it is written as it is at rest',
                        obj.name)
        bones = {b.name for m in obj.modifiers if m.type == 'ARMATURE' and m.object is not None
                 for b in m.object.data.bones if b.use_deform}
        groups = {g.index for g in obj.vertex_groups if g.name in bones}
        over = sum(1 for v in obj.data.vertices
                   if sum(1 for g in v.groups if g.group in groups and g.weight > 0) > MOST_BONES) if groups else 0
        if over:
            yield Found(f'{obj.name}: vertices moved by more than {MOST_BONES} bones ({over}) lose the lightest '
                        '(Weights, Limit Total)', obj.name)
        if obj.hide_render and not scene_file:
            yield Found(f'{obj.name} is hidden in renders, and is written: a game shows it (Write a scene file hides it)',
                        obj.name)


def check_markers(label, markers, start, end, action=''):
    seen = set()
    for name, frame in markers:
        if not name:
            wrong = f'a marker (frame {frame}) has no name, so it isn\'t an event'
        elif frame > end:
            wrong = f'marker "{name}" (frame {frame}) is past the clip\'s end (frame {end:g})'
        elif frame < start:
            wrong = f'marker "{name}" (frame {frame}) is before the clip\'s start (frame {start:g})'
        elif (name, frame) in seen:
            wrong = f'marker "{name}" (frame {frame}) is there twice; it is one event'
        elif not name.isascii():
            wrong = f'marker "{name}" (frame {frame}) has letters a game reads as codes: use plain ones'
        else:
            wrong = ''
        if wrong:
            yield Found(f'{label}: {wrong}', action=action, frame=int(frame))
        seen.add((name, frame))


def check_clips(settings, scene, objects):
    clips, source = settings.clips, events.source(settings)
    if clips == 'NONE':
        return
    if scene.render.fps_base != 1.0:
        yield Found(f'The frame rate is {scene.render.fps} over {scene.render.fps_base:g}: Blender\'s exporter reckons '
                    'times wrong with a base other than 1')
    used = actions_in_use(objects)
    if clips == 'ACTIONS':
        left = sorted(a.name for a in bpy.data.actions if a not in used and a.library is None)
        if left:
            shown = ', '.join(left[:4]) + (f', and {len(left) - 4} more' if len(left) > 4 else '')
            yield Found(f'Actions no object uses ({len(left)}) won\'t be written: {shown} (Clips, Every action)',
                        action=left[0])
    if clips == 'NLA':
        for obj in objects:
            for track in obj.animation_data.nla_tracks if obj.animation_data is not None else ():
                for strip in track.strips:
                    if strip.type == 'CLIP' and strip.action is None:
                        yield Found(f'{obj.name}: strip {strip.name} of NLA track {track.name} has lost its action',
                                    obj.name)
    if source == 'ACTION':
        for action in sorted(used if clips in ('ACTIONS', 'NLA') else bpy.data.actions, key=lambda a: a.name):
            start, end = action.frame_range
            yield from check_markers(action.name, [(m.name, m.frame) for m in action.pose_markers], start, end,
                                     action.name)
        if clips == 'TIMELINE' and settings.events == 'ACTION':
            yield Found('Actions\' markers aren\'t written where the timeline is one clip: the scene\'s are (Events)')
    if source == 'SCENE' and clips != 'TIMELINE':
        yield Found('The scene\'s markers are written only where the timeline is one clip (Clips, The whole timeline)')
    if source == 'SCENE' and clips == 'TIMELINE':
        yield from check_markers(scene.name, [(m.name, m.frame) for m in scene.timeline_markers], scene.frame_start,
                                 scene.frame_end)
    if source == 'ACTION' and settings.events == 'AUTO' and scene.timeline_markers:
        yield Found(f'Scene markers ({len(scene.timeline_markers)}) aren\'t events of any clip. An action\'s own are '
                    'made in the Action Editor (Marker, Show Pose Markers)')


def unmade(settings, scene):
    """The problem with an export that wrote no clip, where there was animation to make one of."""
    actions = sorted(a.name for a in actions_in_use(with_instanced(exported_objects(settings, scene))))
    markers = len(scene.timeline_markers) if events.source(settings) == 'SCENE' else 0
    if not actions and not markers:
        return []
    there = f'actions ({len(actions)}: {", ".join(actions[:4])})' if actions else f'scene markers ({markers})'
    return [Found(f'There are {there}, but no clip was made of them'
                  + (': none is on an NLA track (Clips)' if settings.clips == 'NLA' else ''),
                  action=actions[0] if actions else '')]


def run(settings, scene, path=''):
    """Every problem found, in the order they are shown; `path` replaces the settings' file."""
    from . import export, links, scene_file  # which state their problems by Found
    objects = exported_objects(settings, scene)
    if not objects:
        return [Found('Nothing is exported: no object is ' + ('selected' if settings.what == 'SELECTED' else 'there'))]
    problems, linked, glb = [*check_clips(settings, scene, objects)], {}, ''
    if settings.scene:
        try:
            glb = export.target(settings, path)
            linked = links.find(with_instanced(objects), scene_file.assets(settings, glb))
        except export.Refused as why:
            problems.append(Found(str(why)))
    written = with_instanced(objects, [name for name, link in linked.items() if link.file])
    problems += [*check_images(written), *check_models(written, settings.scene)]
    if glb:
        problems += scene_file.problems(settings, written, linked, glb)
    return problems
