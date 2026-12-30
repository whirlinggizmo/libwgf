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
                        help='write nothing, and exit with 1, where a problem is found')
    parser.add_argument('--check', action='store_true', help='find problems alone, and write nothing')
    parser.add_argument('--clips', type=str.upper, choices=[c[0] for c in choices.CLIPS])
    parser.add_argument('--events', type=str.upper, choices=[c[0] for c in choices.EVENTS])
    parser.add_argument('--collection', metavar='NAME', help='export one collection')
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
    if args.collection:
        settings.collection = bpy.data.collections.get(args.collection)
        settings.what = 'COLLECTION'
        if settings.collection is None:
            print(f'wgf_export: no collection is named {args.collection}', file=sys.stderr)
            return 1
    problems = check.run(settings, bpy.context.scene)
    for problem in problems:
        print(f'wgf_export: warning: {problem.text}')
    if args.check or (args.strict and problems):
        print(f'wgf_export: problems ({len(problems)}); nothing written')
        return 1 if problems and args.strict else 0
    try:
        path, clips = export.run(settings, args.out)
    except export.Refused as why:
        print(f'wgf_export: {why}', file=sys.stderr)
        return 1
    for name, extras in clips:
        listed = ', '.join(f'{key[len(events.PREFIX):]} {at}' for key, at in extras.items())
        print(f'wgf_export: clip {name}' + (f': {listed}' if listed else ''))
    print(f'wgf_export: wrote {path} ({export.summary(path, clips)})')
    return 0
