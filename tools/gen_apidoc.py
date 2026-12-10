#!/usr/bin/env python3
"""Write libwgf's API reference as HTML, one for each language a game is written in: C by its
headers, and JS and TypeScript by the typed layer's objects, each member linked to the C
call it wraps and each C call to its names in JS.

    tools/gen_apidoc.py [--out DIR]

The headers are read as every tool reads them (tools/headers.py: clang's parse, never their
text); each exported call is placed as the bindings place it (tools/mapping.py's Binding, which
tools/gen_binding.py writes them by), and its TypeScript signature as the JS binding
declares it (tools/jstyped.py's Typed). Every doc is the headers' (a call's own comment, its group's as
the bindings apply it, or, where that is a member's above it on the page, a link to it).

  c/<header>.html    a page a public header, grouped by layer: its overview, its documented
                     types (a handle kind's typedef), enums, structs, and calls in header order, each its C signature and its names in
                     JS, or that it is C's alone (a static inline, or one the binding skips)
  js/<Type>.html     a page a type of the typed JS layer (wgf-typed.js): a handle kind's class
                     (its methods on its object, texture.getWidth(), and its statics,
                     Texture.create(path)), an actor's kind (a subclass of Actor), a component
                     (a facet, actor.collider, listed on Actor's page too), a header's other
                     calls (a namespace, Draw.text), or an enum; each member's TypeScript
                     signature as wgf-typed.d.ts declares it, and its raw name (wgf.js), for
                     plain JS and TypeScript alike

llms.txt, at the root, is an index for agents (tools/llms.py's, as PixiJS's): a line a type of
the typed JS layer, by what a game does with it, and a line an example, each linking its page or
its source. llms-medium.txt is the guides a game's developer reads, whole; llms-full.txt the
index, the guides, and every type's calls with their docs, as text; llms-c.txt the index for C, a
line a header.

The root's index.html opens the two and searches every one of them by name, in the page,
without a server (api-index.json); each language's index searches its own. The out directory
(default build/apidoc/) also contains api.css and api.js; tools/build_pages.py places it in the
GitHub Pages site at api/. The JS runtime's own exports (attach, Behavior) are written by
hand in bindings/js/src/ and described in bindings/js/README.md, not here. Standard library
only.
"""
import argparse
import html
import json
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import headers  # noqa: E402
import jstyped  # noqa: E402
import llms  # noqa: E402
import mapping  # noqa: E402
from llms import layer_of, layer_order  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
REPOSITORY = 'https://github.com/whirlinggizmo/libwgf'
LANGUAGES = {'c': 'C', 'js': 'JS and TypeScript'}

