#!/usr/bin/env python3
"""Check the Haxe binding: generated, covering every call once, and passing its test on
every target this machine has.

    tools/check_binding.py [--only STEP[,STEP...]] [--browser PATH]

The steps, in order (docs/BINDINGS.md):
  generated   tools/gen_binding.py --check: nothing generated is stale
  coverage    every exported call is reached by exactly one member of the typed API, or
              by the runtime when the generator skips it; and each member calls C once
  hxcpp       the test (bindings/haxe/test/Main.hx) built by hxcpp against this
              machine's staged headless variant, and run
  node        the test built for the JS target, run under node on the headless web
              host (wasm32-debug-headless, tools/webhost.py)
  browser     the test on the full web host (wasm32-debug) in its page
              (hosts/web/page.html), in a headless Chromium-based browser
  zenc        the Zen-C binding (bindings/zenc/wgf.zc): its test (bindings/zenc/test/main.zc)
              transpiled by zc, then built against this machine's staged headless variant
              and run, by the C compiler and by tcc when there is one. Each compiler
              checks every call's prototype zc emits against the header's. Linux only for
              now
  daslang     the daslang binding (bindings/daslang/): its test host (test/main.cpp) built
              with the generated module against this machine's staged headless variant and
              the built daslang tree $DASLANG_DIR names, then its test (test/test.das) run;
              and examples/daslang/hello built by the daslang host against the same variant,
              its dev host and its release each run for 30 headless frames.
              Linux only for now; no daslang toolchain in CI, so CI checks only that the
              binding is current (generated)
A step that can't run here (no haxe, no hxcpp, no Emscripten, node, browser, or daslang) says
`check_binding: SKIPPING <step> (<why>)`, and the last line repeats every skip. Exits 0
when every step that ran passed. Standard library only.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import binding as places  # noqa: E402
import browser  # noqa: E402
import examples  # noqa: E402
import headers  # noqa: E402
import variants  # noqa: E402
import webhost  # noqa: E402

ROOT = places.ROOT
BINDING = places.BINDING
STEPS = ('generated', 'coverage', 'hxcpp', 'node', 'browser', 'zenc', 'daslang')
VERDICT = 'binding test: '
TEST = BINDING / 'test'


def report(target, passed, output):
    result, fails = places.verdict(output, VERDICT)
    for line in fails:
        print(line)
    if result is None:
        print('\n'.join(output.strip().splitlines()[-30:]))
    print(f'check_binding: {target}: {result or "no verdict"}')
    return passed


def step_generated():
    done = subprocess.run([sys.executable, str(ROOT / 'tools' / 'gen_binding.py'), '--check'], cwd=ROOT,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(done.stdout.strip())
    return done.returncode == 0


def step_coverage():
    """Every exported call: reached once. Read from the Haxe the generator wrote and the
    runtime's own files, as text: Haxe, never C."""
    api = headers.read(ROOT, None, None)
    exported = {f.name for f in api.functions.values() if f.exported}
    reached = {}
    problems = []
    for path in sorted(places.SOURCE.glob('*.hx')):
        text = path.read_text(encoding='utf-8')
        generated = places.MARK in text
        for member in text.split('inline function ')[1:] if generated else []:
            calls = {piece.split('(')[0] for piece in member.split('Raw.')[1:]}
            if len(calls) > 1:  # none is sugar (isNone); more would be a second path to C
                problems.append(f'{path.name}: the member {member.split("(")[0]} calls C {len(calls)} times')
            for call in calls:
                reached.setdefault(call, []).append(path.name)
        if not generated:  # the runtime: its calls into the host by name
            for name in exported:
                if f'_{name}"' in text or f'::{name}(' in text:
                    reached.setdefault(name, []).append(path.name)
    for name in sorted(exported):
        where = reached.get(name, [])
        if len(where) != 1:
            problems.append(f'{name}: reached {len(where)} time(s) ({", ".join(where) or "never"})')
    for name in sorted(set(reached) - exported):
        problems.append(f'{name}: reached, but not an exported call')
    for problem in problems:
        print(f'check_binding: {problem}')
    if not problems:
        print(f'check_binding: every one of {len(exported)} exported calls reached once')
    return not problems


