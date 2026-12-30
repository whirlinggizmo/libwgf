"""`blender -b FILE.blend --command wgf_export`: the panel's export, with the settings the file retains."""
import argparse
import sys

import bpy

from . import check, events, export, settings as choices


def options(argv):
    parser = argparse.ArgumentParser(
        prog='blender -b FILE.blend --command wgf_export',
        description='Exports the file for a libwgf game, with the settings of its libwgf panel. An option here '
                    'replaces a setting for this run alone.')
    parser.add_argument('--out', default='', metavar='PATH', help='the .glb to write')
    parser.add_argument('--strict', action='store_true',
                        help='write nothing, and exit with 1, where a problem is found (one found only in writing: exit with 1)')
    parser.add_argument('--check', action='store_true', help='find problems alone, and write nothing')
    parser.add_argument('--clips', type=str.upper, choices=[c[0] for c in choices.CLIPS])
    parser.add_argument('--events', type=str.upper, choices=[c[0] for c in choices.EVENTS])
    parser.add_argument('--textures', type=str.upper, choices=[c[0] for c in choices.TEXTURES])
    parser.add_argument('--folder', metavar='PATH', help='where images kept outside the .glb are written')
    parser.add_argument('--collection', metavar='NAME', help='export one collection')
    parser.add_argument('--scene', action='store_true', help='write a scene file beside the .glb')
    parser.add_argument('--assets', metavar='PATH', help='the game\'s assets folder, which the .glb is in')
    return parser.parse_args(argv)


def main(argv):
    try:
        args = options(argv)
    except SystemExit as stop:  # --help, or an option it hasn't
        return int(stop.code or 0)
    settings = bpy.context.scene.wgf_export  # changed in memory alone: the .blend isn't saved
    if args.clips:
        settings.clips = args.clips
    if args.events:
        settings.events = args.events
    if args.textures:
        settings.textures = args.textures
    if args.folder:
        settings.folder = args.folder
    if args.scene:
        settings.scene = True
    if args.assets:
        settings.assets = args.assets
    if args.collection:
        settings.collection = bpy.data.collections.get(args.collection)
        settings.what = 'COLLECTION'
        if settings.collection is None:
            print(f'wgf_export: no collection is named {args.collection}', file=sys.stderr)
            return 1
    problems = check.run(settings, bpy.context.scene, args.out)
    for problem in problems:
        print(f'wgf_export: warning: {problem.text}')
    if args.check or (args.strict and problems):
        print(f'wgf_export: problems ({len(problems)}); nothing written')
        return 1 if problems and args.strict else 0
    try:
        made = export.run(settings, args.out)
    except export.Refused as why:
        print(f'wgf_export: {why}', file=sys.stderr)
        return 1
    for problem in made.problems:
        print(f'wgf_export: warning: {problem.text}')
    if settings.clips != 'NONE' and not made.clips and not made.problems:
        print('wgf_export: no clips found, events skipped')
    for name, extras in made.clips:
        listed = ', '.join(f'{key[len(events.PREFIX):]} {at}' for key, at in extras.items())
        print(f'wgf_export: clip {name}' + (f': {listed}' if listed else ''))
    for path in made.placed.new + made.placed.changed if made.placed is not None else ():
        print(f'wgf_export: {"new" if path in made.placed.new else "changed"} texture {path}')
    for name in dict.fromkeys(made.scene.hidden) if made.scene is not None else ():
        print(f'wgf_export: hidden {name}')
    print(f'wgf_export: wrote {made.path} ({export.summary(made)})')
    return 1 if made.problems and args.strict else 0