CSS = """:root { --bg: #0f1115; --panel: #171a21; --line: #2a2f3a; --text: #d3d8e2; --dim: #8b93a3;
  --accent: #7ea2ff; --code: #e6c07b; color-scheme: dark; }
* { box-sizing: border-box; }
body { margin: 0; background: var(--bg); color: var(--text); font: 15px/1.55 system-ui, sans-serif; }
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
code, pre { font: 13px/1.5 ui-monospace, SFMono-Regular, Menlo, Consolas, monospace; }
code { color: var(--code); }
pre { background: var(--panel); border: 1px solid var(--line); border-radius: 6px; padding: 10px 12px;
  overflow-x: auto; color: var(--text); white-space: pre-wrap; }
.layout { display: flex; min-height: 100vh; }
nav { width: 270px; flex: none; background: var(--panel); border-right: 1px solid var(--line);
  padding: 16px 12px; position: sticky; top: 0; height: 100vh; overflow-y: auto; }
nav .langs { display: flex; gap: 6px; margin: 8px 0 4px; flex-wrap: wrap; }
nav .langs a { padding: 2px 8px; border: 1px solid var(--line); border-radius: 12px; font-size: 13px; }
nav .langs a.here { background: #243050; border-color: #3a4f86; }
nav h2 { font-size: 12px; text-transform: uppercase; letter-spacing: .08em; color: var(--dim); margin: 16px 0 4px; }
nav ul { list-style: none; margin: 0; padding: 0; }
nav li a { display: block; padding: 2px 6px; border-radius: 4px; font: 13px ui-monospace, monospace; }
nav li a.here { background: #243050; }
main { flex: 1; min-width: 0; padding: 24px 32px 64px; max-width: 980px; }
h1 { margin: 0 0 4px; font-size: 26px; }
.sub { color: var(--dim); margin: 0 0 20px; }
h2.section { margin: 36px 0 8px; padding-bottom: 4px; border-bottom: 1px solid var(--line); font-size: 18px; }
.item { margin: 18px 0 26px; }
.item h3 { margin: 0 0 6px; font: 600 15px ui-monospace, monospace; }
.names { color: var(--dim); font-size: 13px; margin: 2px 0 6px; }
.names code { color: var(--text); }
.doc p { margin: 6px 0; }
.doc ul { margin: 6px 0; padding-left: 22px; }
.doc li { margin: 3px 0; }
table { border-collapse: collapse; margin: 6px 0; font-size: 13px; }
td, th { border: 1px solid var(--line); padding: 3px 8px; text-align: left; }
.search { width: 100%; padding: 8px 10px; margin: 8px 0 14px; background: var(--bg); color: var(--text);
  border: 1px solid var(--line); border-radius: 6px; font: inherit; }
.results li { margin: 2px 0; font: 13px ui-monospace, monospace; }
.results .where { color: var(--dim); }
.cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 12px; margin: 16px 0; }
.cards a { display: block; padding: 14px 16px; background: var(--panel); border: 1px solid var(--line);
  border-radius: 8px; color: var(--text); }
.cards a b { color: var(--accent); font-size: 17px; display: block; margin-bottom: 4px; }
@media (max-width: 760px) { .layout { display: block; } nav { width: auto; height: auto; position: static; }
  main { padding: 16px; } }
"""

JS = """// The search: every name in api-index.json (the root's), or one language's (the box's
// data-lang), shown as you type; it doesn't fetch anything but that file.
(async () => {
  const box = document.querySelector('.search'), list = document.querySelector('.results');
  if (!box) return;
  const root = box.dataset.root || '', lang = box.dataset.lang || '';
  const all = await (await fetch(root + 'api-index.json')).json();
  const items = lang ? all.filter(i => i.lang === lang) : all;
  const show = () => {
    const q = box.value.trim().toLowerCase();
    list.innerHTML = '';
    if (!q) return;
    const found = items.filter(i => i.name.toLowerCase().includes(q) || (i.also || '').toLowerCase().includes(q));
    for (const i of found.slice(0, 200)) {
      const li = document.createElement('li');
      const a = Object.assign(document.createElement('a'), {href: root + i.page, textContent: i.name});
      const where = Object.assign(document.createElement('span'), {className: 'where',
        textContent: '  ' + (lang ? '' : i.langName + ', ') + i.where});
      li.append(a, where);
      list.append(li);
    }
    if (found.length > 200) list.append(Object.assign(document.createElement('li'), {textContent: `... ${found.length - 200} more`}));
  };
  box.addEventListener('input', show);
  show();
})();
"""


def inline(text):
    """`code` spans as <code>, the rest escaped."""
    return ''.join(f'<code>{html.escape(part)}</code>' if i % 2 else html.escape(part)
                   for i, part in enumerate(text.split('`')))


def doc_html(text):
    """A doc comment as HTML: its paragraphs (blank lines apart) as paragraphs; a run of
    lines starting "- " as a list, an item's indented lines joined to it; and a block laid
    out in columns (a table of keys and their defaults) as it is."""
    out = []
    for block in (text or '').split('\n\n'):
        lines = block.split('\n')
        if not block.strip():
            continue
        if any(line.startswith('- ') for line in lines):
            lead, items = [], []
            for line in lines:
                if line.startswith('- '):
                    items.append(line[2:].strip())
                elif items and line.startswith(' '):
                    items[-1] += ' ' + line.strip()
                elif items:
                    items.append(line.strip())
                else:
                    lead.append(line.strip())
            if lead:
                out.append(f'<p>{inline(" ".join(lead))}</p>')
            out.append('<ul>' + ''.join(f'<li>{inline(item)}</li>' for item in items) + '</ul>')
        elif any(line.startswith(' ') or '   ' in line.strip() for line in lines):
            out.append(f'<pre>{html.escape(block)}</pre>')
        else:
            out.append(f'<p>{inline(" ".join(line.strip() for line in lines))}</p>')
    return '<div class="doc">' + ''.join(out) + '</div>' if out else ''


