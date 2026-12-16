"""How the JS binding maps libwgf's C API: each exported call placed on a type of the typed
layer as one member, the types its parameters and result cross as, and the doc each receives,
from the headers as tools/headers.py reads them. The model tools/gen_binding.py writes the
binding from, and tools/gen_apidoc.py names each call's member by. A type's name here is the
typed layer's (Actor, Vec3); a number's is Int or Float, a flag's Bool. Standard library
only."""
from pathlib import Path

# Exported calls the typed layer doesn't map to a member, and why. The binding's runtime
# (bindings/js/src/) still reaches each from C exactly once.
SKIPPED = {
    'wgf_app_run': 'the runtime: the binding\'s run installs its trampolines once (callbacks are C function pointers)',
    'wgf_app_start': 'the runtime: the binding\'s start shares the run\'s trampolines (callbacks are C function pointers)',
}

VECTORS = {'wgf_vec2_t': ('Vec2', 2), 'wgf_vec3_t': ('Vec3', 3), 'wgf_vec4_t': ('Vec4', 4)}

# A section whose type can't be its own name, and why. `Behavior` is the runtime's base
# class for a game's behaviors (bindings/js/src/behavior.js, SPEC's name); wgf_behavior_*'s
# calls, on an entity's behavior component, are BehaviorComponent's.
TYPE_NAMES = {'behavior': 'BehaviorComponent'}

# A facet's getter on an actor, where its type's name in camel case doesn't read as what the
# actor has, and why. An actor's behavior component holds its behaviors and their parameters.
FACET_NAMES = {'BehaviorComponent': 'behaviors'}

# Each handle kind's name, as wgf_handle_get_kind_name returns it, and the typed layer's class:
# Handle.from makes a handle of any kind the object of its kind's class by it. A kind's name is
# core's (wgf_core_handle.c), not a header's; a class without an entry is refused by the
# generator, and an entry is checked by the feature test (bindings/js/tests/feature-test/).
HANDLE_KIND_NAMES = {
    'FsTask': ['core.fs_task'], 'Rng': ['core.rng'], 'HttpTask': ['net.http_task'], 'Websocket': ['net.websocket'], 'Webtransport': ['net.webtransport'],
    'NetListener': ['net.listener'], 'NetSession': ['net.session'],
    'AssetTask': ['asset.task'],
    'TextBuffer': ['asset.text_buffer'], 'Actor': ['gfx.actor'], 'Cubemap': ['gfx.cubemap'],
    'Texture': ['gfx.texture'], 'TextureRead': ['gfx.texture_read'], 'Font': ['gfx.font'],
    'Shader': ['gfx.shader'], 'Material': ['gfx.material'], 'Sheet': ['gfx.sheet'], 'BlendSpace': ['gfx.blend_space'], 'Navmesh': ['nav.navmesh'],
    'Environment': ['gfx.environment'], 'Image': ['gfx.image'], 'Mesh': ['gfx.mesh'],
    'Tilemap': ['gfx.tilemap'], 'Bus': ['audio.bus'], 'Effect': ['audio.effect'], 'Sound': ['audio.sound', 'audio.sound_streamed'],
    'Voice': ['audio.voice'], 'SceneFile': ['ecs.scene'], 'Prefab': ['ecs.prefab'], 'Tween': ['ecs.tween'],
    'Document': ['ui.document'], 'Element': ['ui.element'],
}

# Names an object of the typed layer has besides its calls' members, so a member never takes one:
# a handle's number, a facet's actor, and what a JS class has of its own.
OBJECT_NAMES = {'handle', 'actor', 'constructor'}
STATIC_NAMES = {'from', 'prototype', 'name', 'length', 'caller', 'arguments'}


def spelled(ctype):
    """A type as one spelling on every machine: clang spells C's boolean `_Bool` or, newer
    and on some systems, `bool` (Windows' runner's), the same type."""
    return '_Bool' if ctype == 'bool' else ctype


def pascal(snake):
    return ''.join(part[:1].upper() + part[1:] for part in snake.split('_') if part)


