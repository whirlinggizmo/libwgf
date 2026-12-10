"""The JS binding's typed layer (wgf-typed.js and wgf-typed.d.ts), from the binding's model of
the headers (tools/mapping.py's Binding, which tools/gen_binding.py passes it): an object for each
handle, its calls its methods. tools/jsbinding.py trims it for a release export, by the
`// wgf: ` lines written here. Standard library only.

  a handle kind      a class extending Handle (Texture): a call accepting the kind first a
                     method (texture.getWidth()), any other of its section a static
                     (Texture.create(path)); the object holds its number (handle)
  an actor's kind    a class extending Actor (Sprite), its view's calls its methods; an actor's
                     object is made as its kind's class (wgf_actor_get_kind)
  a component        a facet: a class of the view's calls, reached by an actor's getter
                     (actor.collider), made once for each actor and kept
  any other section  a frozen namespace of functions (Draw), the raw function itself where
                     nothing crosses differently
  an enum            an object of its values; one named as a type is that type's statics
A handle crossing out is its object (one for each handle, src/typed.js), 0 null; a handle
parameter accepts the object, null, or a number. A vector is a Vec2, Vec3, or Vec4, a color a
Color, declared here. The docs are the headers' comments in the layer's names (DocText): a call's
name its member's (wgf_app_run App.run), a type's, an enum value's, a constant's, and a header's
its type's, a handle call's "returns 0" null, and a call of a group receives the group's whole doc.
"""
from pathlib import Path

from jsbinding import (BEHAVIOR, BINDING, FLOATS_OUT, MARK, RESERVED, SECTION, TYPED, Emitter, jsdoc,
                       local_blocks, typed_spelling)
from mapping import HANDLE_KIND_NAMES, SKIPPED, MapError, enum_members, spelled

# The math values, the typed layer's own names for them: declared at its head, the raw binding's shape.
MATH_TYPES = {'wgf_vec2_t': 'Vec2', 'wgf_vec3_t': 'Vec3', 'wgf_vec4_t': 'Vec4', 'wgf_color_t': 'Color'}
MATH_DECLARED = ('/** A 2D vector, as a vector call returns it: a new object, or `into` filled. */\n'
                 'export interface Vec2 { x: number; y: number; }\n'
                 '/** A 3D vector, as a vector call returns it: a new object, or `into` filled. */\n'
                 'export interface Vec3 { x: number; y: number; z: number; }\n'
                 '/** A 4D vector (a quaternion: x, y, z, w), as a vector call returns it: a new object, or `into` filled. */\n'
                 'export interface Vec4 { x: number; y: number; z: number; w: number; }\n'
                 '/** A color: 8-bit RGBA packed in a number, 0xRRGGBBAA (0xFF0000FF opaque red, 0 transparent black). */\n'
                 'export type Color = number;\n')

TYPED_SOURCE = BINDING / 'src' / 'typed.js'
# Names a typed member's parameter can't have besides RESERVED's: the typed layer's own (src/typed.js).
TYPED_RESERVED = {'raw', 'wrap', 'wrapActor', 'unwrap', 'forget', 'objects', 'handle'}


def typed_safe(name):
    return name + '_' if name in RESERVED or name in TYPED_RESERVED else name


def base_type(ctype):
    return spelled(ctype.replace('const ', '').strip())


def identifiers(text):
    """(start, end) of each word of letters, digits, and _ in `text`, with a header's .h kept."""
    i = 0
    while i < len(text):
        if text[i].isalnum() or text[i] == '_':
            j = i
            while j < len(text) and (text[j].isalnum() or text[j] == '_'):
                j += 1
            if text.startswith('.h', j) and not (j + 2 < len(text) and (text[j + 2].isalnum() or text[j + 2] == '_')):
                j += 2
            yield i, j
            i = j
        else:
            i += 1


