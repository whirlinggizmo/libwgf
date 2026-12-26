#!/usr/bin/env python3
"""Regenerate gfx's and the ui's committed shaders.

    tools/gen_shaders.py [--check]

Each shader in libwgf/gfx/src/shaders/ and libwgf/ui/src/shaders/, written once in
sokol-shdc's annotated GLSL, becomes the *.glsl.h beside it: the sources and reflection for every backend gfx runs on -- GL
4.1 natively and WebGL2 (GLSL 300 es) on the web -- each behind #if
defined(SOKOL_<backend>) (--ifdef), so a build carries only its own. The model shader's
variants are stored as the functions they share, each once (share_functions). Run it after
changing a shader, and commit the headers with it: building libwgf never runs
sokol-shdc. The pinned sokol-shdc comes from tools/setup_shdc.py, which downloads it
once. --check generates them into a scratch folder and fails when a committed header
differs (a shader changed without its header); where sokol-shdc can't be had (no
network, no binary for this machine), the check reports SKIPPING and passes, as checks do
(CONVENTIONS.md, "Tooling").

The custom shaders too (wgf_shader.h): each examples/shaders/*.glsl packed by the staged
wgf-pack-shader (dist/bin/<os>-<cpu>/, prepared by examples.pack_shader: this machine's
debug-headless variant staged first where there isn't one, sokol-shdc beside it) into
examples/assets/shaders/*.wgfshader, and the tests' beside their sources
(libwgf/gfx/tests/shaders/), committed, and verified current by --check the same way, as libwgt's
gen_shaders.py --examples does. Standard library only.
"""
import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import examples  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SHADERS = [ROOT / 'libwgf' / 'gfx' / 'src' / 'shaders', ROOT / 'libwgf' / 'ui' / 'src' / 'shaders']
# custom shaders' sources, and where each folder's are packed to
CUSTOM = [(ROOT / 'examples' / 'shaders', ROOT / 'examples' / 'assets' / 'shaders'),
          (ROOT / 'libwgf' / 'gfx' / 'tests' / 'shaders', ROOT / 'libwgf' / 'gfx' / 'tests' / 'shaders')]
SLANG = 'glsl410:glsl300es'
# the shaders whose fragment shaders are variants of one, stored as the functions they share (share_functions)
SHARED = {'wgf_gfx_model.glsl', 'wgf_gfx_model_decals.glsl'}
# those that share another's functions too, which is generated first: theirs alone are in their own header
BASE = {'wgf_gfx_model_decals.glsl': 'wgf_gfx_model.glsl'}
ARRAY = re.compile(r'(?:/\*\n(?:(?!\*/).)*?\*/\n)?#if defined\(SOKOL_(\w+)\)\n'
                   r'static const uint8_t (\w+)_source_(\w+)\[\d+\] = \{\n(.*?)\n\};\n#endif\n', re.S)
DESC = re.compile(r'static inline const sg_shader_desc\* \w+_shader_desc\(sg_backend backend\) \{\n.*?\n\}\n', re.S)
FUNCTION = re.compile(r'(?m)(?=^\S[^\n;]*\)\n\{)')  # where a function's definition starts, as sokol-shdc writes it
TEMPORARY = re.compile(r'\b_(\d+)\b')
# The model shader's lights for a part whose lights don't all have a highlight (wgf_gfx_model.glsl's lit_by): the
# function that calls the loops, and the loop with highlights. A fragment shader named fs_donor_* is compiled for
# its lit_by alone.
LIT_BY, LOOP_FULL = 'lit_by', 'lights_full'
DONOR = 'fs_donor'


