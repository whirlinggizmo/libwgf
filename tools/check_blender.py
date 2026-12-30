#!/usr/bin/env python3
"""Check the Blender add-on (tools/blender/libwgf_export/) in Blender itself: packed
(tools/pack_blender.py), installed as a person installs it, and run by its command on a scene made for
it (tools/blender/fixture.py).

    tools/check_blender.py [--blender PATH ...]

It checks the clips and events of the .glb written, in each of the add-on's ways to make clips; that
an event is at its marker's time where a clip doesn't start at frame 0, and in each repeat of an NLA
strip; each problem Check finds; a level's scene file, line by line (tools/blender/fixture_scene.py, .scene); images kept outside the .glb, shared by two models (tools/blender/fixture_textures.py);
and that --strict doesn't write a file. Blender runs with a profile of its
own in a temporary folder, so a person's preferences and add-ons aren't read or changed.

--blender names a Blender, once for each to check; without it, `blender` on PATH, and where there
isn't one the check is skipped (exit 77). Standard library only."""
import argparse
import difflib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SECONDS = 180
ATTACK = {'event.step': [0.0, 1.0], 'event.hit': 0.433333, 'event.épée': 0.666667}
WALK = {'event.step': 0.5}
BOTH = {'Attack': ATTACK, 'Walk': WALK}
RUNS = [  # a scene, the options, and each clip's events
    ('one', [], BOTH),
    ('one', ['--clips', 'nla'], {'Strike': ATTACK, 'Walk_Twice': {'event.step': [0.5, 1.5]}}),
    ('one', ['--clips', 'timeline'], {'Scene': {'event.cut': 1.0}}),
    ('one', ['--events', 'none'], {'Attack': {}, 'Walk': {}}),
    ('one', ['--clips', 'none'], {}),
    ('two', [], BOTH),
    ('two', ['--clips', 'every'], {**BOTH, 'Spare': {}})]
PROBLEMS = ['marker "late" (frame 90) is past the clip\'s end (frame 40)', 'marker "hit" (frame 23) is there twice',
            'marker "early" (frame 2) is before the clip\'s start (frame 10)', 'marker "épée" (frame 30) has letters',
            'a marker (frame 3) has no name', 'Scene markers (1)', 'Image Skin is at /home/someone/skin.png',
            'Image Skin is missing', 'Body has shape keys', 'vertices moved by more than 4 bones (1)',
            'Body is hidden in renders']
SCENE_PROBLEMS = ['Drum: its rigid body\'s shape is a cylinder', 'Lift: its libwgf setting (kinematic) is used',
                  'Ghost: its libwgf setting (none) is used', 'behavior.odd key isn\'t a parameter\'s name',
                  'Lamp is a light hidden in renders', 'Épée isn\'t in the scene file']


def document_of(glb):
    """A .glb's JSON; ValueError where the file isn't one: its lengths, its chunks."""
    data = glb.read_bytes()
    magic, version, length, size, kind = struct.unpack('<4sIII4s', data[:20])
    if (magic, version, length, kind) != (b'glTF', 2, len(data), b'JSON') or size % 4 != 0:
        raise ValueError(f'{glb.name} isn\'t a .glb')
    document, rest = json.loads(data[20:20 + size]), data[20 + size:]
    if document.get('buffers'):
        binary, kind = struct.unpack('<I4s', rest[:8])
        if kind != b'BIN\0' or binary != len(rest) - 8 or binary < document['buffers'][0]['byteLength']:
            raise ValueError(f'{glb.name}\'s bytes aren\'t its buffer\'s')
    return document


def clips_of(glb):
    """A .glb's clips, each one's name with its extras."""
    return {clip['name']: clip.get('extras', {}) for clip in document_of(glb).get('animations', [])}


def check_still(run, work):
    """The problems with a model without clips, which isn't one, and with one whose animation isn't written."""
    problems, glb = [], work / 'still.glb'
    for scene in ('still', 'moved'):
        run('-b', '--factory-startup', '-P', ROOT / 'tools' / 'blender' / 'fixture_still.py', '--', scene,
            work / f'{scene}.blend')
    for scene, clips in (*(('still', c) for c in ('none', 'actions', 'every', 'nla', 'timeline')), ('moved', 'none'),
                         ('moved', 'nla')):
        glb.unlink(missing_ok=True)
        ran = run('-b', work / f'{scene}.blend', '--command', 'wgf_export', '--strict', '--clips', clips, '--out', glb)
        lost = (scene, clips) == ('moved', 'nla')
        if ran.returncode != int(lost) or not glb.exists() or ('no clip was made' in ran.stdout) != lost:
            problems.append(f'{scene} --clips {clips}: exit {ran.returncode}, {"a" if glb.exists() else "no"} file: '
                            f'{ran.stdout[-600:]}')
        elif clips_of(glb) or ('no clips found, events skipped' in ran.stdout) != (clips != 'none' and not lost):
            problems.append(f'{scene} --clips {clips}: clips {clips_of(glb)}, or not noted: {ran.stdout[-600:]}')
    return problems