def c_page(header):
    return Path(header).stem + '.html'


def c_signature(f):
    params = ', '.join(f'{p.type} {p.name}' if p.name else p.type for p in f.params) or 'void'
    if f.variadic:
        params += ', ...'
    ret = f.returns if f.returns.endswith('*') else f.returns + ' '
    return f'{ret}{f.name}({params});'


def ts_signature(typed_layer, f, method, returns_as=None):
    """The member's TypeScript parameters and result, as wgf-typed.d.ts declares it: a method
    without its object's handle (a vector result's plain overload, not its generic one)."""
    _, params, ret = typed_layer.signatures(f, method, returns_as)[-1]
    return params, ret


class Docs:
    """A page's docs: a member's own, or a link to the member above whose doc its group shares."""

    def __init__(self, docs):
        self.docs, self.owner = docs, {}

    def html(self, f, anchor):
        if f.doc:
            self.owner.setdefault(f.doc, (anchor, f.name))
            return doc_html(f.doc)
        text = self.docs.get(f.name, '')
        if text in self.owner:
            above, name = self.owner[text]
            return f'<p class="names">See <a href="#{html.escape(above)}"><code>{html.escape(name)}</code></a>, above.</p>'
        return doc_html(text)


def nav_html(lang, groups, here=None):
    langs = ''.join(f'<a{" class=" + chr(34) + "here" + chr(34) if key == lang else ""} href="../{key}/index.html">'
                    f'{html.escape(name)}</a>' for key, name in LANGUAGES.items())
    out = ['<nav>', '<a href="../index.html"><b>libwgf API</b></a>', f'<div class="langs">{langs}</div>']
    for layer, entries in groups:
        out.append(f'<h2>{html.escape(layer)}</h2><ul>')
        for pg, label in entries:
            cls = ' class="here"' if pg == here else ''
            out.append(f'<li><a{cls} href="{pg}">{html.escape(label)}</a></li>')
        out.append('</ul>')
    out.append('</nav>')
    return ''.join(out)


def page(title, nav, body, css='../api.css', script='../api.js'):
    return (f'<!doctype html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
            f'<meta name="viewport" content="width=device-width, initial-scale=1">\n<title>{html.escape(title)}</title>\n'
            f'<link rel="stylesheet" href="{css}">\n</head>\n<body>\n<div class="layout">{nav}<main>{body}</main></div>\n'
            f'<script src="{script}"></script>\n</body>\n</html>\n')


def search_box(lang, placeholder):
    data = f' data-lang="{lang}"' if lang else ''
    root = '../' if lang else ''
    return (f'<input class="search" type="search" placeholder="{html.escape(placeholder)}" data-root="{root}"'
            f'{data} autofocus><ul class="results"></ul>')


