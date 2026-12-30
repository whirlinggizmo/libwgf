"""The export itself: Blender's glTF exporter, run with the options libwgf's reader calls for."""
import os

import bpy

from . import events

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


def run(settings, path=''):
    """Writes the file and returns its path, and each of its clips' names with its events."""
    path = target(settings, path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if settings.what == 'COLLECTION' and settings.collection is None:
        raise Refused('No collection is chosen')
    options = {
        'filepath': path, 'export_format': 'GLB', 'export_yup': True, 'export_apply': True, 'check_existing': False,
        'use_active_scene': True, 'use_selection': settings.what == 'SELECTED',
        'collection': settings.collection.name if settings.what == 'COLLECTION' else '',
        'export_lights': True, 'export_cameras': False, 'export_def_bones': settings.deform,
        'export_extras': False, 'export_morph': False,
        'export_influence_nb': 4, 'export_all_influences': False, 'export_animations': settings.clips != 'NONE'}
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
    return path, made.written


def summary(path, clips):
    """One line of what was written."""
    count = sum(len(at) if isinstance(at, list) else 1 for _, extras in clips for at in extras.values())
    return f'{os.path.basename(path)}: {os.path.getsize(path) / 1024:.0f} KB, clips ({len(clips)}), events ({count})'