def parts_of(text):
    """A GLSL source in parts, what is before its first function and then each function, so that a function two
    sources have is the same text in both. sokol-shdc numbers its temporaries through a whole source: each
    function's are numbered from its own first, and the source's own constants named apart from them."""
    parts = FUNCTION.split(text)
    constants = {}
    TEMPORARY.sub(lambda m: constants.setdefault(m.group(), f'shared_{len(constants)}'), parts[0])

    def renumbered(part):
        locals_ = {}
        return TEMPORARY.sub(lambda m: constants.get(m.group())
                             or locals_.setdefault(m.group(), f'_{len(locals_)}'), part)
    return [renumbered(part) for part in parts]


def share_functions(header, source, known):
    """Write `header`, generated from `source`, again with each backend's fragment shaders, which are variants of
    one, stored as the functions they are made of, each once: `<file>_text_<backend>`, the functions' text, one
    after another; `<file>_ends_<backend>`, where each ends; and `<shader>_parts_<backend>`, how many a fragment
    shader has and which, in order. The code that draws joins them (wgf_gfx_layer3d.c's fragment_source). Whole,
    the lit shader's 26 repeat each function up to 26 times, farther apart than gzip looks back. Of the
    programs, the first of each vertex shader is described, without its fragment shader's text: another differs
    in what it doesn't declare alone. And `<file>_lights_<backend>`, for a shader with LIT_BY: the parts
    the layer swaps and leaves out for a draw without a highlight. `known` has the parts of each header generated
    before, by its source's name and backend: one with a BASE lists the base's parts by their numbers there, and
    contains only its own, numbered after them."""
    text = header.read_text(encoding='utf-8')
    stem = header.name.split('.')[0]
    backends = {}
    for guard, name, backend, body in ARRAY.findall(text):
        if name.startswith('fs_'):
            glsl = bytes(int(byte, 16) for byte in re.findall(r'0x[0-9a-f]{2}', body)).rstrip(b'\0').decode()
            backends.setdefault((guard, backend), []).append((name, parts_of(glsl)))
    text = ARRAY.sub(lambda m: '' if m.group(2).startswith('fs_') else m.group(), text)
    seen = set()

    def described(match):
        vertex = re.search(r'desc\.vertex_func\.source = \(const char\*\)(\w+?)_source_', match.group()).group(1)
        if vertex in seen:
            return ''
        seen.add(vertex)
        return re.sub(r' *desc\.fragment_func\.source = [^\n]*\n', '', match.group())
    # the programs in the order the shader's file has them, not the header's, which is their names'
    order = re.findall(r'(?m)^@program (\w+)', source.read_text(encoding='utf-8'))
    kept = DESC.findall(text)
    kept.sort(key=lambda d: order.index(re.search(r'\* (\w+)_shader_desc', d).group(1)))
    text = DESC.sub('', text).rstrip('\n') + '\n'
    for (guard, backend), sources in backends.items():
        base = known.get((BASE.get(source.name), backend), {})
        numbers, lines = dict(base), []
        named = {}  # a part that defines one of the light loop's functions: the shaders that have it
        for name, parts in sources:
            which = [numbers.setdefault(part, len(numbers)) for part in parts]
            for part, number in zip(parts, which):
                defined = re.match(r'(?:highp )?vec3 (\w+)\(', part)
                if defined and defined.group(1) in (LIT_BY, LOOP_FULL):
                    named.setdefault((defined.group(1), number), []).append(name)
            if name.startswith(DONOR):
                continue  # its functions are what it is for
            lines.append(f'static const uint8_t {name}_parts_{backend}[{len(which) + 1}] = '
                         f'{{{", ".join(map(str, [len(which)] + which))}}};')
        assert len(numbers) < 256, 'a part is a byte'
        data, ends = b'', []
        text += f'#if defined(SOKOL_{guard})\n'
        for number, part in list(enumerate(numbers))[len(base):]:
            data += part.encode()
            ends.append(len(data))
            text += f'/* part {number}\n' + ''.join(f'    {line}'.rstrip() + '\n' for line in part.split('\n')) + '*/\n'
        text += f'static const uint8_t {stem}_text_{backend}[{len(data)}] = {{\n'
        text += ''.join('    ' + ','.join(f'0x{byte:02x}' for byte in data[i:i + 16]) + ',\n'
                        for i in range(0, len(data), 16)) + '};\n'
        text += f'static const uint32_t {stem}_ends_{backend}[{len(ends)}] = {{{", ".join(map(str, ends))}}};\n'
        known[(source.name, backend)] = numbers
        if named and not base:
            # lit_by as some of a part's lights have a highlight, and as none has (the donor's); then every
            # loop with highlights, which a part without any leaves out
            def one(function, among):
                found = [number for (name, number), users in named.items() if name == function and among(users)]
                assert len(found) == 1, (function, found)
                return found[0]
            swap = [one(LIT_BY, lambda users: not any(u.startswith(DONOR) for u in users)),
                    one(LIT_BY, lambda users: any(u.startswith(DONOR) for u in users))]
            swap += sorted(number for (name, number) in named if name == LOOP_FULL)
            text += f'static const uint8_t {stem}_lights_{backend}[{len(swap)}] = {{{", ".join(map(str, swap))}}};\n'
        text += '\n'.join(lines) + '\n#endif\n'
    header.write_text(text + ''.join(filter(None, map(lambda d: DESC.sub(described, d), kept))), encoding='utf-8')




