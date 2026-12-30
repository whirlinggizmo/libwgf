"""Exports what a `.blend` holds as a glTF file a libwgf game loads: from a panel in the 3D view's
sidebar, or `blender -b FILE.blend --command wgf_export`, with the same settings, which the file
retains. Blender's own glTF exporter writes the file; this chooses its options, checks what a game
wouldn't load as it looks here, and writes a clip's markers as the events libwgf reads
(wgf_mesh.h, wgf_mesh_add_animation_event)."""
import bpy

from . import command, events, panel, settings

glTF2ExportUserExtension = events.Extension  # what Blender's exporter looks for in each add-on

PARTS = (settings, panel)
registered_command = None


def register():
    global registered_command
    for part in PARTS:
        part.register()
    registered_command = bpy.utils.register_cli_command('wgf_export', command.main)


def unregister():
    bpy.utils.unregister_cli_command(registered_command)
    for part in reversed(PARTS):
        part.unregister()