class DocText:
    """The headers' comments in the typed layer's names, for its declarations: a reader of a type's
    page meets JS there, not C. A call's C name is its member (wgf_app_run App.run), a call's short
    name in its own header's comment (get_air_time) its member (getAirTime), a type's name its
    typed one (wgf_vec2_t Vec2, wgf_texture_t Texture), an enum value its type's (WGF_EASING_OUT_QUAD
    Easing.OUT_QUAD), a constant its member (WGF_RNG_GLOBAL Rng.GLOBAL), and a header its calls'
    type (wgf_draw.h Draw). In a doc of calls that each return a handle, "returns 0" and "or 0"
    are null, as the layer returns null; a group's doc naming such a call ("get_param_actor
    returns 0") says null of it alone. A word it doesn't know is left as it is."""

    def __init__(self, binding, typed, constants):
        b = binding
        self.b = b
        self.words = {}
        for f in b.api.functions.values():
            if f.exported or f.name in SKIPPED:
                self.words[f.name] = b.typed_name(f.name)
        self.words.update(b.kinds)
        self.words.update({c: t for t, (c, _) in typed.enums.items()})
        self.words.update(MATH_TYPES)
        for typ, (_, values) in typed.enums.items():
            self.words.update({cvalue: f'{typ}.{short}' for short, _, cvalue in values})
        for typ, placed in constants.items():
            self.words.update({c['name']: f'{typ}.{member}' for member, c in placed})
        votes = {}
        for f in b.api.functions.values():
            if f.name in self.words:
                name = Path(f.header).name
                votes.setdefault(name, {}).setdefault(self.words[f.name].split('.')[0], 0)
                votes[name][self.words[f.name].split('.')[0]] += 1
        for cname, e in b.api.enums.items():  # a header of an enum alone (wgf_play_state.h): the enum's type
            if cname in self.words and Path(e.header).name not in votes:
                votes[Path(e.header).name] = {self.words[cname]: 1}
        self.words.update({h: max(v, key=v.get) for h, v in votes.items()})
        # a call's short name in its header's comments: the name less its section's prefix
        self.short = {}
        for f in b.api.functions.values():
            if f.name in self.words and '.' in self.words[f.name]:
                prefix = 'wgf_' + b.section_of(f) + '_'
                if f.name.startswith(prefix):
                    self.short.setdefault(f.header, {})[f.name[len(prefix):]] = f.name
        self.handles = {f.name for f in b.api.functions.values()
                        if base_type(f.returns) in b.kinds}

    def named(self, text, header=None, own_type=None):
        """`text` with each C word it knows in the layer's name."""
        short = self.short.get(header, {})
        out, last = [], 0
        for i, j in identifiers(text):
            word = text[i:j]
            name = self.words.get(word)
            if name is None and '_' in word and word in short and not (i and text[i - 1] == '.'):
                name = self.words[short[word]]
                if own_type and name.startswith(own_type + '.'):
                    name = name.split('.', 1)[1]
            if name is not None:
                out += [text[last:i], name]
                last = j
        return ''.join(out) + text[last:]

    def call_doc(self, cname, doc, group):
        """A call's doc in the layer's names; `group`, the calls sharing the doc."""
        f = self.b.api.functions[cname]
        if cname in self.handles:
            if all(g in self.handles for g in group):
                for old, new in (('Returns 0', 'Returns null'), ('returns 0', 'returns null'), (', or 0 ', ', or null '),
                                 (' or 0 for', ' or null for'), (' or 0 if', ' or null if'), (' or 0.', ' or null.'),
                                 (' or 0,', ' or null,'), ('(or 0)', '(or null)'), (' or 0 when', ' or null when')):
                    doc = doc.replace(old, new)
        for g in group:  # a group's doc naming a call of it that returns a handle: null, in each call's copy
            prefix = 'wgf_' + self.b.section_of(self.b.api.functions[g]) + '_'
            if g in self.handles and g.startswith(prefix):
                doc = doc.replace(f'{g[len(prefix):]} returns 0', f'{g[len(prefix):]} returns null')
        if cname in self.handles and any(w in doc for w in ('returns 0', 'Returns 0', 'or 0 ', ' 0 with')):
            doc += '\n\nHere it returns null where the doc above says 0.'
        own_type = self.words[cname].split('.')[0] if '.' in self.words.get(cname, '') else None
        return self.named(doc, f.header, own_type)


