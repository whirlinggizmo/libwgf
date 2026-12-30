"""The scene tools/check_blender.py exports with its images kept outside, made in Blender:
`blender -b -P fixture_textures.py -- OUT.blend`. Two objects show one image, and a third another of the
same name."""
import os
import sys

import bpy

out = sys.argv[-1]
bpy.ops.wm.read_factory_settings(use_empty=True)


def image(folder, color):
    made = bpy.data.images.new('Skin Tone', 16, 16)
    made.generated_color, made.file_format = color, 'PNG'
    made.filepath_raw = os.path.join(os.path.dirname(out), folder, 'Skin Tone.png')
    os.makedirs(os.path.dirname(made.filepath_raw), exist_ok=True)
    made.save()
    return bpy.data.images.load(made.filepath_raw)


def shown(name, picture):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([(0, 0, 0), (1, 0, 0), (0, 0, 1)], [], [(0, 1, 2)])
    mesh.uv_layers.new()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    tree = material.node_tree
    node = tree.nodes.new('ShaderNodeTexImage')
    node.image = picture
    surface = next(n for n in tree.nodes if n.type == 'BSDF_PRINCIPLED')
    tree.links.new(node.outputs[0], surface.inputs['Base Color'])
    mesh.materials.append(material)
    bpy.context.scene.collection.objects.link(bpy.data.objects.new(name, mesh))


red, green = image('red', (1, 0, 0, 1)), image('green', (0, 1, 0, 1))
shown('A', red)
shown('B', red)
shown('C', green)
bpy.ops.wm.save_as_mainfile(filepath=out)
