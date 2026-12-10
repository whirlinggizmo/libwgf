#!/usr/bin/env python3
"""Measure what a call from JS into libwgf's wasm host costs, in a headless browser on
the release host.

    tools/bench/measure_calls.py [--runs N] [--browser PATH]

Builds tools/bench/calls/main.js beside the full release host, loads it, and reads its
lines: for each shape, the median of its runs of 200,000 calls, in ns per call, through
the JS binding (bindings/js/wgf.js). The typed layer (wgf-typed.js) adds a method's frame,
and a map lookup for a returned handle (bindings/js/README.md, "What a call costs").
  set        wgf_actor_set_position: a handle and three floats in, a bool out
  get        wgf_actor_get_position: a vec3 out, into a retained vector
  transform  wgf_actor_set_transform: nine floats
  string     wgf_actor_set_name: a string in (copied, no search), a bool out
  string-80  the same with a chat line of 80 characters: what one costs to cross
  chat       a whole UI frame, ns per frame: a scroll area of 200 such lines, given
             again (wgf_ui_label each), laid out, and drawn. 200 times string-80 is
             its lines' crossing; the rest is the UI's own work
  chat-view  the same lines in a text buffer, shown by a text view (wgf_ui_text_view):
             its handle crossing, its lines broken once, only those in view laid out
Each page load is one run; with --runs, each shape's median over the loads, and every
load's number after it. Timing, so not a check: CI doesn't run it. Standard library only.
"""
import argparse
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # an embedded Python (Windows) doesn't add it
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'wgf'))
import browser  # noqa: E402
import game as games  # noqa: E402  (the wgf tool's: a page run until a line)
import variants  # noqa: E402
import webhost  # noqa: E402

APPLICATION = Path(__file__).resolve().parent / 'calls'
MARK = 'calls: '
VERDICT = 'calls done: '
SHAPES = ('set', 'get', 'transform', 'string', 'string-80', 'chat', 'chat-view')


def numbers(output):
    """shape -> ns per call, from a run's lines."""
    found = {}
    for line in output.splitlines():
        if MARK not in line:
            continue
        words = line.split(MARK, 1)[1].split()
        if len(words) == 2 and words[0] in SHAPES:
            found[words[0]] = float(words[1])
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--runs', type=int, default=3, help='page loads (default 3)')
    ap.add_argument('--browser', help='a Chromium-based browser (default: found)')
    args = ap.parse_args()
    try:
        webhost.emcc()
    except RuntimeError as e:
        print(f'measure_calls: {e}')
        return 1
    try:
        found = browser.find_browser(args.browser)
    except RuntimeError as e:
        print(f'measure_calls: {e}')
        return 1
    site = Path(variants.work(variants.web(debug=False))) / 'calls-js' / 'site'
    webhost.build_js_example(APPLICATION, variants.web(debug=False), site)
    runs = []
    for _ in range(max(args.runs, 1)):
        lines = games.run_page(site, 'index.html', None, until=(VERDICT,), browser_path=found, echo=False,
                               timeout=300)
        if not any(VERDICT + 'PASS' in line for line in lines):
            print('\n'.join(lines[-10:]))
            print('measure_calls: FAIL')
            return 1
        runs.append(numbers('\n'.join(lines)))
    print(f'measure_calls: ns per call, the median of {args.runs} page load(s) (each load\'s after it)')
    for shape in SHAPES:
        values = [run[shape] for run in runs if shape in run]
        cell = f'{statistics.median(values):9.2f}' if values else f'{"-":>9}'
        print(f'  {shape:<12} {cell}   ({", ".join(f"{n:.2f}" for n in values)})')
    return 0


if __name__ == '__main__':
    sys.exit(main())