class Typed:
    """The typed layer's text: a class for each handle kind (Texture), Actor's kinds its
    subclasses (Sprite), its components facets (Collider, actor.collider), and every other
    section a frozen namespace of functions (Draw). Each member is one line after a
    `// wgf: member` line naming it, whether it is static, the raw calls it makes, and what of
    the layer it uses, so trim_typed retains what an application names without reading the JS."""

    def __init__(self, binding, members, extras, docs, class_docs, constants):
        self.b, self.e = binding, Emitter(binding)
        self.e.local, self.e.groups_written = local_blocks(), set()
        self.members, self.extras, self.docs = members, extras, docs
        self.class_docs, self.constants = class_docs or {}, constants or {}
        self.kinds = dict(binding.kinds)  # ctype -> type
        self.kind_types = set(self.kinds.values())
        self.actor_kinds = binding.actor_kinds()  # value -> view
        self.views = set(self.actor_kinds.values())
        self.facets = binding.facets()  # type -> getter
        self.enums = {typed: (cname, enum_members(binding, cname)) for cname, typed in binding.enums.items()}
        self.names = {cname: typed for typed, (cname, _) in self.enums.items()} | MATH_TYPES
        self.values = {cvalue: v for _, (_, vals) in self.enums.items() for _, v, cvalue in vals}
        self.text = DocText(binding, self, self.constants)
        self.groups = {}  # a doc's calls: those sharing it, in one header
        for cname, doc in binding.docs().items():
            self.groups.setdefault((binding.api.functions[cname].header, doc), []).append(cname)
        self.group_of = {c: g for g in self.groups.values() for c in g}
        missing = sorted(t for t in self.kind_types - {'Handle'} if t not in HANDLE_KIND_NAMES)
        if missing:
            raise MapError(f'no kind name for {", ".join(missing)} (mapping.HANDLE_KIND_NAMES)')

    # ---- what a type is --------------------------------------------------------------

    def role(self, typed):
        if typed in self.kind_types:
            return 'kind'
        if typed in self.views:
            return 'view'
        if typed in self.facets:
            return 'facet'
        return 'namespace'

    def order(self):
        """Every type, a class before its subclasses: Handle, Actor, the other kinds and the facets,
        the actors' kinds, then the namespaces."""
        types = set(self.members) | set(self.extras) | set(self.constants) | self.kind_types | self.views
        first = [t for t in ('Handle', 'Actor') if t in types]
        rank = {'kind': 0, 'facet': 0, 'view': 1, 'namespace': 2}
        return first + sorted((t for t in types if t not in first), key=lambda t: (rank[self.role(t)], t))

    # ---- one member --------------------------------------------------------------------

    def signatures(self, f, instance, returns_as=None):
        """A call's TypeScript declarations as a member: [(generic, parameters, result)], two for a
        vector result. A handle is its kind's class, or null; an array of handles holds numbers."""
        b, e = self.b, self.e
        decl = []
        for i, (kind, name, ctype, extra) in enumerate(b.params_of(f)):
            if instance and i == 0:
                continue
            n = typed_safe(name)
            if kind == 'scalar':
                bt = base_type(ctype)
                decl.append(f'{n}: {self.kinds[bt]} | null' if bt in self.kinds
                            else f'{n}: {typed_spelling(e.ts_scalar(ctype, True), self.names)}')
            elif kind == 'string':
                decl.append(f'{n}: string | null')
            elif kind == 'bytes':
                decl.append(f'{n}: Uint8Array | ArrayBuffer | null')
            else:
                out = kind == 'array_out'
                if extra in self.kind_types:
                    spelled = 'number[] | Uint32Array' if out else 'readonly number[] | Uint32Array'
                else:
                    spelled = typed_spelling(e.ts_element(extra, ctype, out), self.names)
                decl.append(f'{n}: {spelled} | null')
        sig = ', '.join(decl)
        result, detail = b.result_of(f)
        if result == 'vector':
            vec = f'Vec{detail[1]}'
            lead = sig + ', ' if sig else ''
            return [(f'<T extends {FLOATS_OUT}>', f'{lead}into: T', 'T'), ('', f'{lead}into?: {vec} | null', vec)]
        if result == 'void':
            ret = 'void'
        elif result == 'string':
            ret = 'string'
        elif result == 'bytes':
            ret = 'Uint8Array'
        elif base_type(f.returns) in self.kinds:
            ret = f'{returns_as or self.kinds[base_type(f.returns)]} | null'
        else:
            ret = typed_spelling(e.ts_scalar(f.returns, False), self.names)
        return [('', sig, ret)]

    def wrapped(self, call, ctype):
        """`call`'s result as the layer returns it, (its JS, the calls and uses it adds): a handle
        its object."""
        typed = self.kinds.get(base_type(ctype))
        if typed == 'Actor':
            return f'wrapActor({call})', ['wgf_actor_get_kind'], ['Actor']
        if typed == 'Handle':
            return f'Handle.from({call})', ['wgf_handle_get_kind_name'], ['Handle.from']
        if typed:
            return f'wrap({call}, {typed})', [], [typed]
        return call, [], []

    def member(self, typed, member, f, cls):
        """(marker, line) for a call's member of `typed`: a method where it accepts the type's
        kind first, else a static (a namespace's function); the raw function itself where nothing
        crosses differently."""
        b = self.b
        instance = cls and b.instance(typed, f, member)
        params, args, unwrapped = [], [], False
        for i, (kind, name, ctype, _) in enumerate(b.params_of(f)):
            if instance and i == 0:
                args.append('this.handle')
                continue
            n = typed_safe(name)
            params.append(n)
            if kind == 'scalar' and base_type(ctype) in self.kinds:
                args.append(f'unwrap({n})')
                unwrapped = True
            else:
                args.append(n)
        result, _ = b.result_of(f)
        if result == 'vector':
            params.append('into')
            args.append('into')
        destroys = f.name.endswith('_destroy') or f.name == 'wgf_resource_release'
        calls, uses = [f.name], []
        if destroys:
            target = 'this.handle' if instance else 'handle'
            lead = '' if instance else f'const handle = {args[0]}; '
            if not instance:
                args[0] = 'handle'
            body = (f'{{ {lead}const result = raw.{f.name}({", ".join(args)}); forget({target}); '
                    f'return result; }}')
        else:
            expr, more_calls, uses = self.wrapped(f'raw.{f.name}({", ".join(args)})', f.returns) \
                if result == 'scalar' else (f'raw.{f.name}({", ".join(args)})', [], [])
            calls += more_calls
            if not instance and not unwrapped and not uses:  # nothing crosses otherwise: the raw function
                marker = self.marker(member, not instance and cls, 'call', calls, uses)
                return marker, (f'    static {member} = raw.{f.name};' if cls else f'    {member}: raw.{f.name},')
            body = f'{{ return {expr}; }}'
        head = ('static ' if cls and not instance else '') + f'{member}({", ".join(params)}) {body}'
        return self.marker(member, cls and not instance, 'call', calls, uses), '    ' + head + ('' if cls else ',')

    @staticmethod
    def marker(member, static, what, calls=(), uses=()):
        """A member's `// wgf: ` line: its name, whether it is static, what it is (call, const,
        value, facet, sugar, from), the raw calls it makes, and what of the layer it uses."""
        return (f'    {SECTION}member {"static " if static else ""}{member} {what}'
                + (' calls ' + ' '.join(calls) if calls else '') + (' uses ' + ' '.join(uses) if uses else ''))

    def constant(self, member, constant, cls):
        """(marker, line, declaration) for a constant: a number its literal (Log.FORMAT_MAX), a
        call's a getter making the call each time it is read (Color.RED, Rng.GLOBAL), each enum
        value among its arguments as its number, so it doesn't depend on the raw binding's enum
        constants (which a trimmed copy may leave out)."""
        static = 'static ' if cls else ''
        if 'value' in constant:
            line = f'    {static}{member} = {constant["value"]!r};' if cls else f'    {member}: {constant["value"]!r},'
            return (self.marker(member, cls, 'const'), line,
                    f'    /** {self.text.named(constant["name"])}. */\n    {static}readonly {member}: {constant["value"]!r};\n')
        args = ', '.join(repr(self.values[a]) if isinstance(a, str) else repr(a) for a in constant['args'])
        shown = ', '.join(str(a) for a in constant['args'])
        expr, calls, uses = self.wrapped(f'raw.{constant["call"]}({args})', constant['type'])
        typed = self.kinds.get(base_type(constant['type']))
        spelled = typed or typed_spelling(constant['type'], self.names)
        line = f'    {static}get {member}() {{ return {expr}; }}' + ('' if cls else ',')
        return (self.marker(member, cls, 'const', [constant['call']] + calls, uses), line,
                f'    /** {self.text.named(constant["call"])}({self.text.named(shown)}), called each time it is read. */\n'
                f'    {static}readonly {member}: {spelled};\n')

    # ---- one type ----------------------------------------------------------------------

    def doc(self, cname):
        """A call's doc, in the layer's names (DocText). A call sharing its group's doc with a call
        before it receives the doc's first paragraph and a pointer to that call's member when it is
        on the same type (read on the same page), and the whole doc when it isn't."""
        group = self.group_of.get(cname, [cname])
        doc = self.docs.get(cname, '')
        first = group[0]
        here = self.text.words.get(cname, '').split('.')[0]
        paragraphs = doc.split('\n\n')
        if first != cname and len(paragraphs) > 1 and self.text.words.get(first, '').split('.')[0] == here:
            member = self.text.words[first].split('.', 1)[1]
            note = self.b.array_note(self.b.api.functions[cname])
            doc = f'{paragraphs[0]}\n\nSee {member} for the rest.' + note
        return self.text.call_doc(cname, doc, group)

    def dts_member(self, member, sigs, static, cls, doc):
        out = ''.join('    ' + line + '\n' for line in jsdoc(doc).splitlines()) if doc else ''
        if cls:
            lead = 'static ' if static else ''
            return out + ''.join(f'    {lead}{member}{g}({p}): {r};\n' for g, p, r in sigs)
        if len(sigs) == 1:
            g, p, r = sigs[0]
            return out + f'    readonly {member}: {g}({p}) => {r};\n'
        overloads = ''.join(f'        {g}({p}): {r};\n' for g, p, r in sigs)
        return out + f'    readonly {member}: {{\n' + overloads + '    };\n'

    def section(self, typed):
        """(its JS, its declarations) for one type."""
        role = self.role(typed)
        cls = role != 'namespace'
        calls = self.b.api.functions
        js, dts = [], [f'\n// type {typed}\n']
        merged = self.enums.get(typed)
        if merged and not cls:
            dts.append(f'export type {typed} = {self.union(typed)};\n')
        dts.append(jsdoc(self.text.named(self.class_docs.get(typed, ''))))
        what = (''.join(' ' + c.lower() if c.isupper() and i else c.lower() for i, c in enumerate(typed))
                if typed != 'Handle' else 'handle\'s')  # AssetTask an asset task
        if role == 'kind' and typed == 'Handle':
            js += [f'{SECTION}class Handle', 'export class Handle {',
                   '    constructor(handle) { this.handle = handle; }',
                   '    /** The handle\'s number, so an object in a string (a key, a log line) is its handle\'s. */',
                   '    toString() { return String(this.handle); }',
                   self.marker('from', True, 'from', ['wgf_handle_get_kind_name']),
                   '    static from(handle) { handle >>>= 0; if (handle === 0) return null; '
                   'const object = objects.get(handle); if (object !== undefined) return object; '
                   'const Type = handleKinds.get(raw.wgf_handle_get_kind_name(handle)); '
                   'return Type ? Type.from(handle) : wrap(handle, Handle); }']
            dts += ['export declare class Handle {\n', '    protected constructor(handle: number);\n',
                    '    /** The handle: the number the raw binding (wgf.js) accepts, and a bulk call\'s array holds. */\n',
                    '    readonly handle: AnyHandle;\n',
                    '    /** The handle\'s number as text, so an object in a string (a key) is its handle\'s. */\n',
                    '    toString(): string;\n',
                    '    /** Returns the object of `handle`, of any kind, made as its kind\'s class (wgf_handle_get_kind_name); '
                    'null for 0. The same handle is always the same object. */\n',
                    '    static from(handle: number): Handle | null;\n']
        elif role == 'kind':
            article = 'an' if what[0] in 'aeiou' else 'a'
            extra = ' calls wgf_actor_get_kind' if typed == 'Actor' else ''
            js += [f'{SECTION}class {typed} extends Handle{extra}', f'export class {typed} extends Handle {{']
            if typed == 'Actor':
                js += ['    #facets = null;', '    static from(handle) { return wrapActor(handle >>> 0); }']
            else:
                js += [f'    static from(handle) {{ return wrap(handle >>> 0, {typed}); }}']
            made = (' made as its kind\'s class (a sprite a Sprite, by wgf_actor_get_kind),' if typed == 'Actor' else '')
            dts += [f'export declare class {typed} extends Handle {{\n',
                    f'    /** The {what}\'s handle: the number the raw binding (wgf.js) accepts, and a bulk call\'s array holds. */\n',
                    f'    readonly handle: {typed}Handle;\n',
                    f'    /** Returns the object of {article} {what} `handle`,{made} or null for 0. The same handle is always the same object. */\n',
                    f'    static from(handle: number): {typed} | null;\n']
        elif role == 'view':
            js += [f'{SECTION}class {typed} extends Actor', f'export class {typed} extends Actor {{']
            dts += [f'export declare class {typed} extends ActorKindBase {{\n']
        elif role == 'facet':
            js += [f'{SECTION}class {typed}', f'export class {typed} {{',
                   '    constructor(actor) { this.actor = actor; this.handle = actor.handle; }']
            dts += [f'export declare class {typed} {{\n', '    private constructor();\n',
                    '    /** The actor this is of. */\n    readonly actor: Actor;\n',
                    '    /** The actor\'s handle. */\n    readonly handle: ActorHandle;\n']
        else:
            js += [f'{SECTION}namespace {typed}', f'export const {typed} = Object.freeze({{']
            dts.append(f'export declare const {typed}: {{\n')
        for member, cname in self.members.get(typed, []):
            f = calls[cname]
            if cname in SKIPPED:  # the binding's run carries it (wgf_app_run): the raw function itself
                js += [self.marker(member, cls, 'call', [cname]), f'    {member}: raw.{cname},']
                dts.append(''.join('    ' + line + '\n' for line in jsdoc(self.doc(cname)).splitlines())
                           + f'    readonly {member}: {raw_signature(cname)};\n')
                continue
            instance = cls and self.b.instance(typed, f, member)
            marker, line = self.member(typed, member, f, cls)
            js += [marker, line]
            returns_as = typed if role == 'view' and not instance and member.startswith('create') else None
            dts.append(self.dts_member(member, self.signatures(f, instance, returns_as), cls and not instance, cls,
                                       self.doc(cname)))
        for member, constant in self.constants.get(typed, []):
            marker, line, declared = self.constant(member, constant, cls)
            js += [marker, line]
            dts.append(declared)
        if merged:
            for short, v, _ in merged[1]:
                js += [self.marker(short, cls, 'value'), f'    static {short} = {v};' if cls else f'    {short}: {v},']
                dts.append(f'    {"static " if cls else ""}readonly {short}: {typed};\n')
        if typed == 'Actor':
            for facet, getter in sorted(self.facets.items(), key=lambda kv: kv[1]):
                js += [self.marker(getter, False, 'facet', (), [facet]),
                       f'    get {getter}() {{ return (this.#facets ??= {{}}).{getter} ??= new {facet}(this); }}']
                dts.append(f'    /** The actor\'s {facet} calls, on an object made once and kept for it. */\n'
                           f'    readonly {getter}: {facet};\n')
        for member, doc, used, body, signature, instance in self.extras.get(typed, []):
            js += [self.marker(member, cls and not instance, 'sugar', used, ['Actor']), '    ' + body + ('' if cls else ',')]
            dts.append(''.join('    ' + line + '\n' for line in jsdoc(self.text.named(doc)).splitlines())
                       + f'    {member}{signature};\n')
        js.append('}' if cls else '});')
        dts.append('}\n' if cls else '};\n')
        if role == 'kind' and typed != 'Handle':
            js += [f'handleKinds.set("{name}", {typed});' for name in HANDLE_KIND_NAMES[typed]]
        if typed == 'Actor':
            js.append('actorKinds[0] = actorKinds[1] = Actor;')
        if role == 'view':
            js += [f'actorKinds[{value}] = {typed};' for value, view in self.actor_kinds.items() if view == typed]
        return '\n'.join(js) + '\n', ''.join(dts)

    def handle_types(self):
        """Each kind's handle's type, declared once at the file's head: the raw binding's branded
        number under the layer's name (TextureHandle), so a type's own page doesn't name the raw one."""
        out = ['/** A handle\'s number: of one kind (TextureHandle), what wgf.js\'s calls accept for that kind; '
               'AnyHandle of any. */\n', 'export type AnyHandle = raw.wgf_handle_t;\n']
        out += [f'export type {typed}Handle = raw.{self.ctype(typed)};\n'
                for typed in sorted(self.kind_types - {'Handle'})]
        clash = sorted(f'{t}Handle' for t in self.kind_types if f'{t}Handle' in set(self.order()) | set(self.enums))
        if clash or 'AnyHandle' in set(self.order()) | set(self.enums):
            raise MapError(f'a handle\'s type has a type\'s name: {", ".join(clash) or "AnyHandle"}')
        return ''.join(out)

    def union(self, typed):
        """An enum's type: the union of its values' numbers, as the raw one's is, declared here."""
        return ' | '.join(dict.fromkeys(str(v) for _, v, _ in self.enums[typed][1]))

    def ctype(self, typed):
        return next(c for c, t in self.kinds.items() if t == typed)

    # ---- the files ---------------------------------------------------------------------

    def outputs(self):
        head = TYPED_SOURCE.read_text(encoding='utf-8')
        js = [f'// {MARK}\n// libwgf\'s typed JS layer (bindings/js/README.md): an object for each handle, its calls '
              'its methods.\n\n' + head]
        dts = [f'// {MARK}\n\nimport * as raw from "./wgf.js";\nexport {{ attach, isAttached }} from "./wgf.js";\n'
               '/** Returns how many handles\' objects the layer holds: for a test of its sweep. */\n'
               'export declare function getHeldObjectCount(): number;\n'
               '/** What an actor kind\'s class extends: Actor, without its statics (a kind\'s create is its own). */\n'
               'declare const ActorKindBase: abstract new (handle: never) => Actor;\n' + MATH_DECLARED
               + self.handle_types()]
        for typed in self.order():
            section_js, section_dts = self.section(typed)
            js.append(section_js)
            dts.append(section_dts)
        js.append(f'{SECTION}behavior calls wgf_actor_get_kind uses Actor\nexport {{ {BEHAVIOR} }} from "./wgf.js";\n'
                  'raw.wrapBehaviorActors?.(wrapActor);\n')
        dts.append(f'\n// type {BEHAVIOR}\n' + typed_behavior())
        placed = set(self.order())
        for typed, (cname, values) in sorted(self.enums.items()):
            if typed in placed:
                continue
            js.append(f'{SECTION}enum {typed}\nexport const {typed} = Object.freeze({{ '
                      + ', '.join(f'{short}: {v}' for short, v, _ in values) + ' });\n')
            dts.append(f'\n// type {typed}\nexport type {typed} = {self.union(typed)};\n'
                       f'export declare const {typed}: {{ ' + ' '.join(f'readonly {short}: {typed};' for short, _, _ in values)
                       + ' };\n')
        return {BINDING / f'{TYPED}.js': ''.join(js), BINDING / f'{TYPED}.d.ts': ''.join(dts)}


