#!/usr/bin/env python3
"""Check the tools: named for what they do, never importing a command, and answering
--help with their usage and not doing anything else.

    tools/check_tools.py

A tool is every .py in the tool folders (FOLDERS: tools/, tools/bench/, and each
binding's tools/; tools.py lists them). A module is one the others import (MODULES);
every other is a command. Checks, as wgrender's check_rules.py does with its own:

  names     a command is <verb>_<noun>, its verb from VERBS: what it does, and to what;
            a module is one word. A MODULES entry without a file fails, so the list
            can't go stale
  imports   a file doesn't import a command, read with Python's own parser (ast): what tools
            share goes in a module
  --help    each tool, run with --help, exits 0 with a usage line within SECONDS and
            doesn't leave anything in the per-user cache (tools/usercache.py), which it points
            at an empty folder of the tool's own; run with an argument it doesn't
            accept, it exits non-zero. A tool that accepts --help as a name or a ref, or
            runs anyway, shows here before it downloads or changes something
  C tools   the tools libwgf ships in bin/<os>-<cpu>/ (C_TOOLS: wgf-pack-shader, wgf-echo), from this
            machine's debug-headless build: --help exits 0 with a usage line, --version exits 0 with
            "<tool> <version>", and an argument it doesn't accept exits non-zero, each within SECONDS.
            Without that build they are skipped, said so

The tools run in parallel. ctest runs this. Standard library only.
"""
import argparse
import ast
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import tools  # noqa: E402
import variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SECONDS = 30
# What a command's name may start with: what it does. Then what it does it to. (wgrender's, and stage)
VERBS = ('build', 'check', 'compare', 'compress', 'create', 'drive', 'fetch', 'finish', 'gen', 'import', 'list', 'measure',
         'pack', 'run', 'serve', 'setup', 'show', 'stage', 'trim', 'update', 'verify', 'watch')
FOLDERS, MODULES, tool_files = tools.FOLDERS, tools.MODULES, tools.tool_files
# The C tools libwgf ships (CONVENTIONS.md, "Tooling"): each one's name, and its folder in a build.
C_TOOLS = {'wgf-pack-shader': 'libwgf/gfx', 'wgf-echo': 'libwgf/net'}


def check_names(files):
    problems = [f'{m}: listed in MODULES, but the file doesn\'t exist' for m in sorted(MODULES - set(files))]
    for tool in files:
        stem = Path(tool).stem
        if tool in MODULES:
            if '_' in stem:
                problems.append(f'{tool}: a module is one word')
            continue
        verb, sep, noun = stem.partition('_')
        if verb not in VERBS or not sep or not noun:
            problems.append(f'{tool}: a command is <verb>_<noun> ({", ".join(VERBS)}): what it does, and to what')
    return problems


def check_imports(files):
    commands = {Path(t).stem: t for t in files if t not in MODULES}
    problems = set()
    for tool in files:
        for node in ast.walk(ast.parse((ROOT / tool).read_text(encoding='utf-8'), tool)):
            if isinstance(node, ast.Import):
                names = [alias.name for alias in node.names]
            elif isinstance(node, ast.ImportFrom):
                names = [node.module or '']
            else:
                continue
            problems |= {f'{tool} imports {commands[n]}: move what it shares into a module'
                         for n in names if n in commands and commands[n] != tool}
    return sorted(problems)


def check_answers(tool):
    """--help: exit 0, a usage line, in time, nothing cached; an unknown argument: refused."""
    problems = []
    with tempfile.TemporaryDirectory(prefix='libwgf-check_tools-') as cache:
        env = dict(os.environ, LIBWGF_CACHE_DIR=cache)

        def run(arg):
            return subprocess.run([sys.executable, str(ROOT / tool), arg], cwd=ROOT, env=env, text=True,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=SECONDS,
                                  stdin=subprocess.DEVNULL)
        try:
            done = run('--help')
            if done.returncode != 0:
                problems.append(f'{tool}: --help exited {done.returncode}')
            elif not done.stdout.lstrip().startswith('usage:'):
                problems.append(f'{tool}: --help didn\'t print a usage line: {done.stdout.strip()[:80]!r}')
            if run('--no-such-argument').returncode == 0:
                problems.append(f'{tool}: an argument it does not declare is accepted')
        except subprocess.TimeoutExpired as expired:
            problems.append(f'{tool}: still running after {SECONDS} s with {expired.cmd[-1]}')
        left = sorted(p.name for p in Path(cache).iterdir())
        if left:
            problems.append(f'{tool}: left {", ".join(left)} in the cache')
    return problems


def check_c_tool(name, program):
    """A C tool's --help, --version, and an argument it doesn't accept."""
    def run(arg):
        return subprocess.run([str(program), arg], cwd=ROOT, text=True, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=SECONDS, stdin=subprocess.DEVNULL)
    problems = []
    try:
        done = run('--help')
        if done.returncode != 0:
            problems.append(f'{name}: --help exited {done.returncode}')
        elif not done.stdout.lstrip().startswith('usage:'):
            problems.append(f'{name}: --help didn\'t print a usage line: {done.stdout.strip()[:80]!r}')
        done = run('--version')
        if done.returncode != 0 or not done.stdout.startswith(f'{name} '):
            problems.append(f'{name}: --version didn\'t print "{name} <version>" (exit {done.returncode})')
        if run('--no-such-argument').returncode == 0:
            problems.append(f'{name}: an argument it does not accept is accepted')
    except subprocess.TimeoutExpired as expired:
        problems.append(f'{name}: still running after {SECONDS} s with {expired.cmd[-1]}')
    return problems


def c_tools():
    """The C tools built in this machine's debug-headless build: (name, program); [] where it isn't built."""
    build = variants.work(variants.native('debug-headless'))
    found = []
    for name, folder in C_TOOLS.items():
        program = build / folder / (name + ('.exe' if os.name == 'nt' else ''))
        if program.exists():
            found.append((name, program))
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.parse_args()
    files = tool_files()
    failures = check_names(files) + check_imports(files)
    with ThreadPoolExecutor(8) as pool:
        failures += [p for problems in pool.map(check_answers, files) for p in problems]
    built = c_tools()
    for name, program in built:
        failures += check_c_tool(name, program)
    if len(built) < len(C_TOOLS):
        missing = sorted(set(C_TOOLS) - {name for name, _ in built})
        print(f'check_tools: SKIPPING the C tools not built here (debug-headless): {", ".join(missing)}')
    for failure in failures:
        print(f'check_tools: {failure}')
    if failures:
        print(f'check_tools: FAIL, {len(failures)} problems in {len(files)} tools')
        return 1
    commands = len(files) - len(MODULES)
    print(f'check_tools: {commands} commands named <verb>_<noun> and {len(MODULES)} modules one word; they don\'t '
          'import a command, each answers --help, doesn\'t do anything else, and refuses an argument it does not '
          f'declare; {len(built)} C tools answer --help and --version, and refuse an argument they don\'t accept')
    return 0


if __name__ == '__main__':
    sys.exit(main())
