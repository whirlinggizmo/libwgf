"""libwgf's public API as JSON, for a binding made outside libwgf (one for another language,
in a repository of its own): bindings/libwgf-api.json, written by tools/gen_binding.py from the headers as
tools/headers.py reads them, and staged with the library (libwgf-api.json at the top of the staged tree). It contains
what a binding is generated from, and not how libwgf's own bindings place it:

  format          this file's layout, raised when a field changes meaning or goes
  version         libwgf's (VERSION); headers_digest, the digest its own bindings stamp (of
                  the exported calls and enums); and api_digest, of everything below but the
                  doc comments, overviews, and index's data: what such a binding compares, as any change it could
                  bind changes it, and a doc's changing doesn't
  headers         each public header, from the root, with its overview (its first comment)
                  and its order: the names of its functions and enums, as the header declares them;
                  and, for an index for agents (an llms.txt in the binding's own names, as
                  tools/llms.py writes the JS binding's), its group (what a game does with it, one
                  of index's) and its purpose (a line, '' where its comments don't state one)
  index           what such an index has besides: groups, the groups' titles in order; and how,
                  a handful of tasks an agent names in words the API's names don't, each its
                  task, how (a sentence, each call by its C name in backticks, for a binding to
                  replace with its own), calls (those names), and example (a C example's, or '')
  functions       each exported call, and each static inline one (C's sugar over them, such
                  as the matrix helpers, for a binding that compiles C: "static" true, "exported" false), in header order:
                  its result and parameters, each type as the header spells it and as it is
                  through every typedef, whether it is variadic, its header, and its doc comment;
                  "creates" true for a call that returns a new reference to a resource
                  (WGF_API_CREATE: the resource owner's where one is set, wgf_resource.h)
  enums           each enum: its values in declaration order, its header, its doc; "flags" true
                  for one whose values are combined with or (its name ends _flag_t, each value 0
                  or one bit), which a binding emits as values that combine in its own idiom, as
                  the calls that accept them accept an unsigned int
  structs         each struct: its fields (an array's element type, and its count), its
                  header, its doc
  typedefs        every other typedef: what it names (a handle kind names wgf_handle_t),
                  its header, its doc
  defines         each object-like #define: its value as written, its header
  macros          each function-like macro (wgf_log_debug): its header

A header's order places its functions and enums among each other, as a binding that preserves the
header's order requires; typedefs and macros don't have one. It is a list on the header, not a position
on each item, so a change touches one line of it, and a doc comment's growing doesn't move anything.
Format 2 (format 1 assigned each function and enum its byte offset in its header instead). A binding
that calls libwgf through an export table uses the exported functions alone; one that
compiles C can declare the static ones too. Standard library only.
"""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'bindings' / 'libwgf-api.json'
FORMAT = 2


def _type(spelled, canonical):
    return {'type': spelled, 'canonical': canonical}


def write(api, version, stamp, mark):
    """bindings/libwgf-api.json's text, from the headers' model."""
    import llms  # here: it reads the headers' model, which this module doesn't otherwise require
    shared = llms.shared(api)
    declared = [f for f in api.functions.values() if f.exported or f.static] + list(api.enums.values())
    order = {}
    for item in sorted(declared, key=lambda item: (item.header, item.offset)):
        order.setdefault(item.header, []).append(item.name)
    doc = {
        'generated': mark,
        'format': FORMAT,
        'version': version,
        'headers_digest': stamp,
        'headers': [{'path': h, 'overview': api.overviews.get(h, ''), 'order': order.get(h, []),
                     **shared['headers'][h]} for h in api.headers],
        'index': {'groups': shared['groups'], 'how': shared['how']},
        'functions': [{
            'name': f.name,
            'returns': _type(f.returns, f.returns_canonical),
            'params': [dict(name=p.name, **_type(p.type, p.canonical)) for p in f.params],
            'variadic': f.variadic,
            'exported': f.exported,
            'creates': f.creates,
            'static': f.static,
            'header': f.header,
            'doc': f.doc,
        } for f in api.functions.values() if f.exported or f.static],
        'enums': [{
            'name': e.name,
            'values': [{'name': name, 'value': value} for name, value in e.values.items()],
            'flags': e.name.endswith('_flag_t'),
            'header': e.header,
            'doc': e.doc,
        } for e in api.enums.values()],
        'structs': [{
            'name': s.name,
            'fields': [{'name': x.name, 'type': x.type, 'count': x.count} for x in s.fields],
            'header': s.header,
            'doc': s.doc,
        } for s in api.structs.values()],
        'typedefs': [{'name': name, 'type': target, 'header': header, 'doc': api.type_docs.get(name, '')}
                     for name, (target, header) in api.typedefs.items()],
        'defines': [{'name': name, 'value': value, 'header': header}
                    for name, (value, header) in api.defines.items()],
        'macros': [{'name': name, 'header': header} for name, header in api.macros.items()],
    }
    bound = {key: [{k: v for k, v in item.items() if k not in ('doc', 'overview', 'group', 'purpose')} for item in doc[key]]
             for key in ('headers', 'functions', 'enums', 'structs', 'typedefs', 'defines', 'macros')}
    doc['api_digest'] = hashlib.sha256(json.dumps(bound, sort_keys=True).encode()).hexdigest()[:16]
    order = ['generated', 'format', 'version', 'headers_digest', 'api_digest']
    doc = {key: doc[key] for key in order + [k for k in doc if k not in order]}
    return json.dumps(doc, indent=1, ensure_ascii=False) + '\n'


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module tools/gen_binding.py imports: '
                                   'run it to write bindings/libwgf-api.json.').parse_args()
    raise SystemExit('apijson.py: a module tools/gen_binding.py imports: run that to write bindings/libwgf-api.json')