def check_textures(run, work):
    """The problems with images kept outside: placed, shared by two models, and written again."""
    problems, scene = [], work / 'textures.blend'
    made = run('-b', '--factory-startup', '-P', ROOT / 'tools' / 'blender' / 'fixture_textures.py', '--', scene)
    if not scene.exists():
        return [f'the scene of images wasn\'t made: {made.stdout[-600:]}']
    folder, uris = work / 'shared', ['../shared/Skin%20Tone.png', '../shared/Skin%20Tone-1.png']
    for name in ('one', 'two'):
        glb = work / 'models' / f'{name}.glb'
        ran = run('-b', scene, '--command', 'wgf_export', '--out', glb, '--textures', 'outside', '--folder', folder)
        if ran.returncode != 0 or not glb.exists():
            problems.append(f'textures, {name}: exit {ran.returncode}: {ran.stdout[-600:]}')
            continue
        images = document_of(glb).get('images', [])
        if sorted({i.get('uri') for i in images}) != sorted(uris) or any('bufferView' in i for i in images):
            problems.append(f'textures, {name}: images {images}, not at {uris}')
        if 'textures (2, changed 0)' not in ran.stdout or 'Two different images are named Skin Tone' not in ran.stdout:
            problems.append(f'textures, {name}: not reported as they are: {ran.stdout[-600:]}')
        if ('new texture' in ran.stdout) != (name == 'one'):
            problems.append(f'textures, {name}: a new texture was{"" if name == "two" else "n\'t"} reported')
    if sorted(p.name for p in folder.iterdir()) != ['Skin Tone-1.png', 'Skin Tone.png']:
        problems.append(f'textures: the folder has {sorted(p.name for p in folder.iterdir())}')
    (folder / 'Skin Tone.png').write_bytes(b'another')
    again = run('-b', scene, '--command', 'wgf_export', '--out', work / 'models' / 'one.glb', '--textures', 'outside',
                '--folder', folder)
    if 'changed 1)' not in again.stdout or (folder / 'Skin Tone.png').read_bytes()[:4] != b'\x89PNG':
        problems.append(f'textures: a changed file wasn\'t written again, or not reported: {again.stdout[-600:]}')
    inside = run('-b', scene, '--command', 'wgf_export', '--out', work / 'inside.glb')
    if any('uri' in i for i in document_of(work / 'inside.glb').get('images', [])):
        problems.append(f'textures: kept inside, they have files: {inside.stdout[-600:]}')
    return problems


def check_scene(run, work):
    """The problems with a level's scene file: its lines, what Check finds, and when it isn't written."""
    problems, scene, glb = [], work / 'level.blend', work / 'assets' / 'levels' / 'my crypt.glb'
    torch = work / 'torch.blend'
    run('-b', '-P', ROOT / 'tools' / 'blender' / 'fixture_torch.py', '--', torch)
    made = run('-b', '-P', ROOT / 'tools' / 'blender' / 'fixture_scene.py', '--', torch, scene)
    if not scene.exists():
        return [f'the level wasn\'t made: {made.stdout[-600:]}']
    early = run('-b', scene, '--command', 'wgf_export', '--scene', '--check', '--out', glb)
    if early.stdout.count('torch.blend, which it places, has no scene file yet') != 2:
        problems.append(f'scene file: a linked file not exported yet wasn\'t reported: {early.stdout[-900:]}')
    piece = run('-b', torch, '--command', 'wgf_export')
    if not (work / 'assets' / 'props' / 'torch.scene').exists():
        problems.append(f'scene file: the linked file\'s own wasn\'t written: {piece.stdout[-900:]}')
    beside = glb.with_suffix('.scene')
    for time in ('first', 'second'):  # written over its own
        ran = run('-b', scene, '--command', 'wgf_export', '--scene', '--out', glb)
        if ran.returncode != 0 or not beside.exists():
            return [*problems, f'scene file, the {time} time: exit {ran.returncode}: {ran.stdout[-600:]}']
    expected = (ROOT / 'tools' / 'blender' / 'fixture_scene.scene').read_text(encoding='utf-8')
    if beside.read_text(encoding='utf-8') != expected:
        problems += ['scene file: not as it was: ' + line for line in difflib.unified_diff(
            expected.splitlines(), beside.read_text(encoding='utf-8').splitlines(), lineterm='', n=0)]
    names = {node.get('name') for node in document_of(glb)['nodes']}
    if 'Post' in names or not {'Lit0', 'Lit1', 'Pillar'} <= names:
        problems.append(f'scene file: the .glb has a copy of what is linked, or not what places it: {sorted(names)}')
    problems += [f'scene file: Check didn\'t find: {p}' for p in SCENE_PROBLEMS if p not in ran.stdout]
    if ran.stdout.count('wgf_export: warning:') != len(SCENE_PROBLEMS):
        problems.append(f'scene file: other problems found: {ran.stdout[-1500:]}')
    beside.write_text('wgf-scene 2\n# by hand\n', encoding='utf-8')
    kept = run('-b', scene, '--command', 'wgf_export', '--scene', '--out', glb)
    if kept.returncode != 1 or 'by hand' not in beside.read_text(encoding='utf-8'):
        problems.append(f'scene file: one written by hand was replaced: exit {kept.returncode}')
    away = run('-b', scene, '--command', 'wgf_export', '--scene', '--out', work / 'away.glb')
    if away.returncode != 1 or (work / 'away.glb').exists() or 'isn\'t in it' not in away.stdout:
        problems.append(f'scene file: written away from an assets folder: exit {away.returncode}')
    named = run('-b', scene, '--command', 'wgf_export', '--scene', '--out', work / 'away.glb', '--assets', work)
    if named.returncode != 0 or 'model path="away.glb"' not in (work / 'away.scene').read_text(encoding='utf-8'):
        problems.append(f'scene file: --assets: {named.stdout[-600:]}')
    return problems


