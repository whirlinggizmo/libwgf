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
  constants       each object-like #define a binding binds, by its meaning, so a binding
                  doesn't parse C (constants() states the shapes): its name, its type, its
                  header, and either its value (a number) or the call it evaluates and that
                  call's arguments (each a number, or an enum value's name)
  macros          each function-like macro (wgf_log_debug): its header

A header's order places its functions and enums among each other, as a binding that preserves the
header's order requires; typedefs and macros don't have one. It is a list on the header, not a position
on each item, so a change touches one line of it, and a doc comment's growing doesn't move anything.
Format 3 (format 2 carried each #define's text as `defines`; format 1 assigned each function
and enum its byte offset in its header instead). A binding
that calls libwgf through an export table uses the exported functions alone; one that
compiles C can declare the static ones too. Standard library only.
"""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'bindings' / 'libwgf-api.json'
FORMAT = 3

# The #defines in a public header that aren't constants, each with why: the log macros'
# machinery, which a binding that compiles C reaches through the macros themselves.
NOT_CONSTANTS = {
    'WGF_LOG_VFORMAT': 'the log macros\' formatter, a C library function (vsnprintf)',
    'WGF_LOG_FILE': 'the log macros\' file name, a compiler builtin (__FILE_NAME__)',
}


class ConstantError(RuntimeError):
    pass


def _tokens(text):
    """A #define's value as C's tokens: identifiers, numbers (with their suffixes and
    exponents), and single punctuators."""
    out, i = [], 0
    while i < len(text):
        ch = text[i]
        if ch.isspace():
            i += 1
        elif ch.isalnum() or ch == '_' or (ch == '.' and text[i + 1:i + 2].isdigit()):
            j = i + 1
            while j < len(text) and (text[j].isalnum() or text[j] in '_.' or (
                    text[j] in '+-' and not text[i].isalpha() and text[j - 1] in 'eE')):
                j += 1
            out.append(text[i:j])
            i = j
        else:
            out.append(ch)
            i += 1
    return out


def _number(tokens):
    """(C type, value) of a number's tokens: a literal, with a minus or not, in parentheses or
    not; None if they aren't one. An integer is int, or unsigned int with a u suffix; a
    floating literal is float with an f suffix, else double."""
    while len(tokens) >= 2 and tokens[0] == '(' and tokens[-1] == ')':
        tokens = tokens[1:-1]
    sign = 1
    if len(tokens) == 2 and tokens[0] == '-':
        sign, tokens = -1, tokens[1:]
    if len(tokens) != 1 or not (tokens[0][0].isdigit() or tokens[0][0] == '.'):
        return None
    text = tokens[0].lower()
    try:
        if text.startswith('0x'):
            return ('unsigned int' if text.endswith('u') else 'int'), sign * int(text.rstrip('u'), 16)
        if '.' in text or 'e' in text or text.endswith('f'):
            return ('float' if text.endswith('f') else 'double'), sign * float(text.rstrip('f'))
        digits = text.rstrip('u')
        if not digits.isdigit():
            return None
        base = 8 if len(digits) > 1 and digits.startswith('0') else 10
        return ('unsigned int' if text.endswith('u') else 'int'), sign * int(digits, base)
    except ValueError:
        return None


def constants(api):
    """Each #define a binding binds, by its meaning, in the headers' order. Two shapes:
      a number        {name, type, value, header}: type int, unsigned int, float, or double
      a public call   {name, type, call, args, header}: type the call's result as the header
                      spells it; each argument a number, or the name of a value of the enum
                      its parameter accepts (WGF_COLOR_RED, wgf_color_get(WGF_COLOR_STOCK_RED))
    NOT_CONSTANTS are left out. Any other shape raises ConstantError naming the #define, so a
    new shape is a decision, not a silent drop."""
    from mapping import spelled  # here: the one spelling of a type on every machine
    enum_of = {value: enum.name for enum in api.enums.values() for value in enum.values}
    out = []
    for name, (text, header) in api.defines.items():
        if name in NOT_CONSTANTS:
            continue
        tokens = _tokens(text)
        number = _number(tokens)
        if number is not None:
            out.append({'name': name, 'type': number[0], 'value': number[1], 'header': header})
            continue
        f = api.functions.get(tokens[0]) if tokens else None
        if f is None or not f.exported or len(tokens) < 3 or tokens[1] != '(' or tokens[-1] != ')':
            raise ConstantError(f'#define {name} {text}: neither a number nor a public call; bind its shape '
                                f'in tools/apijson.py (constants), or list it in NOT_CONSTANTS with why')
        groups = [[]]
        for token in tokens[2:-1]:
            if token == ',':
                groups.append([])
            else:
                groups[-1].append(token)
        groups = [] if groups == [[]] else groups
        if len(groups) != len(f.params):
            raise ConstantError(f'#define {name} {text}: {f.name} accepts {len(f.params)} argument(s), '
                                f'not {len(groups)}')
        args = []
        for group, param in zip(groups, f.params):
            accepts = spelled(param.type.replace('const ', '').strip())
            number = _number(group)
            if number is not None and accepts not in api.enums:
                args.append(number[1])
            elif len(group) == 1 and enum_of.get(group[0]) == accepts:
                args.append(group[0])
            else:
                wanted = f'a value of {accepts}' if accepts in api.enums else 'a number'
                raise ConstantError(f'#define {name} {text}: {" ".join(group)} isn\'t {wanted}, which '
                                    f'{f.name}\'s {param.name} accepts')
        out.append({'name': name, 'type': spelled(f.returns), 'call': f.name, 'args': args, 'header': header})
    for name in NOT_CONSTANTS:
        if name not in api.defines:
            raise ConstantError(f'{name}: NOT_CONSTANTS lists it, and no public header defines it')
    return out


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
        'constants': constants(api),
        'macros': [{'name': name, 'header': header} for name, header in api.macros.items()],
    }
    bound = {key: [{k: v for k, v in item.items() if k not in ('doc', 'overview', 'group', 'purpose')} for item in doc[key]]
             for key in ('headers', 'functions', 'enums', 'structs', 'typedefs', 'constants', 'macros')}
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
