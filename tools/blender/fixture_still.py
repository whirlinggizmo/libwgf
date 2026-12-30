"""A model without clips, made in Blender: `blender -b -P fixture_still.py -- OUT.blend`; with `moved` before
OUT.blend it has an action, which isn't on an NLA track."""
import sys

import bpy

out, moved = sys.argv[-1], 'moved' in sys.argv
bpy.ops.wm.read_factory_settings(use_empty=True)
mesh = bpy.data.meshes.new('Barrel')
mesh.from_pydata([(0, 0, 0), (1, 0, 0), (0, 0, 1)], [], [(0, 1, 2)])
barrel = bpy.data.objects.new('Barrel', mesh)
bpy.context.scene.collection.objects.link(barrel)
if moved:
    for frame, x in ((1, 0), (20, 1)):
        barrel.location = (x, 0, 0)
        barrel.keyframe_insert('location', frame=frame)
bpy.ops.wm.save_as_mainfile(filepath=out)
