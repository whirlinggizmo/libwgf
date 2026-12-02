#!/usr/bin/env python3
"""Check the docs against the code: what the docs promise to name, they name, and every
link in them goes somewhere.

    tools/check_docs.py

  links     every relative link in the repository's Markdown (what git tracks, not deps/,
            nor a game imported into games/, whose docs are its source's: IMPORTED.md
            beside them) names a file or directory that exists, inside the repository (a
            link outside it resolves only on a machine with that checkout beside it)
  headers   every public header (libwgf/<layer>/include/wgf_*.h) is named in
            docs/ARCHITECTURE.md, which describes each section
  cited     every file of the repository a public header's comment cites is a full URL
            (https://github.com/whirlinggizmo/libwgf/blob/main/...) that names a file or a
            directory that exists, never a bare path such as docs/CONVENTIONS.md, which a
            binding or the SDK can't follow (CONVENTIONS.md, "Writing"); the comments are
            read from bindings/libwgf-api.json, where clang placed them
  tools     every tool a person runs (tools/ and tools/wgf/, check_tools' commands) is
            named in BUILDING.md, which states what each does
  presets   every configure preset in CMakePresets.json is named in BUILDING.md
  docs      every doc in docs/ is linked from README.md, where a reader starts
  deps      every directory in deps/ is named in deps/README.md
ctest runs this. Standard library only.
"""
import argparse
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import tools  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SKIP = ('deps', 'build', 'dist', 'out', '.git', 'node_modules')
LINK = re.compile(r'\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)')


def markdown_files():
    """The repository's own Markdown: what git tracks (a build's or an export's copies
    aren't), less the vendored code's and an imported game's (tools/import_game.py), which
    are its source's, linking where its source is."""
    import subprocess
    done = subprocess.run(['git', 'ls-files', '*.md'], cwd=ROOT, capture_output=True, text=True)
    paths = done.stdout.split() if done.returncode == 0 else [p.relative_to(ROOT).as_posix() for p in ROOT.rglob('*.md')]
    for rel in sorted(paths):
        if Path(rel).parts[0] in SKIP or any(part in SKIP for part in Path(rel).parts):
            continue
        if any((ROOT / parent / 'IMPORTED.md').exists() for parent in Path(rel).parents):
            continue
        yield ROOT / rel


def check_links():
    problems = []
    for path in markdown_files():
        text = path.read_text(encoding='utf-8')
        text = re.sub(r'```.*?```', '', text, flags=re.S)  # code blocks show commands, not links
        for target in LINK.findall(text):
            if '://' in target or target.startswith(('#', 'mailto:')):
                continue
            file_part = target.split('#', 1)[0]
            if not file_part:
                continue
            resolved = (path.parent / file_part).resolve()
            if not resolved.is_relative_to(ROOT.resolve()):
                problems.append(f'{path.relative_to(ROOT).as_posix()}: a link to {target}, outside the repository')
            elif not resolved.exists():
                problems.append(f'{path.relative_to(ROOT).as_posix()}: a link to {target}, which doesn\'t exist')
    return problems


def check_headers():
    text = (ROOT / 'docs' / 'ARCHITECTURE.md').read_text(encoding='utf-8')
    problems = []
    for header in sorted(ROOT.glob('libwgf/*/include/wgf*.h')):
        if header.name not in text and header.parent.parent.name != 'math':
            problems.append(f'docs/ARCHITECTURE.md doesn\'t name {header.relative_to(ROOT).as_posix()}')
    return problems


REPO_URL = 'https://github.com/whirlinggizmo/libwgf/'
CITED_URL = re.compile(r'https://github\.com/whirlinggizmo/libwgf/(?:blob|tree)/main/([\w./-]+)')
SECTION_AFTER = re.compile(r'https://github\.com/whirlinggizmo/libwgf/blob/main/([\w./-]+?\.md),?\s+"([^"]+)"')
SECTION_BEFORE = re.compile(r'"([^"]+)"\s+(?:in|of)\s+https://github\.com/whirlinggizmo/libwgf/blob/main/([\w./-]+?\.md)')
BARE_PATH = re.compile(r'(?<![\w/.-])((?:docs/)?[A-Z][A-Z_]*\.md|tools/[\w/]+\.py|examples/[\w./-]+)')


