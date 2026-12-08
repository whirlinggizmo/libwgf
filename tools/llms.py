"""libwgf's index for agents, as llms.txt (llmstxt.org; PixiJS's is the model): a line a type
of the JS binding's typed layer (wgf-typed.js), by layer, and a line a C example, each its link and its doc's first
sentence, from the headers as tools/headers.py reads them and the types as tools/mapping.py
places them. tools/gen_apidoc.py writes it beside the API reference, linking its pages;
tools/run_entrant.py into a trial entrant's docs/, linking its copies. Standard library only."""
from pathlib import Path

import headers
import mapping

ROOT = Path(__file__).resolve().parents[1]


def layer_of(header):
    """libwgf/gfx/include/wgf_model.h -> 'gfx'; include/wgf.h -> 'libwgf'."""
    parts = Path(header).parts
    return parts[1] if len(parts) > 3 and parts[0] == headers.LAYER_ROOT else 'libwgf'


def layer_order():
    return ['libwgf'] + list(headers.LAYERS)


LAYER_ROLES = {  # docs/CONVENTIONS.md's layer table, its "Role" column
    'libwgf': 'the version', 'math': 'vectors, matrices, and the math on them',
    'core': 'handles, logging, time, files, loading, resources, probes, random numbers',
    'platform': 'the window, its events, input, an autopilot\'s input', 'asset': 'where a resource\'s file comes from',
    'gfx': 'drawing', 'audio': 'sounds and voices', 'ecs': 'components and behaviors on actors, systems, scene files',
    'physics2d': 'bodies, sensors, and joints in 2D, on Box2D',
    'physics3d': 'bodies, sensors, and wheeled vehicles, on Jolt', 'ui': 'layout and widgets',
    'app': 'the runtime: run, the loop, ticks'}


def first_sentence(text, most=180):
    """A doc's first sentence, on one line, cut at a colon or a comma past `most` characters."""
    flat = ' '.join(text.split())
    at = flat.find(': a handle of kind')
    if at > 0:
        flat = flat[:at] + '.'
    at = flat.find('. ')
    if at > 0:
        flat = flat[:at + 1]
    for mark in (': ', ', ', ' '):
        if len(flat) <= most:
            break
        at = flat.find(mark, 60)
        if 0 < at < most:
            flat = flat[:at] + '...'
    return flat


def listed(names, most=8):
    return ', '.join(f'`{n}`' for n in names[:most]) + (', ...' if len(names) > most else '')


def example_doc(path):
    """A C example's own comment: the first block comment in its main.c."""
    text = path.read_text(encoding='utf-8')
    start = text.find('/*')
    return text[start + 2:text.find('*/', start)].replace('\n *', '\n') if start >= 0 else ''


