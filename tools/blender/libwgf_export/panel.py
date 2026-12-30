"""The "libwgf" tab of the 3D view's sidebar: the settings, Check and Export, and the problems found."""
import bpy

from . import bodies, check, export, scene_file


def show(context, summary, problems):
    report = context.window_manager.wgf_report
    report.done, report.summary = True, summary
    report.problems.clear()
    for problem in problems:
        item = report.problems.add()
        item.text, item.object, item.action, item.frame = problem.text, problem.object, problem.action, problem.frame


class WGF_OT_check(bpy.types.Operator):
    bl_idname = 'wgf.check'
    bl_label = 'Check'
    bl_description = 'Finds what a game wouldn\'t load as it looks here. Nothing is written'

    def execute(self, context):
        problems = check.run(context.scene.wgf_export, context.scene)
        show(context, 'Nothing to fix' if not problems else '', problems)
        return {'FINISHED'}


class WGF_OT_export(bpy.types.Operator):
    bl_idname = 'wgf.export'
    bl_label = 'Export'
    bl_description = 'Writes the .glb, after the same checks'

    def execute(self, context):
        settings = context.scene.wgf_export
        problems = check.run(settings, context.scene)
        try:
            made = export.run(settings)
        except export.Refused as why:
            show(context, '', problems)
            self.report({'ERROR'}, str(why))
            return {'CANCELLED'}
        summary, problems = export.summary(made), problems + made.problems
        show(context, summary, problems)
        self.report({'WARNING'} if problems else {'INFO'}, f'Wrote {summary}' + (
            f'. Problems ({len(problems)})' if problems else ''))
        return {'FINISHED'}


class WGF_OT_go_to(bpy.types.Operator):
    bl_idname = 'wgf.go_to'
    bl_label = 'Go to'
    bl_description = 'Selects the object, or plays the action at the frame'
    bl_options = {'UNDO'}
    index: bpy.props.IntProperty()

    def execute(self, context):
        problem = context.window_manager.wgf_report.problems[self.index]
        obj, action = context.view_layer.objects.get(problem.object), bpy.data.actions.get(problem.action)
        if obj is not None:
            if context.mode != 'OBJECT':
                bpy.ops.object.mode_set(mode='OBJECT')
            for other in context.selected_objects:
                other.select_set(False)
            obj.select_set(True)
            context.view_layer.objects.active = obj
        if action is not None:
            active = context.view_layer.objects.active
            if active is not None and active.type == 'ARMATURE':
                active.animation_data_create().action = action
        if problem.frame >= 0:
            context.scene.frame_set(problem.frame)
        return {'FINISHED'}


def wrapped(text, width):
    """`text` in lines of at most `width` characters: a panel's label is one line, cut at its edge."""
    line = ''
    for word in text.split():
        if line and len(line) + 1 + len(word) > width:
            yield line
            line = word
        else:
            line = f'{line} {word}'.strip()
    yield line


class WGF_PT_export(bpy.types.Panel):
    bl_label = 'libwgf'
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = 'libwgf'

    def draw(self, context):
        layout, settings = self.layout, context.scene.wgf_export
        layout.use_property_split = True
        layout.use_property_decorate = False
        column = layout.column()
        column.prop(settings, 'path', placeholder='Beside this file')
        column.prop(settings, 'what')
        if settings.what == 'COLLECTION':
            column.prop(settings, 'collection')
        column.prop(settings, 'clips')
        if settings.clips != 'NONE':
            column.prop(settings, 'events')
        column.prop(settings, 'textures')
        if settings.textures == 'OUTSIDE':
            column.prop(settings, 'folder', placeholder='textures, beside the .glb')
        column.prop(settings, 'deform')
        column.prop(settings, 'scene')
        if settings.scene:
            column.prop(settings, 'assets', placeholder='The folder named assets')
        row = layout.row()
        row.operator('wgf.check')
        row.operator('wgf.export')

        report = context.window_manager.wgf_report
        if not report.done:
            return
        if report.summary:
            layout.label(text=report.summary, icon='CHECKMARK')
        if report.problems:
            count = len(report.problems)
            layout.label(text=f'Problems ({count})', icon='ERROR')
        width = max(int(context.region.width / (7 * context.preferences.system.ui_scale)) - 4, 20)
        for index, problem in enumerate(report.problems):
            box = layout.box().column(align=True)
            box.scale_y = 0.8
            for line in wrapped(problem.text, width):
                box.label(text=line)
            if problem.object or problem.action:
                box.operator('wgf.go_to').index = index


class WGF_OT_add_behavior(bpy.types.Operator):
    bl_idname = 'wgf.add_behavior'
    bl_label = 'Add a behavior'
    bl_description = ('Adds the custom property behavior, whose text is the behavior\'s name. Its parameters are '
                      'custom properties too, behavior.speed for its speed')
    bl_options = {'UNDO'}

    def execute(self, context):
        context.object[scene_file.BEHAVIOR] = ''
        return {'FINISHED'}


class WGF_PT_object(bpy.types.Panel):
    bl_label = 'libwgf'
    bl_space_type = 'PROPERTIES'
    bl_region_type = 'WINDOW'
    bl_context = 'object'

    def draw(self, context):
        layout, obj = self.layout, context.object
        layout.use_property_split = True
        layout.use_property_decorate = False
        column = layout.column()
        column.prop(obj, 'hide_render', text='Hidden', toggle=False)
        column.prop(obj.wgf_object, 'collision')
        if obj.wgf_object.collision != 'NONE':
            column.prop(obj.wgf_object, 'shape')
        if bodies.is_shape(obj):
            of = bodies.owner(obj, context.scene.objects)
            column.label(text=f'The collision shape of {of.name}' if of is not None else 'A collision shape')
        if scene_file.BEHAVIOR in obj:
            column.prop(obj, f'["{scene_file.BEHAVIOR}"]', text='Behavior')
            for key in obj.keys():
                if key.startswith(scene_file.BEHAVIOR + '.'):
                    column.prop(obj, f'["{bpy.utils.escape_identifier(key)}"]', text=key[len(scene_file.BEHAVIOR) + 1:])
        else:
            column.operator('wgf.add_behavior')
        if not context.scene.wgf_export.scene:
            column.label(text='Written in a scene file alone', icon='INFO')


CLASSES = (WGF_OT_check, WGF_OT_export, WGF_OT_go_to, WGF_OT_add_behavior, WGF_PT_export, WGF_PT_object)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)


def unregister():
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)