def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='fail when a committed header is stale')
    opts = parser.parse_args()
    found = subprocess.run([sys.executable, str(ROOT / 'tools' / 'setup_shdc.py')], stdout=subprocess.PIPE, text=True)
    if found.returncode != 0:
        if opts.check:
            print('gen_shaders: SKIPPING the check (no sokol-shdc to be had: setup_shdc.py reported why)')
            return 0
        return found.returncode
    shdc = found.stdout.strip()
    try:
        packer = examples.pack_shader()
    except RuntimeError as e:
        print(f'gen_shaders: no wgf-pack-shader: {e}')
        return 1
    stale, known = [], {}
    with tempfile.TemporaryDirectory() as scratch:
        for source in sorted(source for folder in SHADERS for source in folder.glob('*.glsl')):
            if '@program' not in source.read_text(encoding='utf-8'):
                continue  # blocks the others include (wgf_gfx_display.glsl), no program of its own
            header = source.with_name(source.name + '.h')
            out = Path(scratch) / header.name if opts.check else header
            done = subprocess.run([shdc, '-i', source.name, '-o', str(out), '-l', SLANG, '--ifdef',
                                   '--no-log-cmdline'], cwd=source.parent)
            if done.returncode != 0:
                print(f'gen_shaders: {source.relative_to(ROOT)} failed')
                return 1
            if source.name in SHARED:
                share_functions(out, source, known)
            if opts.check and (not header.exists() or header.read_bytes() != out.read_bytes()):
                stale.append(str(header.relative_to(ROOT)))
            elif not opts.check:
                print(f'gen_shaders: {header.relative_to(ROOT)}')
        for source in sorted(source for folder, _ in CUSTOM for source in folder.glob('*.glsl')):
            packed = dict(CUSTOM)[source.parent] / (source.stem + '.wgfshader')
            out = Path(scratch) / packed.name if opts.check else packed
            done = subprocess.run([str(packer), str(source), '-o', str(out)],
                                  stdout=subprocess.DEVNULL if opts.check else None)
            if done.returncode != 0:
                print(f'gen_shaders: {source.relative_to(ROOT)} failed')
                return 1
            if opts.check and (not packed.exists() or packed.read_bytes() != out.read_bytes()):
                stale.append(str(packed.relative_to(ROOT)))
    if stale:
        print('gen_shaders: stale (run tools/gen_shaders.py and commit): ' + ', '.join(stale))
        return 1
    if opts.check:
        print('gen_shaders: every shader header and packed example shader is current')
    return 0


if __name__ == '__main__':
    sys.exit(main())