def index(api, type_link, example_link, readme_link, root=ROOT):
    """The index's text for the API `api` (headers.read's): type_link(name), example_link(name),
    and readme_link (the JS binding's README, which states what its runtime provides) are the links;
    `root` is the checkout whose examples it reads."""
    binding = mapping.Binding(api)
    members, enum_types = {}, {typed: cname for cname, typed in binding.enums.items()}
    layers = {}
    for f in binding.functions:
        if f.name in mapping.SKIPPED:
            continue
        try:
            typed, member, _ = binding.place(f)
        except mapping.MapError:
            continue
        if typed not in members:
            layers.setdefault(layer_of(f.header), []).append(typed)
        members.setdefault(typed, []).append(member)
    for typed, cname in enum_types.items():
        if typed not in members:
            layers.setdefault(layer_of(api.enums[cname].header), []).append(typed)
    class_docs = binding.class_docs()
    lines = ['# libwgf', '',
             '> libwgf is a C framework for games, natively and on the web. This is its JS binding\'s typed layer, '
             '`wgf-typed.js` (`import { Actor, Window, attach } from "./wgf-typed.js";`), with TypeScript\'s declarations '
             'beside it: each kind of handle is an object of its calls, the handle first (`Actor.setPosition(actor, x, y, '
             'z)`), each header\'s other calls an object of its own (`Window.setTitle`, `Keyboard.isDown`), and each enum '
             'an object of its values (`KeyboardKey.SPACE`). An application creates the web host (`createWgfHost` from '
             '`./wgf-host.js`), attaches the binding to it (`attach(host)`), and starts with '
             '`App.run(init, tick, frame, shutdown)`.', '',
             'Each line names a type, links its page (every call there with its doc comment), and states what it is '
             'for. Read the types a task needs, and the C examples for how the calls fit together: the names are the C '
             'calls\' own (`wgf_sprite_set_texture` is `Sprite.setTexture`).', '',
             '## runtime (the binding\'s own)', '',
             f'- [the JS binding]({readme_link}): creating the host and attaching to it, `App.run`, a behavior (a '
             'class extending `Behavior` on an actor), vectors filled in place, and what a release trims.']
    for layer in (name for name in layer_order() if name in layers):
        lines += ['', f'## {layer}: {LAYER_ROLES.get(layer, "")}', '']
        said = set()
        for typed in sorted(layers[layer]):
            if typed in enum_types:
                cname = enum_types[typed]
                line = first_sentence(api.enums[cname].doc or '')
                values = 'its values ' + listed([short for short, _, _ in mapping.enum_members(binding, cname)])
                line = f'{line} An enum, {values}.' if line and line not in said else f'An enum, {values}.'
            else:
                line = first_sentence(class_docs.get(typed) or '')
                calls = listed(members.get(typed, []))
                line = line if line and line not in said else f'Calls: {calls}.'
            said.add(line)
            lines.append(f'- [{typed}]({type_link(typed)}): {line}')
    lines += ['', '## examples, in C', '']
    for example in sorted(p for p in (root / 'examples' / 'c').iterdir() if (p / 'main.c').exists()):
        lines.append(f'- [{example.name}]({example_link(example.name)}): {first_sentence(example_doc(example / "main.c"))}')
    return '\n'.join(lines) + '\n'


def index_c(api, header_link, example_link, root=ROOT):
    """The index for C: a line a public header, by layer, its link and what it is for (its
    overview's first sentence, else its first type's or first call's), then a line a C
    example. header_link(file name) and example_link(name) provide the links."""
    by_layer, first = {}, {}
    for header in api.headers:
        by_layer.setdefault(layer_of(header), []).append(header)
    for name, (_, header) in api.typedefs.items():  # a kind's typedef states what the header is for
        if api.type_docs.get(name):
            first.setdefault(header, api.type_docs[name])
    for e in api.enums.values():
        if e.doc:
            first.setdefault(e.header, e.doc)
    for f in api.functions.values():
        if f.doc:
            first.setdefault(f.header, f.doc)
    lines = ['# libwgf', '',
             '> libwgf is a C framework for games, natively and on the web. An application includes the headers it uses '
             '(`#include "wgf_app.h"`), and starts with `wgf_app_run(init, tick, frame, shutdown, user)`. A handle is '
             'an integer typed by its kind (`wgf_actor_t`, `wgf_texture_t`); 0 is none.', '',
             'Each line names a header, links it (every call there with its comment above it), and states what it is '
             'for. Read the headers a task needs, and the examples for how the calls fit together.', '']
    for layer in (name for name in layer_order() if name in by_layer):
        lines += ['', f'## {layer}: {LAYER_ROLES.get(layer, "")}', '']
        for header in sorted(by_layer[layer], key=lambda h: Path(h).name):
            name = Path(header).name
            line = first_sentence(api.overviews.get(header) or first.get(header) or '')
            lines.append(f'- [{name}]({header_link(name)}): {line}' if line else f'- [{name}]({header_link(name)})')
    lines += ['', '## examples', '']
    for example in sorted(p for p in (root / 'examples' / 'c').iterdir() if (p / 'main.c').exists()):
        lines.append(f'- [{example.name}]({example_link(example.name)}): {first_sentence(example_doc(example / "main.c"))}')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('llms.py: a module the other tools import: there isn\'t anything to run')