class Reference:
    def __init__(self, api):
        self.api = api
        self.binding = mapping.Binding(api)
        self.docs = self.binding.docs()
        self.typed = jstyped.Typed(self.binding, {}, {}, {}, None, None)  # its signatures, as wgf-typed.d.ts's
        self.over = self.binding.over()
        self.facets = self.binding.facets()
        self.views = set(self.binding.actor_kinds().values())
        self.index = []
        # each exported call's place: C name -> (type, member, method?, its name as written:
        # texture.getWidth, Texture.create, actor.collider.setRadius)
        self.placed, self.members = {}, {}
        for f in self.binding.functions:
            if f.name in mapping.SKIPPED:
                continue
            try:
                self.placed[f.name] = llms.typed_call(self.binding, f)
            except mapping.MapError:
                continue
            self.members.setdefault(self.placed[f.name][0], []).append(f)
        self.enum_types = {typed: cname for cname, typed in self.binding.enums.items()}
        self.class_docs = self.binding.class_docs()

    def type_layer(self, typed):
        fs = self.members.get(typed)
        header = fs[0].header if fs else self.api.enums[self.enum_types[typed]].header
        return layer_of(header)

    def type_groups(self):
        names = set(self.members) | set(self.enum_types)
        layers = {}
        for typed in names:
            layers.setdefault(self.type_layer(typed), []).append(typed)
        return [(layer, [(f'{h}.html', h) for h in sorted(layers[layer])]) for layer in layer_order() if layer in layers]

    def kind_of(self, typed, markdown=False):
        """What a type is, stated in a line: HTML, or Markdown for the full file."""
        def code(text):
            return f'`{text}`' if markdown else f'<code>{html.escape(text)}</code>'

        def link(page, text):
            return code(text) if markdown else f'<a href="{page}.html">{code(text)}</a>'

        if typed in self.enum_types:
            return f'an enum, an object of the values of {code(self.enum_types[typed])}'
        for ctype, kind in self.binding.kinds.items():
            if kind == typed:
                return (f'a class, an object for each {code(ctype)}, its calls its methods; '
                        f'{code(typed + ".from(handle)")} returns a handle\'s object; null is none')
        if typed in self.views:
            return f'an actor\'s kind, a class extending {link("Actor", "Actor")}: an actor of the kind is an object of it'
        if typed in self.facets:
            return (f'a component, a facet of an {link("Actor", "Actor")}: {code("actor." + self.facets[typed])}, '
                    f'made once for each actor and kept')
        if typed in self.over:
            return f'calls on a {link(self.over[typed], self.over[typed])}, its methods'
        return 'a namespace, a frozen object of functions'

    def write_c(self, out):
        by_header = {}
        for f in self.api.functions.values():
            by_header.setdefault(f.header, {'f': [], 'e': [], 's': []})['f'].append(f)
        for e in self.api.enums.values():
            by_header.setdefault(e.header, {'f': [], 'e': [], 's': []})['e'].append(e)
        for s in self.api.structs.values():
            by_header.setdefault(s.header, {'f': [], 'e': [], 's': []})['s'].append(s)
        shown = [h for h in self.api.headers if h in by_header or self.api.overviews.get(h)]
        layers = {}
        for h in shown:
            layers.setdefault(layer_of(h), []).append(h)
        groups = [(layer, [(c_page(h), Path(h).name) for h in sorted(layers[layer], key=lambda h: Path(h).name)])
                  for layer in layer_order() if layer in layers]
        header_of = {c_page(h): h for h in shown}
        for _, entries in groups:
            for pg, name in entries:
                h = header_of[pg]
                d = by_header.get(h, {'f': [], 'e': [], 's': []})
                body = [f'<h1>{html.escape(name)}</h1>',
                        f'<p class="sub">C &middot; {html.escape(layer_of(h))} &middot; '
                        f'<a href="{REPOSITORY}/blob/main/{html.escape(h)}">{html.escape(h)}</a></p>',
                        doc_html(self.api.overviews.get(h, ''))]
                types = [(name, target) for name, (target, header) in self.api.typedefs.items()
                         if header == h and self.api.type_docs.get(name)]
                if types:
                    body.append('<h2 class="section">Types</h2>')
                    for tname, target in types:
                        typed = self.binding.kinds.get(tname)
                        names = (f'<p class="names">JS: <a href="../js/{typed}.html"><code>{typed}</code></a></p>'
                                 if typed else '')
                        body.append(f'<div class="item" id="{html.escape(tname)}"><h3>{html.escape(tname)}</h3>'
                                    f'<pre>typedef {html.escape(target)} {html.escape(tname)};</pre>{names}'
                                    f'{doc_html(self.api.type_docs[tname])}</div>')
                        self.index.append({'lang': 'c', 'name': tname, 'page': f'c/{pg}#{tname}', 'where': name})
                if d['e']:
                    body.append('<h2 class="section">Enums</h2>')
                    for e in d['e']:
                        typed = self.binding.enums.get(e.name)
                        rows = ''.join(f'<tr><td><code>{html.escape(k)}</code></td><td>{v}</td></tr>' for k, v in e.values.items())
                        names = (f'<p class="names">JS: <a href="../js/{typed}.html"><code>{typed}</code></a></p>'
                                 if typed else '')
                        body.append(f'<div class="item" id="{html.escape(e.name)}"><h3>{html.escape(e.name)}</h3>{names}'
                                    f'{doc_html(e.doc)}<table>{rows}</table></div>')
                        self.index.append({'lang': 'c', 'name': e.name, 'page': f'c/{pg}#{e.name}', 'where': name})
                if d['s']:
                    body.append('<h2 class="section">Structs</h2>')
                    for s in d['s']:
                        rows = ''.join(f'<tr><td><code>{html.escape(fl.type)}</code></td><td><code>{html.escape(fl.name)}'
                                       f'{f"[{fl.count}]" if fl.count else ""}</code></td></tr>' for fl in s.fields)
                        table = f'<table>{rows}</table>' if rows else ''
                        body.append(f'<div class="item" id="{html.escape(s.name)}"><h3>{html.escape(s.name)}</h3>'
                                    f'{doc_html(s.doc)}{table}</div>')
                        self.index.append({'lang': 'c', 'name': s.name, 'page': f'c/{pg}#{s.name}', 'where': name})
                if d['f']:
                    body.append('<h2 class="section">Calls</h2>')
                    docs = Docs(self.docs)
                    for f in d['f']:
                        if f.name in self.placed:
                            typed, member, _, written = self.placed[f.name]
                            names = (f'<p class="names">JS and TypeScript: <a href="../js/{typed}.html#{member}">'
                                     f'<code>{written}</code></a>, raw <code>wgf.{html.escape(f.name)}</code></p>')
                        elif f.exported:
                            names = '<p class="names">not in the binding as a member (its runtime reaches it by hand)</p>'
                        else:
                            names = '<p class="names">C alone (static inline)</p>'
                        body.append(f'<div class="item" id="{html.escape(f.name)}"><h3>{html.escape(f.name)}</h3>'
                                    f'<pre>{html.escape(c_signature(f))}</pre>{names}{docs.html(f, f.name)}</div>')
                        self.index.append({'lang': 'c', 'name': f.name, 'page': f'c/{pg}#{f.name}', 'where': name})
                (out / pg).write_text(page(f'{name}: libwgf C API', nav_html('c', groups, pg), ''.join(body)), encoding='utf-8')
        intro = ('<h1>C</h1><p class="sub">libwgf\'s public headers, as a C application includes them, by layer.</p>'
                 + search_box('c', 'Search the C API'))
        listing = []
        for layer, entries in groups:
            listing.append(f'<h2 class="section">{html.escape(layer)}</h2><ul>')
            for pg, name in entries:
                first = (self.api.overviews.get(header_of[pg], '') or '').split('\n\n')[0].replace('\n', ' ')
                if len(first) > 160:
                    first = first[:157].rsplit(' ', 1)[0] + '...'
                listing.append(f'<li><a href="{pg}"><code>{html.escape(name)}</code></a> {inline(first)}</li>')
            listing.append('</ul>')
        (out / 'index.html').write_text(page('libwgf C API', nav_html('c', groups), intro + ''.join(listing)), encoding='utf-8')
        return len(shown)

    def write_types(self, out, lang):
        """The typed JS layer's pages: a type each."""
        groups = self.type_groups()
        label = LANGUAGES[lang]
        for _, entries in groups:
            for pg, typed in entries:
                body = [f'<h1>{html.escape(typed)}</h1>',
                        f'<p class="sub">{html.escape(label)} &middot; {html.escape(self.type_layer(typed))} &middot; '
                        f'{self.kind_of(typed)}</p>']
                if typed in self.enum_types:
                    cname = self.enum_types[typed]
                    enum = self.api.enums[cname]
                    body.append(doc_html(enum.doc))
                    rows = ''.join(f'<tr><td><code>{typed}.{html.escape(short)}</code></td><td>{v}</td>'
                                   f'<td><code>{html.escape(c)}</code></td></tr>'
                                   for short, v, c in mapping.enum_members(self.binding, cname))
                    body.append(f'<p class="names">wraps <a href="../c/{c_page(enum.header)}#{cname}"><code>{html.escape(cname)}'
                                f'</code></a></p><table>{rows}</table>')
                    self.index.append({'lang': lang, 'name': typed, 'page': f'{lang}/{pg}', 'where': 'an enum', 'also': cname})
                else:
                    body.append(doc_html(self.class_docs.get(typed, '')))
                    body.append('<h2 class="section">Members</h2>')
                    if typed == 'Actor':
                        body.append(self.facets_html())
                    docs = Docs(self.docs)
                    for f in self.members.get(typed, []):
                        member, declared, written = self.declared(typed, f)
                        raw = f'; raw <code>wgf.{html.escape(f.name)}</code>'
                        wraps = (f'<p class="names">wraps <a href="../c/{c_page(f.header)}#{f.name}">'
                                 f'<code>{html.escape(f.name)}</code></a>{raw}</p>')
                        body.append(f'<div class="item" id="{html.escape(member)}"><h3>{html.escape(member)}</h3>'
                                    f'<pre>{html.escape(declared)}</pre>{wraps}{docs.html(f, member)}</div>')
                        self.index.append({'lang': lang, 'name': written, 'page': f'{lang}/{pg}#{member}',
                                           'where': typed, 'also': f.name})
                (out / pg).write_text(page(f'{typed}: libwgf {label} API', nav_html(lang, groups, pg), ''.join(body)),
                                      encoding='utf-8')
        intro = ('<h1>JS and TypeScript</h1><p class="sub">The typed JS layer (<code>wgf-typed.js</code>), by layer: '
                 'an object for each handle, its calls its methods (<code>texture.getWidth()</code>), a create a static '
                 '(<code>Texture.create(path)</code>), an actor\'s kind a subclass of <code>Actor</code> '
                 '(<code>Sprite</code>), a component a facet on every actor (<code>actor.collider</code>), every other '
                 'header\'s calls a frozen namespace of functions (<code>Draw.text(...)</code>), and each enum an object '
                 'of its values. A handle that isn\'t there is null. Plain JS runs it as it is; TypeScript checks it '
                 'through <code>wgf-typed.d.ts</code>, whose signatures these are. The raw layer (<code>wgf.js</code>) is '
                 'the same calls under their C names.</p>')
        listing = []
        for layer, entries in groups:
            listing.append(f'<h2 class="section">{html.escape(layer)}</h2><p>'
                           + ', '.join(f'<a href="{pg}"><code>{html.escape(name)}</code></a>' for pg, name in entries) + '</p>')
        (out / 'index.html').write_text(page(f'libwgf {label} API', nav_html(lang, groups),
                                             intro + search_box(lang, f'Search the {label} API') + ''.join(listing)),
                                        encoding='utf-8')
        return sum(len(e) for _, e in groups)

    def declared(self, typed, f):
        """(member, its declaration as written, its name as written) for a call's member: a method
        on its object (`texture.getWidth(): number`), a static or a namespace's function on its type
        (`Texture.create(path: string | null): Texture | null`). A view's create returns its class."""
        _, member, method, written = self.placed[f.name]
        returns_as = typed if typed in self.views and not method and member.startswith('create') else None
        params, ret = ts_signature(self.typed, f, method, returns_as)
        return member, f'{written}({params}): {ret}', written

    def facets_html(self):
        """Actor's facets, a getter each, each linking its page."""
        rows = ''.join(f'<tr><td><code>actor.{getter}</code></td><td><a href="{facet}.html"><code>{facet}</code></a>'
                       f'</td></tr>' for facet, getter in sorted(self.facets.items(), key=lambda kv: kv[1]))
        return ('<h2 class="section">Facets</h2><p>A component\'s calls, on an object every actor has a getter for, '
                'made the first time it is read and kept: <code>actor.collider.setRadius(8)</code>.</p>'
                f'<table>{rows}</table>')


