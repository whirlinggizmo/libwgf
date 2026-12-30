"""The scene's settings for its export, retained in the `.blend`, and the problems last found."""
import bpy
from bpy.props import (BoolProperty, CollectionProperty, EnumProperty, IntProperty, PointerProperty,
                       StringProperty)

WHAT = [('SCENE', 'Whole scene', 'Every object of this scene'),
        ('SELECTED', 'Selected', 'The objects selected now'),
        ('COLLECTION', 'A collection', 'The objects of one collection, and of those inside it')]
CLIPS = [('ACTIONS', 'Actions in use', 'A clip an action an object has: its active one, those on its NLA tracks, and '
                                       'where there is one armature alone, each action that moves its bones'),
         ('EVERY', 'Every action', 'A clip an action in this file, on each object it fits: for several '
                                   'armatures that share their actions'),
         ('NLA', 'NLA tracks', 'A clip an NLA track, named for it, its strips blended'),
         ('TIMELINE', 'The whole timeline', 'One clip, the scene as it plays from its first frame to its last'),
         ('NONE', 'None', 'No animation')]
EVENTS = [('AUTO', 'Auto', 'An action\'s markers in its clip; the scene\'s where the timeline is one clip'),
          ('ACTION', 'Actions\' markers', 'The markers of the actions alone'),
          ('SCENE', 'Scene\'s markers', 'The scene\'s markers alone, for the whole timeline as one clip'),
          ('NONE', 'None', 'No events')]
TEXTURES = [('INSIDE', 'Inside', 'In the .glb'),
            ('OUTSIDE', 'Outside', 'In a folder, named by the .glb: models that show the same image share one copy')]

COLLISION = [('AUTO', 'Auto', 'Its rigid body\'s, or none; an object named Wall-col is Wall\'s shape'),
             ('NONE', 'None', 'No body, whatever its rigid body or its name states'),
             ('STATIC', 'Static', 'Never moves: a wall, the ground'),
             ('DYNAMIC', 'Dynamic', 'Moved by the physics: falling, pushed'),
             ('KINEMATIC', 'Kinematic', 'Moved by the game, pushing others aside: a lift, a door'),
             ('SENSOR', 'Sensor', 'Doesn\'t stop anything, and tells the game what is in it: a trigger')]
SHAPE = [('AUTO', 'Auto', 'Its rigid body\'s; without one a static body\'s mesh, a sensor\'s box, a hull for others'),
         ('BOX', 'Box', 'The box around it'), ('SPHERE', 'Sphere', 'The sphere of its widest side'),
         ('CAPSULE', 'Capsule', 'Along its z axis'), ('CONVEX', 'Convex hull', 'What a sheet drawn over it would hold'),
         ('MESH', 'Mesh', 'Its triangles, for a static body alone')]


class ObjectSettings(bpy.types.PropertyGroup):
    collision: EnumProperty(name='Collision', items=COLLISION, default='AUTO', options=set())
    shape: EnumProperty(name='Shape', items=SHAPE, default='AUTO', options=set())


class Settings(bpy.types.PropertyGroup):
    path: StringProperty(name='File', subtype='FILE_PATH',
                         options={'OUTPUT_PATH', 'PATH_SUPPORTS_BLEND_RELATIVE'},
                         description='The .glb to write, // being this file\'s own folder. Empty: beside this file, '
                                     'with its name')
    what: EnumProperty(name='Export', items=WHAT, default='SCENE')
    collection: PointerProperty(name='Collection', type=bpy.types.Collection)
    clips: EnumProperty(name='Clips', items=CLIPS, default='ACTIONS')
    events: EnumProperty(name='Events', items=EVENTS, default='AUTO')
    textures: EnumProperty(name='Textures', items=TEXTURES, default='INSIDE')
    folder: StringProperty(name='Folder', subtype='DIR_PATH', options={'OUTPUT_PATH', 'PATH_SUPPORTS_BLEND_RELATIVE'},
                           description='Where the images are written, // being this file\'s own folder. Empty: a '
                                       'folder named textures, beside the .glb')
    deform: BoolProperty(name='Deform bones only', default=False,
                         description='Leaves out the bones that don\'t move a mesh: controls, and targets of IK')
    scene: BoolProperty(name='Write a scene file', default=False,
                        description='Beside the .glb, with what glTF doesn\'t hold: what is hidden, bodies, behaviors')
    assets: StringProperty(name='Assets', subtype='DIR_PATH', options={'OUTPUT_PATH', 'PATH_SUPPORTS_BLEND_RELATIVE'},
                           description='The game\'s assets folder, which the scene file names the .glb from. Empty: the '
                                       'folder named assets that the .glb is in')


class Problem(bpy.types.PropertyGroup):
    text: StringProperty()
    object: StringProperty()
    action: StringProperty()
    frame: IntProperty(default=-1)


class Report(bpy.types.PropertyGroup):
    done: BoolProperty()
    summary: StringProperty()
    problems: CollectionProperty(type=Problem)


CLASSES = (ObjectSettings, Settings, Problem, Report)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.Scene.wgf_export = PointerProperty(type=Settings)
    bpy.types.Object.wgf_object = PointerProperty(type=ObjectSettings)
    bpy.types.WindowManager.wgf_report = PointerProperty(type=Report)


def unregister():
    del bpy.types.WindowManager.wgf_report
    del bpy.types.Object.wgf_object
    del bpy.types.Scene.wgf_export
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)