def raw_signature(cname):
    """A call the binding writes by hand (wgf_app_run), its declaration as a function type: the
    raw binding's (src/wgf.d.ts)."""
    text = (BINDING / 'src' / 'wgf.d.ts').read_text(encoding='utf-8')
    start = text.index(f'export declare function {cname}(') + len(f'export declare function {cname}')
    params, result = text[start:text.index(';', start)].rsplit('):', 1)
    return f'{" ".join(params.split())}) => {result.strip()}'


def typed_behavior():
    """The Behavior class's declaration in the typed layer: the raw binding's (src/wgf.d.ts), its
    actor an Actor, or null where the raw one is 0."""
    text = (BINDING / 'src' / 'wgf.d.ts').read_text(encoding='utf-8')
    start = text.rindex('/**', 0, text.index('export declare class Behavior'))
    end = text.index('\n}\n', start) + 3
    block = text[start:end]
    for old, new in (('wgf_actor_t | 0', 'Actor | null'), ('): wgf_actor_t;', '): Actor | null;'),
                     ('wgf_actor_t', 'Actor'), (', or 0.', ', or null.'), ('("@name"), or 0 if', '("@name"), or null if'),
                     (' or 0 for', ' or null for')):
        block = block.replace(old, new)
    return block


def typed_outputs(binding, members, extras, docs, class_docs=None, constants=None):
    """{path: text} for wgf-typed.js and wgf-typed.d.ts: the typed layer (Typed), beside the raw
    one. `members`: gen_binding's typed_layout; `extras`: {type: [(member, doc, calls, its JS line,
    its declared signature, whether a method)]}; `constants`: {type: [(member, constant)]}."""
    return Typed(binding, members, extras, docs, class_docs, constants).outputs()


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('jstyped.py: a module the other tools import: there isn\'t anything to run')
