"""Objects that place a collection of another `.blend` (File, Link): in a scene file, each is that file's own export,
placed, and not a copy of it in this one's .glb."""
import os
from contextlib import contextmanager
from dataclasses import dataclass

import bpy


@dataclass
class Link:
    file: str = ''    # the other file's scene file, from the assets folder; '' where it can't be named
    prefab: str = ''  # its prefab, which its .glb is named as
    offset: tuple = (0, 0, 0)  # what the collection is moved by where it is placed
    note: str = ''    # what is wrong


def is_link(obj):
    return (obj.instance_type == 'COLLECTION' and obj.instance_collection is not None
            and obj.instance_collection.library is not None)


def exported_as(library):
    """The .glb another file's own settings write: those of its first scene."""
    blend = os.path.abspath(bpy.path.abspath(library.filepath, library=library.parent))
    path = ''
    try:  # apart from this file's data, which nothing of the other's is left in
        with bpy.data.temp_data() as apart:
            with apart.libraries.load(blend) as (there, here):
                here.scenes = there.scenes[:1]
            path = here.scenes[0].wgf_export.path if here.scenes else ''
    except (OSError, RuntimeError):
        return ''
    if path in ('', '//'):
        return os.path.splitext(blend)[0] + '.glb'
    if path.startswith('//'):
        path = os.path.join(os.path.dirname(blend), path[2:])
    path = os.path.abspath(path)
    return path if path.lower().endswith('.glb') else path + '.glb'


def find(objects, assets):
    """Each object of `objects` that places another file's collection, by its name, with what it places."""
    found, files = {}, {}
    for obj in filter(is_link, objects):
        library = obj.instance_collection.library
        if library.filepath not in files:
            files[library.filepath] = exported_as(library)
        glb, link = files[library.filepath], Link(offset=tuple(obj.instance_collection.instance_offset))
        scene = os.path.splitext(glb)[0] + '.scene'
        name = os.path.basename(library.filepath)
        inside = bool(glb and assets) and os.path.normcase(glb).startswith(os.path.normcase(assets) + os.sep)
        if not inside:
            link.note = (f'{name}, which it places, isn\'t exported into the assets folder: it is copied into this .glb'
                         if glb else f'{name}, which it places, can\'t be read: it is copied into this .glb')
        else:
            link.file = os.path.relpath(scene, assets).replace(os.sep, '/')
            link.prefab = os.path.splitext(os.path.basename(glb))[0]
            if not os.path.exists(scene):
                link.note = f'{name}, which it places, has no scene file yet: export it, with Write a scene file'
        found[obj.name] = link
    return found


@contextmanager
def left_out(found):
    """While Blender's exporter runs, the objects that place another file's export are empties alone."""
    placed = [bpy.data.objects[name] for name, link in found.items() if link.file]
    for obj in placed:
        obj.instance_type = 'NONE'
    try:
        yield
    finally:
        for obj in placed:
            obj.instance_type = 'COLLECTION'