def step_hxcpp():
    if places.haxe() is None:
        return 'no haxe on PATH'
    if not places.has_hxcpp():
        return f'no hxcpp: {places.hxcpp.ensure()}'
    passed, output = places.run_hxcpp('test', TEST, VERDICT)
    return report(f'hxcpp ({variants.native("debug-headless")})', passed, output)


def step_node():
    if places.haxe() is None:
        return 'no haxe on PATH'
    if shutil.which('node') is None:
        return 'no node on PATH'
    try:
        webhost.emcc()
        passed, output = places.run_node('test', TEST, VERDICT)
    except RuntimeError as e:
        return str(e) if 'Emscripten' in str(e) else report('node', False, str(e))
    return report(f'node ({variants.web(headless=True)})', passed, output)


def step_browser(browser_path_option):
    if places.haxe() is None:
        return 'no haxe on PATH'
    try:
        webhost.emcc()
        browser_path = browser.find_browser(browser_path_option)
    except RuntimeError as e:
        return str(e)
    try:
        passed, output = places.run_browser('test', TEST, VERDICT, browser_path)
    except RuntimeError as e:
        return report('browser', False, str(e))
    return report(f'browser ({variants.web()})', passed, output)


def step_zenc():
    """The Zen-C binding's test, built by each C compiler there is and run."""
    zc = shutil.which('zc')
    if zc is None:
        return 'no zc on PATH'
    if not sys.platform.startswith('linux'):
        return 'Linux only for now'
    compilers = [c for c in (shutil.which('cc') or shutil.which('gcc'), shutil.which('tcc')) if c]
    if not compilers:
        return 'no C compiler on PATH'
    variant = variants.native('debug-headless')
    examples.prepare(variant)
    out = variants.out(variant)
    work = variants.work(variant) / 'zenc_binding'
    work.mkdir(parents=True, exist_ok=True)
    source = work / 'main.c'
    done = subprocess.run([zc, 'transpile', '-I', str(out / 'include'), str(ROOT / 'bindings' / 'zenc' / 'test' / 'main.zc'),
                           '-o', str(source)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if done.returncode != 0:
        return report('zenc (zc)', False, done.stdout)
    # libwgf.a holds C++ (RmlUi, Jolt): its runtime, by path, as tcc doesn't search for it
    cxx = shutil.which('g++') or shutil.which('c++')
    runtime = subprocess.run([cxx, '-print-file-name=libstdc++.so'], capture_output=True, text=True).stdout.strip() \
        if cxx else '-lstdc++'
    passed = True
    for compiler in compilers:
        name = Path(compiler).name
        program = work / f'test_{name}'
        built = subprocess.run([compiler, '-I', str(out / 'include'), str(source), str(out / 'lib' / 'libwgf.a'),
                                runtime, '-lpthread', '-ldl', '-lm', '-o', str(program)],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if built.returncode != 0:
            passed = report(f'zenc ({name}, built)', False, built.stdout) and passed
            continue
        ran = subprocess.run([str(program)], cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                             timeout=120)
        passed = report(f'zenc ({name}, {variant})', ran.returncode == 0 and 'zenc binding test: PASS' in ran.stdout,
                        ran.stdout.replace('zenc binding test: ', VERDICT)) and passed
    return passed


def step_daslang():
    """The daslang binding's test: its host built with the generated module, and run."""
    das = os.environ.get('DASLANG_DIR')
    if not das:
        return 'no DASLANG_DIR naming a built daslang tree'
    das = Path(das)
    libs = [das / 'lib' / 'liblibDaScriptDyn.so', das / 'lib' / 'liblibDaScriptDyn_runtime.so']
    if not all(lib.exists() for lib in libs):
        return f'no built daslang in {das} (lib/liblibDaScriptDyn.so)'
    if not sys.platform.startswith('linux'):
        return 'Linux only for now'
    cxx = shutil.which('g++') or shutil.which('c++')
    if cxx is None:
        return 'no C++ compiler on PATH'
    variant = variants.native('debug-headless')
    examples.prepare(variant)
    out = variants.out(variant)
    work = variants.work(variant) / 'daslang_binding'
    work.mkdir(parents=True, exist_ok=True)
    folder = ROOT / 'bindings' / 'daslang'
    program = work / 'test'
    # the defines and flags daslang's own tree builds its DLL hosts with
    built = subprocess.run(
        [cxx, '-std=gnu++17', '-O1', '-fno-rtti', '-fno-strict-aliasing', '-fwrapv', '-Wno-invalid-offsetof',
         '-Wno-ignored-attributes', '-DDAS_ENABLE_DLL=1', '-DDAS_MOD_EXPORTS', '-DDAS_ENABLE_DYN_INCLUDES=1',
         '-DDAS_FUSION=2', '-DDAS_NO_ASSERTIONS', '-DSIZE_OF_VOID_P=8',
         '-I', str(folder), '-I', str(das / 'include'), '-I', str(das / 'build' / 'include'),
         '-I', str(das / '3rdparty' / 'fmt' / 'include'), '-I', str(out / 'include'),
         str(folder / 'test' / 'main.cpp'), str(folder / 'module_wgf.cpp'), str(out / 'lib' / 'libwgf.a'),
         *map(str, libs), f'-Wl,-rpath,{das / "lib"}', '-lpthread', '-ldl', '-lm', '-o', str(program)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if built.returncode != 0:
        return report('daslang (built)', False, built.stdout)
    ran = subprocess.run([str(program), str(das), str(folder / 'test' / 'test.das')], cwd=work,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
    passed = report(f'daslang ({variant})', ran.returncode == 0 and 'daslang binding test: PASS' in ran.stdout,
                    ran.stdout.replace('daslang binding test: ', VERDICT))
    return step_daslang_example(das, out, work) and passed


def step_daslang_example(das, out, work):
    """examples/daslang/hello built by the daslang host (bindings/daslang/host/wgf_daslang.cmake)
    against the headless variant, and its dev host and release each run for a few frames."""
    example = ROOT / 'examples' / 'daslang' / 'hello'
    build = work / 'hello'
    cmake = shutil.which('cmake')
    if cmake is None:
        print('check_binding: SKIPPING the daslang example (no cmake on PATH)')
        return True
    for args in ([cmake, '-S', str(example), '-B', str(build), f'-DDASLANG_DIR={das}', f'-DWGF_OUT={out}',
                  '-DWGF_HEADLESS=ON'] + (['-G', 'Ninja'] if shutil.which('ninja') else []),
                 [cmake, '--build', str(build)]):
        done = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if done.returncode != 0:
            return report('daslang example (built)', False, done.stdout)
    env = dict(os.environ, LIBWGF_HEADLESS_FRAMES='30')
    passed = True
    for name, want in (('hello', 'functions AOT'), ('hello_release', None)):
        ran = subprocess.run([str(build / name)], cwd=work, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, timeout=120)
        ok = ran.returncode == 0 and 'exception' not in ran.stdout and (want is None or want in ran.stdout)
        print(f'check_binding: daslang example {name}: {"PASS" if ok else "FAIL"}')
        if not ok:
            print('\n'.join(ran.stdout.strip().splitlines()[-30:]))
        passed = ok and passed
    return passed


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--only', help='comma-separated steps: ' + ', '.join(STEPS))
    ap.add_argument('--browser', help='the Chromium-based browser to use')
    args = ap.parse_args()
    chosen = args.only.split(',') if args.only else list(STEPS)
    for step in chosen:
        if step not in STEPS:
            print(f'check_binding: no step "{step}" ({", ".join(STEPS)})', file=sys.stderr)
            return 2
    skipped, failed = [], []
    for step in chosen:
        print(f'== {step}', flush=True)
        if step == 'generated':
            outcome = step_generated()
        elif step == 'coverage':
            outcome = step_coverage()
        elif step == 'hxcpp':
            outcome = step_hxcpp()
        elif step == 'node':
            outcome = step_node()
        elif step == 'zenc':
            outcome = step_zenc()
        elif step == 'daslang':
            outcome = step_daslang()
        else:
            outcome = step_browser(args.browser)
        if isinstance(outcome, str):
            print(f'check_binding: SKIPPING {step} ({outcome})', flush=True)
            skipped.append(f'{step} ({outcome})')
        elif not outcome:
            failed.append(step)
    note = f'; skipped: {", ".join(skipped)}' if skipped else ''
    if failed:
        print(f'check_binding: FAIL ({", ".join(failed)}){note}')
        return 1
    print(f'check_binding: PASS{note}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
