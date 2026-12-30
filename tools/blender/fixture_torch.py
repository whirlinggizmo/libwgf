"""A piece tools/check_blender.py places in its level by File, Link: `blender -b -P fixture_torch.py -- OUT.blend`. Its
own settings export it as assets/props/torch.glb, with a scene file: a post that doesn't move, and its flame."""
import sys

import bpy

bpy.ops.wm.read_homefile(use_empty=True, use_factory_startup=False)
scene = bpy.context.scene
torch = bpy.data.collections.new('Torch')
scene.collection.children.link(torch)
torch.instance_offset = (0, 0, 1)
mesh = bpy.data.meshes.new('Post')
mesh.from_pydata([(i, j, k) for k in (0, 2) for j in (-0.25, 0.25) for i in (-0.25, 0.25)], [],
                 [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)])
post = bpy.data.objects.new('Post', mesh)
post.wgf_object.collision, post.wgf_object.shape = 'STATIC', 'BOX'
flame = bpy.data.objects.new('Flame', None)
flame.parent, flame.location, flame['behavior'] = post, (0, 0, 2), 'Flicker'
for obj in (post, flame):
    torch.objects.link(obj)
scene.wgf_export.path, scene.wgf_export.scene = '//assets/props/torch.glb', True
bpy.ops.wm.save_as_mainfile(filepath=sys.argv[-1])
