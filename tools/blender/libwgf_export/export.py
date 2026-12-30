"""The export itself: Blender's glTF exporter, run with the options libwgf's reader calls for."""
import os
import tempfile
from dataclasses import dataclass, field

import bpy

from . import check, events, textures

MODES = {'ACTIONS': 'ACTIONS', 'EVERY': 'BROADCAST', 'NLA': 'NLA_TRACKS', 'TIMELINE': 'SCENE'}


class Refused(Exception):
    """Why nothing was written."""


def target(settings, path=''):
    """The file to write, absolute."""
    path = path or settings.path
    if path in ('', '//'):
        if not bpy.data.filepath:
            raise Refused('The file to write isn\'t named, nor is this one saved')
        path = os.path.splitext(bpy.data.filepath)[0]
    if path.startswith('//') and not bpy.data.filepath:
        raise Refused(f'{path} is relative to this file, which isn\'t saved yet')
    path = os.path.abspath(bpy.path.abspath(path))
    return path if path.lower().endswith('.glb') else path + '.glb'


@dataclass
class Made:
    """What an export wrote: its path, its clips' names with their events, where images kept outside went, and
    the problems found in writing it."""
    path: str
    clips: list
    placed: textures.Placed | None = None
    problems: list = field(default_factory=list)


def write(settings, path):
    """Runs Blender's exporter: its clips' names with their events."""
    options = {
        'filepath': path, 'export_yup': True, 'export_apply': True, 'check_existing': False,
        'export_format': 'GLTF_SEPARATE' if path.endswith('.gltf') else 'GLB',
        'use_active_scene': True, 'use_selection': settings.what == 'SELECTED',
        'collection': settings.collection.name if settings.what == 'COLLECTION' else '',
        'export_lights': True, 'export_cameras': False, 'export_def_bones': settings.deform,
        'export_extras': False, 'export_morph': False, 'export_influence_nb': 4, 'export_all_influences': False,
        'export_animations': settings.clips != 'NONE'}
    if settings.clips != 'NONE':
        options.update({
            'export_animation_mode': MODES[settings.clips], 'export_force_sampling': True,
            'export_anim_slide_to_zero': True,  # a clip starts at 0, whatever its first frame is
            'export_negative_frame': 'SLIDE', 'export_merge_animation': 'ACTION',
            'export_anim_scene_split_object': False, 'export_frame_range': False})
    events.current = made = events.Export(settings.clips, events.source(settings))
    try:
        # a command's context hasn't a window, whose cursor and active object Blender's exporter uses: the file has
        window = bpy.context.window or next(iter(bpy.context.window_manager.windows), None)
        with bpy.context.temp_override(window=window):
            result = bpy.ops.export_scene.gltf(**options)
    except RuntimeError as problem:
        raise Refused(f'Blender\'s exporter stopped: {problem}') from problem
    finally:
        events.current = None
    if 'FINISHED' not in result or not os.path.exists(path):
        raise Refused('Blender\'s exporter didn\'t write the file')
    return made.written


def run(settings, path=''):
    """Writes the file, and its images where they are kept outside."""
    path = target(settings, path)
    if settings.what == 'COLLECTION' and settings.collection is None:
        raise Refused('No collection is chosen')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if settings.textures == 'INSIDE':
        return Made(path, write(settings, path))
    folder = os.path.join(os.path.dirname(path), 'textures')
    if settings.folder:
        if settings.folder.startswith('//') and not bpy.data.filepath:
            raise Refused(f'{settings.folder} is relative to this file, which isn\'t saved yet')
        folder = os.path.abspath(bpy.path.abspath(settings.folder))
    with tempfile.TemporaryDirectory(prefix='wgf-export-') as work:
        gltf = os.path.join(work, 'export.gltf')
        clips = write(settings, gltf)
        try:
            placed = textures.pack(gltf, path, folder)
        except (OSError, ValueError) as problem:  # ValueError: a folder on another drive has no relative path
            raise Refused(f'The textures couldn\'t be written to {folder}: {problem}') from problem
    return Made(path, clips, placed, [
        check.Found(f'Two different images are named {name}: the second is written with a number, which another '
                    'export may give to a third') for name in placed.clashes])


def summary(made):
    """One line of what was written."""
    count = sum(len(at) if isinstance(at, list) else 1 for _, extras in made.clips for at in extras.values())
    line = (f'{os.path.basename(made.path)}: {os.path.getsize(made.path) / 1024:.0f} KB, clips ({len(made.clips)}), '
            f'events ({count})')
    if made.placed is not None:
        line += f', textures ({len(made.placed.files)}, changed {len(made.placed.changed)})'
    return line