def check(blender, work):
    """The problems with the add-on in one Blender."""
    env = {**os.environ, 'BLENDER_USER_RESOURCES': str(work / 'profile'), 'PYTHONIOENCODING': 'utf-8'}
    (work / 'profile').mkdir()
    faults = []

    def run(*args):
        ran = subprocess.run([blender, *map(str, args)], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=SECONDS)
        # Blender's exporter only logs what goes wrong in an add-on's part of it
        faults.extend(f'{" ".join(map(str, args[-4:]))}: {line}' for line in ran.stdout.splitlines()
                      if 'Extension hook' in line)
        return ran

    packed = work / 'libwgf_export.zip'
    subprocess.run([sys.executable, ROOT / 'tools' / 'pack_blender.py', packed], check=True)
    installed = run('--command', 'extension', 'install-file', '-r', 'user_default', '-e', packed)
    if installed.returncode != 0:
        return [f'not installed: {installed.stdout[-600:]}']
    for scene, more in (('one', []), ('two', ['two'])):
        made = run('-b', '--factory-startup', '-P', ROOT / 'tools' / 'blender' / 'fixture.py', '--', *more,
                   work / f'{scene}.blend')
        if not (work / f'{scene}.blend').exists():
            return [f'the scene wasn\'t made: {made.stdout[-600:]}']
    problems, glb = [], work / 'out.glb'
    for scene, options, expected in RUNS:
        label = ' '.join([scene, *options])
        glb.unlink(missing_ok=True)
        ran = run('-b', work / f'{scene}.blend', '--command', 'wgf_export', '--out', glb, *options)
        if ran.returncode != 0 or not glb.exists():
            problems.append(f'{label}: exit {ran.returncode}, {"a" if glb.exists() else "no"} file: '
                            f'{ran.stdout[-600:]}')
            continue
        if clips_of(glb) != expected:
            problems.append(f'{label}: clips {clips_of(glb)}, not {expected}')
        if (scene, options) == ('one', []):
            problems += [f'{label}: Check didn\'t find: {p}' for p in PROBLEMS if p not in ran.stdout]
        spare = 'Actions no object uses (1) won\'t be written: Spare' in ran.stdout
        if spare != ((scene, options) == ('two', [])):
            problems.append(f'{label}: an action left out was{"" if spare else "n\'t"} reported')
    problems += check_still(run, work)
    problems += check_textures(run, work)
    problems += check_scene(run, work)
    glb.unlink(missing_ok=True)
    strict = run('-b', work / 'one.blend', '--command', 'wgf_export', '--strict', '--out', glb)
    if strict.returncode != 1 or glb.exists():
        problems.append(f'--strict: exit {strict.returncode}, {"a" if glb.exists() else "no"} file, with problems '
                        'found')
    return problems + faults


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--blender', action='append', default=[], metavar='PATH', help='a Blender to check it in')
    named = parser.parse_args().blender or [b for b in [shutil.which('blender')] if b]
    if not named:
        print('check_blender: SKIP: no blender on PATH (--blender PATH)')
        return 77
    failed = False
    for blender in named:
        version = subprocess.run([blender, '--version'], capture_output=True, text=True,
                                 timeout=SECONDS).stdout.split('\n')[0]
        with tempfile.TemporaryDirectory(prefix='wgf-blender-') as work:
            problems = check(blender, Path(work))
        for problem in problems:
            print(f'check_blender: FAIL: {version}: {problem}')
        failed = failed or bool(problems)
        if not problems:
            print(f'check_blender: PASS: {version}: exports ({len(RUNS)}), problems found ({len(PROBLEMS) + len(SCENE_PROBLEMS)})')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
