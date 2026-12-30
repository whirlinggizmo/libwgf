"""The scene tools/check_blender.py exports, made in Blender: `blender -b -P fixture.py -- OUT.blend`. Each of
its mistakes is one the add-on's Check finds, and `two` before OUT.blend adds a second armature, whose
file's actions aren't all in use."""
import sys

import bpy

out, two = sys.argv[-1], 'two' in sys.argv
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.fps, scene.frame_start, scene.frame_end = 30, 1, 60

bones = bpy.data.armatures.new('Rig')
rig = bpy.data.objects.new('Rig', bones)
scene.collection.objects.link(rig)
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode='EDIT')
for i in range(5):
    bones.edit_bones.new(f'bone{i}').tail = (0, 0, 1)
bpy.ops.object.mode_set(mode='OBJECT')

mesh = bpy.data.meshes.new('Body')
mesh.from_pydata([(0, 0, 0), (1, 0, 0), (0, 0, 1)], [], [(0, 1, 2)])
body = bpy.data.objects.new('Body', mesh)
scene.collection.objects.link(body)
body.parent = rig
body.modifiers.new('Rig', 'ARMATURE').object = rig
for i in range(5):  # the first vertex moved by five bones, the others by one
    body.vertex_groups.new(name=f'bone{i}').add([0] if i > 0 else [0, 1, 2], 1, 'REPLACE')
body.shape_key_add(name='Basis')
body.hide_render = True

image = bpy.data.images.new('Skin', 4, 4)
image.source, image.filepath = 'FILE', '/home/someone/skin.png'
material = bpy.data.materials.new('Skin')
material.use_nodes = True
material.node_tree.nodes.new('ShaderNodeTexImage').image = image
mesh.materials.append(material)


def action(name, first, last, markers=()):
    made = bpy.data.actions.new(name)
    made.use_fake_user = True
    rig.animation_data_create().action = made
    bone = rig.pose.bones['bone0']
    for frame, x in ((first, 0), (last, 1)):
        bone.location = (x, 0, 0)
        bone.keyframe_insert('location', frame=frame)
    for marker, frame in markers:
        made.pose_markers.new(marker).frame = frame
    return made


attack = action('Attack', 10, 40, [('hit', 23), ('step', 10), ('step', 40), ('late', 90), ('hit', 23), ('early', 2),
                                   ('épée', 30)])
walk = action('Walk', 0, 30, [('step', 15), ('', 3)])
track = rig.animation_data.nla_tracks.new()
track.name = 'Strike'
track.strips.new('Attack', 60, attack)
track = rig.animation_data.nla_tracks.new()
track.name = 'Walk_Twice'
track.strips.new('Walk', 5, walk).repeat = 2
if two:
    action('Spare', 1, 10)
    other = bpy.data.objects.new('Other', bpy.data.armatures.new('Other'))
    scene.collection.objects.link(other)
rig.animation_data.action = attack
scene.timeline_markers.new('cut', frame=31)
bpy.ops.wm.save_as_mainfile(filepath=out, relative_remap=False)