def reference_text(ref):
    """The typed JS layer's reference as Markdown, for the full file: a type a heading, by
    name, each member its TypeScript signature and its doc, each enum its values."""
    out = ['# libwgf: every type of the typed JS layer', '']
    for typed in sorted(set(ref.members) | set(ref.enum_types)):
        out += [f'## {typed}', '']
        if typed in ref.enum_types:
            cname = ref.enum_types[typed]
            doc = ' '.join((ref.api.enums[cname].doc or '').split())
            out += ([doc, ''] if doc else []) + [f'An enum (`{cname}`): ' + ', '.join(
                f'`{typed}.{short}` = {v}' for short, v, _ in mapping.enum_members(ref.binding, cname)) + '.', '']
            continue
        line = ref.kind_of(typed, markdown=True)
        out += [line[:1].upper() + line[1:] + '.', '']
        if ref.class_docs.get(typed):
            out += [ref.class_docs[typed].strip(), '']
        if typed == 'Actor':
            out += ['Facets, a component\'s calls on an object made once for each actor and kept: ' + ', '.join(
                f'`actor.{getter}` ({facet})' for facet, getter in sorted(ref.facets.items(), key=lambda kv: kv[1]))
                + '.', '']
        said = {}
        for f in ref.members.get(typed, []):
            member, declared, written = ref.declared(typed, f)
            doc = (f.doc or ref.docs.get(f.name, '')).strip()
            out += [f'### {written}', '', '```ts', declared, '```', '']
            if doc and doc in said:
                out += [f'See `{said[doc]}`, above.', '']
            elif doc:
                said[doc] = written
                out += [doc, '']
    return '\n'.join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / 'build' / 'apidoc')
    args = ap.parse_args()
    api = headers.read(ROOT, None, None)
    if api is None:
        print('gen_apidoc: no clang (Emscripten brings one); nothing written', file=sys.stderr)
        return 1
    out = args.out.resolve()
    if out.exists():
        shutil.rmtree(out)
    for lang in LANGUAGES:
        (out / lang).mkdir(parents=True)
    ref = Reference(api)
    header_count = ref.write_c(out / 'c')
    type_count = ref.write_types(out / 'js', 'js')
    for item in ref.index:
        item['langName'] = LANGUAGES[item['lang']]
    cards = ''.join(f'<a href="{key}/index.html"><b>{html.escape(name)}</b>{text}</a>' for key, name, text in (
        ('c', 'C', f'{header_count} public headers, by layer'),
        ('js', 'JS and TypeScript', f'{type_count} types: the typed layer\'s objects, with their TypeScript signatures')))
    body = ('<h1>libwgf API</h1>'
            f'<p class="sub">The API of <a href="{REPOSITORY}">libwgf</a>, a C game framework, in each language a game is '
            'written in, from the headers\' own doc comments. Each JS member links to the C call it wraps.</p>'
            f'<div class="cards">{cards}</div>' + search_box('', 'Search every language'))
    nav = '<nav><a href="index.html"><b>libwgf API</b></a><div class="langs">' + ''.join(
        f'<a href="{key}/index.html">{html.escape(name)}</a>' for key, name in LANGUAGES.items()) + '</div></nav>'
    (out / 'index.html').write_text(page('libwgf API', nav, body, 'api.css', 'api.js'), encoding='utf-8')
    (out / 'api-index.json').write_text(json.dumps(ref.index, separators=(',', ':')), encoding='utf-8')
    source = f'{REPOSITORY}/blob/main/'
    index = llms.index(
        api, lambda name: f'js/{name}.html', lambda name: source + f'examples/c/{name}/main.c',
        source + 'bindings/js/README.md', js_example_link=lambda name: source + f'examples/js/{name}/main.js',
        guide_link='llms-medium.txt', full_link='llms-full.txt', c_link='llms-c.txt',
        feature_link=source + 'bindings/js/tests/feature-test/feature.js')
    guides = llms.guides()
    (out / 'llms.txt').write_text(index, encoding='utf-8')
    (out / 'llms-medium.txt').write_text(guides, encoding='utf-8')
    (out / 'llms-c.txt').write_text(llms.index_c(
        api, lambda name: f'c/{name[:-2]}.html', lambda name: source + f'examples/c/{name}/main.c'), encoding='utf-8')
    (out / 'llms-full.txt').write_text('\n'.join((index, guides, reference_text(ref))), encoding='utf-8')
    (out / 'api.css').write_text(CSS, encoding='utf-8')
    (out / 'api.js').write_text(JS, encoding='utf-8')
    names = sum(1 for i in ref.index if i['lang'] == 'c')
    print(f'gen_apidoc: C {header_count} header(s), JS {type_count} type(s), {names} C name(s), in {out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
