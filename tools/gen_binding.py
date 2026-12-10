#!/usr/bin/env python3
"""Generate the JS binding, the API as JSON, and the full host's exports from the public
headers.

    tools/gen_binding.py [--check]

Reads every public header through clang (tools/headers.py) and writes bindings/js/wgf.js
and wgf.d.ts, the JS binding (tools/jsbinding.py), and wgf-typed.js and wgf-typed.d.ts, its
typed layer (tools/jstyped.py); bindings/libwgf-api.json, the API as JSON for a binding made outside
libwgf (tools/apijson.py); and hosts/web/exports.json, the full host's exports. One name
per C call: every exported call is exactly one member of the typed layer, or listed in
SKIPPED (tools/mapping.py, the model the generator writes from) with its reason
(docs/BINDINGS.md). Every generated file states so at its top; --check doesn't write anything, and
fails when one is stale or missing. A call it can't map stops it, named; so does a #define
of a shape libwgf-api.json doesn't state (apijson.constants), a view's member that would
hide its kind's (mapping.Binding.hidden_members), and a name on a typed object that would be
two things (mapping.Binding.clashes: a facet's getter named as an actor's method). Standard
library only.
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import apijson  # noqa: E402
import headers  # noqa: E402
import jsbinding  # noqa: E402
import jstyped  # noqa: E402
from mapping import SKIPPED, Binding, MapError, enum_members, spelled  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
EXPORTS = ROOT / 'hosts' / 'web' / 'exports.json'
MARK = jsbinding.MARK

# The JS binding's calls into the host besides the API's: retained by every host.
HOST_EXTRA = jsbinding.LIBRARY

# Members written here rather than generated, a type's sugar over its calls, in the typed JS
# layer (tools/jstyped.py's): {type: [(member, doc, the calls it makes, its JS line, its declared
# signature, whether a method)]}.
SPAWN_PREFAB_DOC = (
    'Spawns the prefab `name` (findPrefab) under `parent`: placed at (x, y, z), turned `angle`, and '
    'snapped when a place is given (Prefab.spawnAt), else at the prefab\'s own transform (Prefab.spawn). It looks '
    'the prefab up on every call: a hot path finds it once and keeps it. Returns null as those calls return 0.')
JS_EXTRAS = {
    'SceneFile': [('spawnPrefab', SPAWN_PREFAB_DOC,
                   ('wgf_scene_file_find_prefab', 'wgf_prefab_spawn', 'wgf_prefab_spawn_at', 'wgf_actor_get_kind'),
                   'spawnPrefab(name, parent, x, y, z, angle) { const prefab = raw.wgf_scene_file_find_prefab(this.handle, '
                   'name); return wrapActor(x === undefined ? raw.wgf_prefab_spawn(prefab, unwrap(parent)) '
                   ': raw.wgf_prefab_spawn_at(prefab, unwrap(parent), x, y ?? 0, z ?? 0, angle ?? 0)); }',
                   '(name: string | null, parent: Actor | null, x?: number, y?: number, z?: number, angle?: number): '
                   'Actor | null', True)],
}


def typed_layout(binding, with_skipped=False):
    """The typed layer's shape: each type's members
    as (member, C name), in the headers' order; which types are a handle kind's (or over
    one), with that kind's C type; and the enums' members."""
    over = binding.over()
    kinds = {typed: ctype for ctype, typed in binding.kinds.items()}
    members = {}
    for f in binding.functions:
        if f.name in SKIPPED and not with_skipped:  # the typed JS layer has them: the raw binding's run carries them
            continue
        typed, member, _ = binding.place(f)
        members.setdefault(typed, []).append((member, f.name))
    handle_types = {typed: kinds[typed] for typed in kinds}
    handle_types.update({typed: kinds[kind] for typed, kind in over.items()})
    enums = {typed: (cname, enum_members(binding, cname)) for cname, typed in binding.enums.items()}
    return members, handle_types, enums


def digest(api):
    text = json.dumps([[f.name, spelled(f.returns), [spelled(p.type) for p in f.params]]
                       for f in api.functions.values() if f.exported] +
                      [[e.name, list(e.values.items())] for e in api.enums.values()])
    return hashlib.sha256(text.encode()).hexdigest()[:16]


def outputs(api):
    binding = Binding(api)
    version = (ROOT / 'VERSION').read_text().strip()
    stamp = digest(api)
    constants = apijson.constants(api)
    layout = typed_layout(binding, with_skipped=True)
    # A view is a subclass of its kind's type in the JS method layer: a member of it that hides
    # one of the kind's, from another C call, is refused here, before a binding is written.
    hidden = binding.hidden_members(layout[0])
    if hidden:
        raise MapError('a view\'s member would hide its kind\'s, from another C call; rename one in C:\n'
                       + '\n'.join(f'  {view}.{member} ({cname}) hides {binding.typed_name(other)} ({other})'
                                   for view, member, cname, other in hidden))
    placed = {}
    for constant in constants:
        typed, member = binding.place_constant(constant)
        if any(member == m for m, _ in layout[0].get(typed, [])):
            raise MapError(f'{constant["name"]}: {typed}.{member} is a call\'s member already')
        placed.setdefault(typed, []).append((member, constant))
    # An object of the typed layer has a facet's getter beside its kind's methods, and its handle
    # beside them: a name that would be two of them is refused here.
    clashes = binding.clashes(layout[0], placed)
    if clashes:
        raise MapError('a name on an object of the typed layer would be two things; rename one in C:\n'
                       + '\n'.join(f'  {clash}' for clash in clashes))
    files = {apijson.OUT: apijson.write(api, version, stamp, MARK)}
    files.update(jsbinding.outputs(binding, version, stamp, SKIPPED, constants))
    files.update(jstyped.typed_outputs(binding, layout[0], JS_EXTRAS, binding.member_docs(binding.typed_name),
                                       binding.class_docs(), placed))
    exports = sorted('_' + f.name for f in binding.functions) + HOST_EXTRA
    files[EXPORTS] = json.dumps({'generated': MARK, 'version': version, 'headers': stamp, 'exports': exports},
                                indent=1) + '\n'
    return files


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--check', action='store_true', help='don\'t write anything; fail when a generated file is stale')
    args = ap.parse_args()
    api = headers.read(ROOT, None, None)
    if api is None:
        print('gen_binding: no clang (Emscripten brings one); nothing generated', file=sys.stderr)
        return 1
    try:
        files = outputs(api)
    except (MapError, apijson.ConstantError) as e:
        print(f'gen_binding: {e}', file=sys.stderr)
        return 1
    stale = []
    for path, text in files.items():
        old = path.read_text(encoding='utf-8') if path.exists() else None
        if old != text:
            stale.append(path)
            if not args.check:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding='utf-8', newline='\n')
    if args.check:
        if stale:
            for path in stale:
                print(f'gen_binding: stale: {path.relative_to(ROOT).as_posix()}', file=sys.stderr)
            print('gen_binding: run tools/gen_binding.py', file=sys.stderr)
            return 1
        print(f'gen_binding: {len(files)} file(s) up to date')
        return 0
    print(f'gen_binding: {len(stale)} of {len(files)} file(s) written')
    return 0


if __name__ == '__main__':
    sys.exit(main())
