"""The level tools/check_blender.py exports with a scene file, made in Blender: `blender -b -P fixture_scene.py --
TORCH.blend OUT.blend`: what is hidden, bodies of each kind, a wall and a cart with shapes of their own, a behavior, a
collection placed twice, and one of TORCH.blend (fixture_torch.py) too. The add-on is on, for its object's settings."""
import sys

import bpy

bpy.ops.wm.read_homefile(use_empty=True, use_factory_startup=False)
scene = bpy.context.scene
if scene.rigidbody_world is None:
    bpy.ops.rigidbody.world_add()
bodies = bpy.data.collections.new('Bodies')
scene.rigidbody_world.collection = bodies


def box(name, size=(1, 1, 1), at=(0, 0, 0), foot=0.0, parent=None, home=scene.collection):
    """A box of `size` in its own space, its lowest corner's z `foot` below its origin when 0 is its center."""
    x, y, z = (s / 2 for s in size)
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([(i, j, k + foot) for k in (-z, z) for j in (-y, y) for i in (-x, x)], [],
                     [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)])
    obj = bpy.data.objects.new(name, mesh)
    home.objects.link(obj)
    obj.location, obj.parent = at, parent
    return obj


def rigid(obj, kind, shape, **more):
    bodies.objects.link(obj)
    if obj.rigid_body is None:
        with bpy.context.temp_override(object=obj, active_object=obj, selected_objects=[obj]):
            bpy.ops.rigidbody.object_add()
    obj.rigid_body.type, obj.rigid_body.collision_shape = kind, shape
    for key, value in more.items():
        setattr(obj.rigid_body, key, value)
    return obj


floor = rigid(box('Floor', (20, 20, 1), (0, 0, -0.5)), 'PASSIVE', 'MESH', friction=0.8)
crate = rigid(box('Crate', (1, 2, 3), (0, 0, 4), foot=1.5), 'ACTIVE', 'BOX', mass=20, restitution=0.25)
crate.scale = (2, 1, 1)
rigid(box('Drum', at=(4, 0, 0.5)), 'ACTIVE', 'CYLINDER', mass=5)
rigid(box('Lift', at=(-4, 0, 1)), 'PASSIVE', 'BOX').wgf_object.collision = 'KINEMATIC'
rigid(box('Ghost', at=(-6, 0, 1)), 'PASSIVE', 'BOX').wgf_object.collision = 'NONE'
pill = rigid(box('Pill', (1, 1, 4), (6, 0, 3)), 'ACTIVE', 'CAPSULE', mass=1)
pill.rigid_body.collision_collections = [i in (0, 2) for i in range(20)]

cart = rigid(box('Cart', at=(6, 6, 3)), 'ACTIVE', 'BOX', mass=50)
box('Cart-col', (1, 1, 3), parent=cart)
wall = rigid(box('Wall_03', at=(0, 6, 0)), 'PASSIVE', 'BOX', friction=0.1)
box('Wall_03-col', (1, 1, 6), parent=wall)
box('Fence-col', at=(0, 8, 0))
box('Rock', at=(0, -6, 0)).hide_render = True
two = box('Two Paints', at=(2, -6, 0))
two.hide_render = True
for i in range(2):
    two.data.materials.append(bpy.data.materials.new(f'Paint{i}'))
    two.data.polygons[i].material_index = i

gate = bpy.data.objects.new('Gate A', None)
gate.empty_display_type, gate.empty_display_size, gate.location = 'CUBE', 2, (0, -8, 2)
scene.collection.objects.link(gate)
gate.wgf_object.collision = 'SENSOR'
gate['behavior'], gate['behavior.speed'], gate['behavior.text'] = 'Door', 2.5, 'say "hi" # now'
gate['behavior.open'], gate['behavior.path'], gate['behavior.odd key'] = True, [1.0, 2.0, 3.0], 1

box('Épée', at=(0, -20, 0)).hide_render = True
lamp = bpy.data.objects.new('Lamp', bpy.data.lights.new('Lamp', 'POINT'))
scene.collection.objects.link(lamp)
lamp.hide_render = True

kit = bpy.data.collections.new('Kit')
pillar = box('Pillar', home=kit)
pillar.wgf_object.collision, pillar.wgf_object.shape = 'STATIC', 'BOX'
for i in range(2):
    placed = bpy.data.objects.new(f'Placed{i}', None)
    placed.instance_type, placed.instance_collection = 'COLLECTION', kit
    placed.location, placed.scale = (10, 4 * i, 0), (1 + i,) * 3
    scene.collection.objects.link(placed)
with bpy.data.libraries.load(sys.argv[-2], link=True) as (there, here):
    here.collections = ['Torch']
for i in range(2):
    lit = bpy.data.objects.new(f'Lit{i}', None)
    lit.instance_type, lit.instance_collection = 'COLLECTION', here.collections[0]
    lit.location, lit.rotation_euler = (-8, 4 * i, 1), (0, 0, i)
    scene.collection.objects.link(lit)
bpy.ops.wm.save_as_mainfile(filepath=sys.argv[-1])
