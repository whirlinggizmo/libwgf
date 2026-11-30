"""libwgf's public API as JSON, for a binding made outside libwgf (one for another language,
in a repository of its own): bindings/libwgf-api.json, written by tools/gen_binding.py from the headers as
tools/headers.py reads them, and staged with the library (share/wgf/libwgf-api.json). It holds what
a binding is generated from, and nothing of how libwgf's own bindings place it:

  format          this file's layout, raised when a field changes meaning or goes
  version         libwgf's (VERSION); headers_digest, the digest its own bindings stamp (of
                  the exported calls and enums); and api_digest, of everything below but the
                  doc comments and overviews: what such a binding compares, as any change it could
                  bind changes it, and a doc's changing doesn't
  headers         each public header, from the root, with its overview (its first comment)
  functions       each exported call, and each static inline one (C's sugar over them, such
                  as the matrix helpers, for a binding that compiles C: "static" true, "exported" false), in header order:
                  its result and parameters, each type as the header spells it and as it is
                  through every typedef, whether it is variadic, its header, where its name
                  is in it (offset, in bytes), and its doc comment
  enums           each enum: its values in declaration order, its header, where its typedef's
                  name is in it (offset), its doc
  structs         each struct: its fields (an array's element type, and its count), its
                  header, its doc
  typedefs        every other typedef: what it names (a handle kind names wgf_handle_t),
                  its header, its doc
  defines         each object-like #define: its value as written, its header
  macros          each function-like macro (wgf_log_debug): its header

An offset orders a header's functions and enums among each other, as a binding that keeps
the header's order needs; typedefs and macros have none (-1 would be no better). A binding
that calls libwgf through an export table takes the exported functions alone; one that
compiles C can declare the static ones too. Standard library only.
"""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'bindings' / 'libwgf-api.json'
FORMAT = 1


def _type(spelled, canonical):
    return {'type': spelled, 'canonical': canonical}


def write(api, version, stamp, mark):
    """bindings/libwgf-api.json's text, from the headers' model."""
    doc = {
        'generated': mark,
        'format': FORMAT,
        'version': version,
        'headers_digest': stamp,
        'headers': [{'path': h, 'overview': api.overviews.get(h, '')} for h in api.headers],
        'functions': [{
            'name': f.name,
            'returns': _type(f.returns, f.returns_canonical),
            'params': [dict(name=p.name, **_type(p.type, p.canonical)) for p in f.params],
            'variadic': f.variadic,
            'exported': f.exported,
            'static': f.static,
            'header': f.header,
            'offset': f.offset,
            'doc': f.doc,
        } for f in api.functions.values() if f.exported or f.static],
        'enums': [{
            'name': e.name,
            'values': [{'name': name, 'value': value} for name, value in e.values.items()],
            'header': e.header,
            'offset': e.offset,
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
    bound = {key: [{k: v for k, v in item.items() if k not in ('doc', 'overview')} for item in doc[key]]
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