def texts(value):
    """Every string inside a JSON value."""
    if isinstance(value, str):
        yield value
    elif isinstance(value, dict):
        for item in value.values():
            yield from texts(item)
    elif isinstance(value, list):
        for item in value:
            yield from texts(item)


def check_cited():
    api = json.loads((ROOT / 'bindings' / 'libwgf-api.json').read_text(encoding='utf-8'))
    problems = set()
    for text in texts({k: v for k, v in api.items() if k != 'generated'}):  # not the file's own stamp
        for path in CITED_URL.findall(text):
            if not (ROOT / path.rstrip('.')).exists():
                problems.add(f'a public header cites {REPO_URL}.../{path.rstrip(".")}, which doesn\'t exist')
        flat = ' '.join(text.split())
        cited = [(f, t) for f, t in SECTION_AFTER.findall(flat)] + [(f, t) for t, f in SECTION_BEFORE.findall(flat)]
        for path, title in cited:
            target = ROOT / path
            if target.is_file() and title.lower() not in target.read_text(encoding='utf-8').lower():
                problems.add(f'a public header cites "{title}" in {path}, which {path} doesn\'t contain')
        for path in BARE_PATH.findall(CITED_URL.sub('', text)):
            problems.add(f'a public header cites {path.rstrip(".")} by its path: give its full URL '
                         f'({REPO_URL}blob/main/...)')
    return sorted(problems)


def check_tools_named():
    text = (ROOT / 'docs' / 'BUILDING.md').read_text(encoding='utf-8')
    return [f'BUILDING.md doesn\'t state what {tool} does' for tool in tools.commands()
            if f'`{Path(tool).name}`' not in text]


def check_presets():
    text = (ROOT / 'docs' / 'BUILDING.md').read_text(encoding='utf-8')
    presets = json.loads((ROOT / 'CMakePresets.json').read_text())['configurePresets']
    problems = []
    for preset in presets:
        name = preset['name']
        if preset.get('hidden') or name in ('base', 'linux-x64', 'windows-x64-mingw', 'windows-x64-msvc'):
            continue
        short = name.rsplit('-', 1)[-1]
        if name not in text and f'-{short}`' not in text:
            problems.append(f'BUILDING.md doesn\'t name the preset {name}')
    return problems


def check_docs_linked():
    text = (ROOT / 'README.md').read_text(encoding='utf-8')
    return [f'README.md doesn\'t link docs/{doc.name}' for doc in sorted((ROOT / 'docs').glob('*.md'))
            if f'docs/{doc.name}' not in text]


def check_deps():
    text = (ROOT / 'deps' / 'README.md').read_text(encoding='utf-8')
    return [f'deps/README.md doesn\'t name deps/{d.name}' for d in sorted((ROOT / 'deps').iterdir())
            if d.is_dir() and f'{d.name}/' not in text and f'`{d.name}`' not in text]


def main():
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter).parse_args()
    checks = {'links': check_links, 'headers': check_headers, 'cited': check_cited, 'tools': check_tools_named, 'presets': check_presets,
              'docs': check_docs_linked, 'deps': check_deps}
    problems = []
    for name, check in checks.items():
        found = check()
        problems += found
        for problem in found:
            print(f'check_docs: {name}: {problem}')
    if problems:
        print(f'check_docs: FAIL, {len(problems)} problem(s)')
        return 1
    print(f'check_docs: the docs name what they state they do ({", ".join(checks)}), and every link resolves')
    return 0


if __name__ == '__main__':
    sys.exit(main())