def camel(snake):
    name = pascal(snake)
    return name[:1].lower() + name[1:]


class MapError(RuntimeError):
    pass


class Binding:
    """What the headers declare, sorted into the binding's types."""

    def __init__(self, api):
        self.api = api
        self.kinds = {}  # handle typedef -> its type's name
        for name, (target, header) in api.typedefs.items():
            if name == 'wgf_handle_t' or target == 'wgf_handle_t':
                self.kinds[name] = pascal(name[len('wgf_'):-len('_t')])
        self.enums = {name: pascal(name[len('wgf_'):-len('_t')]) for name in api.enums}
        self.ints = {name for name, (target, _) in api.typedefs.items()
                     if name not in self.kinds and target in ('uint32_t', 'int32_t', 'int', 'unsigned int')}
        self.functions = [f for f in api.functions.values() if f.exported]

    # ---- types ---------------------------------------------------------------------

    def scalar(self, ctype):
        """A parameter or result type that crosses as one value: its type's name, its C type,
        and how JS passes it ('int', 'float', 'bool')."""
        ctype = spelled(ctype.replace('const ', '').strip() if not ctype.endswith('*') else ctype)
        if ctype in self.kinds:
            return self.kinds[ctype], ctype, 'int'
        if ctype in self.enums:
            return self.enums[ctype], ctype, 'int'
        if ctype in self.ints or ctype in ('int', 'unsigned int', 'uint32_t', 'int32_t'):
            return 'Int', ctype, 'int'
        if ctype in ('float', 'double'):
            return 'Float', ctype, 'float'
        if ctype == '_Bool':
            return 'Bool', 'bool', 'bool'
        return None

    def element(self, ctype):
        """An array's element: 'float', 'int', or a handle kind's type; None if not one. An
        unsigned 32-bit number's typedef (wgf_color_t) crosses as a handle's does, unsigned
        ('Int'); a signed one's as an int."""
        base = ctype.replace('const ', '').replace('*', '').strip()
        if base == 'float':
            return 'float'
        if base == 'int':
            return 'int'
        if base in self.kinds:
            return self.kinds[base]
        if base in self.ints:
            return 'Int' if self.api.typedefs[base][0] in ('uint32_t', 'unsigned int') else 'int'
        if base in ('uint32_t', 'unsigned int'):
            return 'Int'
        return None

    def params_of(self, f):
        """The call's parameters as the binding accepts them: (kind, name, ctype, extra) for
        each, a pointer and its count folded into one array, a data span into Bytes."""
        out, params, i = [], f.params, 0
        while i < len(params):
            p = params[i]
            nxt = params[i + 1] if i + 1 < len(params) else None
            if p.type == 'const unsigned char *' and nxt is not None and nxt.type == 'int' and nxt.name == 'size':
                out.append(('bytes', p.name, p.type, None))
                i += 2
                continue
            if p.type.endswith('*') and p.type != 'const char *':
                element = self.element(p.type)
                if element is None or nxt is None or nxt.type != 'int' or not (
                        nxt.name == 'count' or nxt.name.endswith('_count')):
                    raise MapError(f'{f.name}: parameter {p.name} ({p.type}) isn\'t text, a byte span, '
                                   f'or an array of numbers, handles, or colors with its count')
                out.append(('array_in' if p.type.startswith('const ') else 'array_out', p.name, p.type, element))
                i += 2
                continue
            if p.type == 'const char *':
                out.append(('string', p.name, p.type, None))
            else:
                s = self.scalar(p.type)
                if s is None:
                    raise MapError(f'{f.name}: parameter {p.name} has a type the binding can\'t pass: {p.type}')
                out.append(('scalar', p.name, p.type, s))
            i += 1
        return out

    def result_of(self, f):
        """('void'|'string'|'bytes'|'vector'|'scalar', detail)."""
        r = f.returns
        if r == 'void':
            return 'void', None
        if r == 'const char *':
            return 'string', None
        if r == 'const unsigned char *':
            if not f.name.endswith('_get_data') or f.name + '_size' not in self.api.functions:
                raise MapError(f'{f.name}: a byte span out requires a _get_data beside a _get_data_size')
            return 'bytes', f.name + '_size'
        if r in VECTORS:
            return 'vector', VECTORS[r]
        s = self.scalar(r)
        if s is None:
            raise MapError(f'{f.name}: returns a type the binding can\'t carry: {r}')
        return 'scalar', s

    # ---- where each call goes ------------------------------------------------------

    def section_of(self, f):
        """The header's section: wgf_actor.h -> 'node'; wgf.h -> 'version'."""
        stem = Path(f.header).stem
        return 'version' if stem == 'wgf' else stem[len('wgf_'):]

    def place(self, f):
        """(type, member name, instance?) for a call. A call named for a handle kind
        goes on that kind's type, a method when it accepts that kind first, unless its
        header's section is longer than the kind's name and the call is named for it (the
        tilemap_layer section's, on a placed map's actors); any other on its section's type,
        a method when its section is over a kind it accepts first."""
        first = f.params[0].type if f.params else None
        for ctype, typed in sorted(self.kinds.items(), key=lambda kv: -len(kv[0])):
            stem = ctype[len('wgf_'):-len('_t')]
            if f.name.startswith(f'wgf_{stem}_'):
                if stem == 'handle' and self.section_of(f) != 'handle':
                    continue  # wgf_handle_* is the handle section's own, nothing else's
                section = self.section_of(f)
                if section.startswith(f'{stem}_') and f.name.startswith(f'wgf_{section}_'):
                    break  # a section named longer than the kind (wgf_tilemap_layer_*): its own type
                member = camel(f.name[len(f'wgf_{stem}_'):])
                # a kind's create is never a method: wgf_bus_create(parent) is Bus.create(parent)
                return typed, member, first == ctype and member != 'create'
        section = self.section_of(f)
        prefix = f'wgf_{section}_'
        if not f.name.startswith(prefix):
            raise MapError(f'{f.name}: not named for its header\'s section ({section}) or a handle kind')
        return TYPE_NAMES.get(section, pascal(section)), camel(f.name[len(prefix):]), False

    def place_constant(self, constant):
        """(type, member) for a constant (apijson.constants'): its header's section's type,
        the name less WGF_<SECTION>_ (WGF_COLOR_RED is Color.RED, WGF_RNG_GLOBAL Rng.GLOBAL)."""
        stem = Path(constant['header']).stem
        section = 'version' if stem == 'wgf' else stem[len('wgf_'):]
        prefix = f'WGF_{section.upper()}_'
        if not constant['name'].startswith(prefix) or constant['name'] == prefix:
            raise MapError(f'{constant["name"]}: not named for its header\'s section ({prefix})')
        return TYPE_NAMES.get(section, pascal(section)), constant['name'][len(prefix):]

    def hidden_members(self, members):
        """The members a view would hide: a view (a type over a kind, over()) is a subclass of
        its kind's type in the JS method layer, so its method, a call accepting the kind first,
        named as one of the kind's methods from another C call would hide that one. Each as
        (view, member, its C call, the kind's C call). `members`: gen_binding's typed_layout."""
        kinds = {typed: ctype for ctype, typed in self.kinds.items()}
        calls = self.api.functions

        def method(cname, ctype):
            return bool(calls[cname].params) and calls[cname].params[0].type == ctype

        found = []
        for view, kind in sorted(self.over().items()):
            own = {m: c for m, c in members.get(kind, []) if method(c, kinds[kind])}
            for member, cname in members.get(view, []):
                if method(cname, kinds[kind]) and own.get(member, cname) != cname:
                    found.append((view, member, cname, own[member]))
        return found

    def actor_kinds(self):
        """The actors' kinds a view is a class of: {wgf_actor_kind_t's value: the view's type}, every
        kind but NONE and PLAIN (WGF_ACTOR_KIND_SPRITE_BATCH is SpriteBatch). Each is a subclass of
        Actor in the typed layer, an actor of the kind made one of it."""
        over, found = self.over(), {}
        for name, value in self.api.enums['wgf_actor_kind_t'].values.items():
            stem = name[len('WGF_ACTOR_KIND_'):].lower()
            if stem in ('none', 'plain'):
                continue
            typed = pascal(stem)
            if over.get(typed) != 'Actor':
                raise MapError(f'{name}: no view of an actor named {typed} (an actor kind\'s calls, wgf_{stem}_*)')
            found[value] = typed
        return found

    def facets(self):
        """The views of an actor that aren't a kind of actor, its components: {type: its getter's
        name on Actor} (Collider: collider; FACET_NAMES)."""
        kinds = set(self.actor_kinds().values())
        return {typed: FACET_NAMES.get(typed, camel(typed)) for typed, kind in sorted(self.over().items())
                if kind == 'Actor' and typed not in kinds}

    def instance(self, typed, f, member):
        """Whether a call is a method of its type's objects in the typed layer: it accepts the
        type's kind first (a view's, the kind it is over), and isn't its create."""
        kinds = {t: c for c, t in self.kinds.items()}
        ctype = kinds.get(typed) or kinds.get(self.over().get(typed))
        return ctype is not None and member != 'create' and bool(f.params) and f.params[0].type == ctype

    def clashes(self, members, constants=None):
        """The names on an object of the typed layer that would be two things: a facet's getter
        named as a member of an actor (Actor's, a kind's, or Handle's), a method named as what
        an object has of its own (OBJECT_NAMES), a static as what a JS class has (STATIC_NAMES).
        Each as a sentence. `members`: gen_binding's typed_layout; `constants`: {type: [(member,
        constant)]}."""
        calls, found = self.api.functions, []
        facets = self.facets()
        on_actor = {'Handle', 'Actor'} | set(self.actor_kinds().values())
        methods = {}
        for typed in on_actor:
            for member, cname in members.get(typed, []):
                if self.instance(typed, calls[cname], member):
                    methods.setdefault(member, f'{typed}.{member} ({cname})')
        for typed, getter in facets.items():
            if getter in methods:
                found.append(f'the facet {typed}\'s getter, actor.{getter}, is the method {methods[getter]}')
            if getter in OBJECT_NAMES:
                found.append(f'the facet {typed}\'s getter, actor.{getter}, is an object\'s own name')
        for typed, entries in members.items():
            for member, cname in entries:
                if cname in SKIPPED:
                    continue
                if self.instance(typed, calls[cname], member) and member in OBJECT_NAMES:
                    found.append(f'{typed}.{member} ({cname}) is named as an object\'s own {member}')
                elif not self.instance(typed, calls[cname], member) and member in STATIC_NAMES \
                        and typed in set(self.kinds.values()) | set(self.over()):
                    found.append(f'{typed}.{member} ({cname}) is named as a class\'s own {member}')
        for typed, entries in (constants or {}).items():
            for member, constant in entries:
                if member in STATIC_NAMES:
                    found.append(f'{constant["name"]}: {typed}.{member} is named as a class\'s own {member}')
        return found

    def over(self):
        """The sections that are over a handle kind: type -> the kind's type. A
        section is over a kind when every call of it accepts that kind first or creates one (a
        shape's create), and isn't the kind's own; any handle (wgf_handle_t) doesn't have one."""
        if getattr(self, '_over', None) is not None:
            return dict(self._over)
        calls = {}
        for f in self.functions:
            if f.name in SKIPPED:
                continue
            typed, _, _ = self.place(f)
            if typed not in self.kinds.values():
                calls.setdefault(typed, []).append(f)
        found = {}
        for typed, fs in calls.items():
            firsts = {f.params[0].type for f in fs if f.params and f.params[0].type in self.kinds} - {'wgf_handle_t'}
            fits = [kind for kind in sorted(firsts)
                    if all((f.params and f.params[0].type == kind) or f.returns == kind for f in fs)]
            if len(fits) == 1:  # a sprite's create accepts a texture first, and creates a node
                found[typed] = self.kinds[fits[0]]
        self._over = found
        return dict(found)

    def class_docs(self):
        """Each type's own doc: a handle kind's typedef's comment, then the overview of the
        header whose first call it contains (headers.py's: the comments a declaration doesn't own),
        so an application reading the binding reads what the header states of the whole."""
        out, placed = {}, set()
        for ctype, typed in self.kinds.items():
            if self.api.type_docs.get(ctype):
                out[typed] = self.api.type_docs[ctype]
        for f in self.functions:
            if f.header in placed or f.name in SKIPPED:
                continue
            placed.add(f.header)
            overview = self.api.overviews.get(f.header)
            if overview:
                typed = self.place(f)[0]
                out[typed] = out[typed] + '\n\n' + overview if typed in out and overview not in out[typed] else overview
        return out

    def docs(self):
        """Each call's doc: its own comment, or the comment of the group it is in: the
        nearest comment above it in its header, a call's or an enum's (an enum's comment
        written for the call right after it, as wgf_draw_texture_fill's)."""
        enums = {}
        for e in self.api.enums.values():
            if e.doc and e.offset >= 0:
                enums.setdefault(e.header, []).append(e)
        out, last_doc, last = {}, '', None
        for f in self.api.functions.values():
            if last is None or f.header != last.header:
                last_doc = ''
            start = last.offset if last is not None and f.header == last.header else -1
            between = [e for e in enums.get(f.header, ()) if start < e.offset < f.offset]
            if between:
                last_doc = max(between, key=lambda e: e.offset).doc
            if f.doc:
                last_doc = f.doc
            out[f.name] = f.doc or last_doc
            last = f
        return out

    def member_docs(self, name_of=None, whole=False):
        """docs(), for a binding's own files, where a reader meets one call at a time: a call
        that shares its group's doc receives the doc's first paragraph alone when there is more,
        and is sent to the group's first call for the rest, named by `name_of` (its C name
        without one). So a long doc is written once, not on every call of its group. `whole`:
        each call receives the group's whole doc, for a reader who reads one type's calls (the JS
        typed layer's, where the group's first call can be another type's)."""
        docs, owner, out = self.docs(), {}, {}
        for f in self.api.functions.values():
            doc = docs[f.name]
            if f.doc:
                owner[(f.header, doc)] = f.name
            first = owner.get((f.header, doc))
            paragraphs = doc.split('\n\n')
            if whole or f.doc or first is None or len(paragraphs) < 2:
                out[f.name] = doc
            else:
                out[f.name] = f'{paragraphs[0]}\n\nSee {name_of(first) if name_of else first} for the rest.'
            out[f.name] += self.array_note(f)
        return out

    def array_note(self, f):
        """What a JS binding's doc adds for a call filling an array: the count the C doc speaks of is
        the array's length there, which an empty array hides. "" for another call."""
        if f.name in SKIPPED or not f.exported:
            return ''
        return ''.join(f'\n\nHere `{name}` is an array, and its length is the count: size it first. '
                       f'An empty array isn\'t filled.' for kind, name, _, _ in self.params_of(f) if kind == 'array_out')

    def typed_name(self, cname):
        """A call's name in the typed layer: `Type.member`."""
        typed, member = self.place(self.api.functions[cname])[:2]
        return f'{typed}.{member}'


def enum_members(binding, cname):
    """An enum's values as the typed layer names them: (short name, value, C name), their
    shared prefix off (WGF_KEY_0 -> KEY_0: a name can't start with a digit)."""
    enum = binding.api.enums[cname]
    names = list(enum.values)
    prefix = names[0]
    for n in names[1:]:
        while not n.startswith(prefix):
            prefix = prefix[:-1]
    prefix = prefix[:prefix.rfind('_') + 1] if '_' in prefix else ''
    out = []
    for n, v in enum.values.items():
        short = n[len(prefix):]
        if not short or short[0].isdigit():
            short = prefix.rstrip('_').split('_')[-1] + '_' + short
        out.append((short, v, n))
    return out


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('mapping.py: a module the other tools import: there isn\'t anything to run')
