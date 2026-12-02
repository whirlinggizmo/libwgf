#!/usr/bin/env python3
"""Measure what a 2D mover and a crate cost in time: the arcade body against physics2d's
character on one level, and the 3D arcade body on the same level as cubes; and a pile of
crates on physics2d.

    tools/bench/measure_physics2d.py [--runs N] [--references] [--write] [--application PATH] [row ...]

The application (tools/bench/physics2d/main.c, whose header states what each row and number
is) is built against linux-x64-release-headless, staged, and run once a row (default: every
row it lists), flown by an autopilot so each frame is one tick and none waits for a display.
Each row's nanoseconds (a mover or a crate, a tick) are the median of --runs (default 3); its
other numbers are the first run's, the same every run. Every run is pinned to one core, so a
CPU of fast and slow cores doesn't mix them.

--references also builds the pile rows on helix-box2d alone, from the helix checkout beside this
one (../helix, read-only: libs/box2d and libs/math on the class path), natively with Haxe and
hxcpp under build/bench/physics2d/helix (tools/bench/physics2d/helix/Main.hx), and runs them the
same way; without it, the baseline's are retained.

--write records the rows, the machine, and the commit in docs/benchmarks.json ("physics2d")
and renders docs/benchmarks.md again (tools/measure_sizes.py --render). A measurement, not a
check: nothing fails a row. Standard library only.
"""
import argparse
import json
import os
import statistics
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # an embedded Python (Windows) doesn't add it
sys.path.insert(0, str(Path(__file__).resolve().parent))
import examples  # noqa: E402
from machine import commit, cpu_name  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
BASELINE = ROOT / 'docs' / 'benchmarks.json'
VARIANT = 'linux-x64-release-headless'
SOURCE = ROOT / 'tools' / 'bench' / 'physics2d'
WORK = ROOT / 'build' / 'bench' / 'physics2d'
SECONDS = 300
HELIX = ROOT.parent / 'helix'


def build():
    examples.prepare(VARIANT)
    return examples.build_at(VARIANT, 'bench_physics2d', SOURCE, into=WORK)


def run(application, row):
    """One row's numbers, as the application printed them: {"ns": .., "ms": .., ...}."""
    WORK.mkdir(parents=True, exist_ok=True)
    autopilot = WORK / 'bench.autopilot'
    autopilot.write_text('wgf-autopilot 1\nat 1000000 end\n')
    env = dict(os.environ, LIBWGF_AUTOPILOT=str(autopilot))
    done = subprocess.run([str(application), row], capture_output=True, text=True, env=env, timeout=SECONDS)
    if done.returncode != 0:
        raise RuntimeError(f'{row}: exit {done.returncode}\n' + (done.stdout + done.stderr)[-2000:])
    for line in done.stdout.splitlines():
        if line.startswith(f'bench_physics2d: {row} '):
            return {k: float(v) for k, v in (pair.split('=', 1) for pair in line.split()[2:])}
    raise RuntimeError(f'{row}: no result in its output\n' + done.stdout[-2000:])


def helix_build():
    """helix-box2d's pile, built natively: its path."""
    out = WORK / 'helix'
    box2d, math = HELIX / 'libs' / 'box2d', HELIX / 'libs' / 'math'
    if not box2d.is_dir():
        raise RuntimeError(f'--references: no helix-box2d at {box2d}')
    done = subprocess.run(['haxe', '-cp', str(SOURCE / 'helix'), '-cp', str(box2d / 'src'), '-cp', str(math / 'src'),
                           '-D', f'HELIX_BOX2D={box2d}', '-D', 'HXCPP_M64', '-main', 'Main', '-dce', 'full',
                           '-cpp', str(out)], capture_output=True, text=True)
    if done.returncode != 0:
        raise RuntimeError('--references: building helix-box2d\'s pile failed\n' + (done.stdout + done.stderr)[-2000:])
    return out / 'Main'


def helix_run(application, row):
    """One pile row on helix-box2d: its numbers, as it printed them."""
    count = row.rsplit('-', 1)[1]
    done = subprocess.run([str(application), count], capture_output=True, text=True, timeout=SECONDS)
    if done.returncode != 0:
        raise RuntimeError(f'helix-box2d {row}: exit {done.returncode}\n' + (done.stdout + done.stderr)[-2000:])
    for line in done.stdout.splitlines():
        if line.startswith(f'bench_physics2d: {row} '):
            return {k: float(v) for k, v in (pair.split('=', 1) for pair in line.split()[2:])}
    raise RuntimeError(f'helix-box2d {row}: no result in its output\n' + done.stdout[-2000:])


def median_of(each):
    return dict(each[0], ns=round(statistics.median(r['ns'] for r in each), 2),
                ms=round(statistics.median(r['ms'] for r in each), 4))


def report(name, row):
    extra = ' '.join(f'{k}={int(v)}' for k, v in sorted(row.items()) if k not in ('ns', 'ms', 'count'))
    print(f'{name:<36} {row["ns"]:>10.2f} ns {row["ms"]:>9.4f} ms a tick  {extra}', flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('rows', nargs='*', help='rows to run (default: every row the application lists)')
    ap.add_argument('--runs', type=int, default=3, help='runs of each row, the median taken (default 3)')
    ap.add_argument('--references', action='store_true', help="also run the pile rows on helix-box2d (../helix)")
    ap.add_argument('--write', action='store_true', help='record the rows in docs/benchmarks.json and .md')
    ap.add_argument('--application', type=Path, help='run this build of the application instead of building it')
    args = ap.parse_args()
    if not sys.platform.startswith('linux'):
        print('measure_physics2d: SKIPPING (Linux alone, as measure_actors)')
        return 0
    os.sched_setaffinity(0, {min(os.sched_getaffinity(0))})  # one core, the runs' too
    try:
        application = args.application.resolve() if args.application else build()
        listed = subprocess.run([str(application), '--list'], capture_output=True, text=True, check=True).stdout.split()
        rows = args.rows or listed
        unknown = set(rows) - set(listed)
        if unknown:
            print(f'measure_physics2d: no row {", ".join(sorted(unknown))} (the application has {", ".join(listed)})',
                  file=sys.stderr)
            return 2
        measured = {}
        for row in rows:
            measured[row] = median_of([run(application, row) for _ in range(args.runs)])
            report(row, measured[row])
        helix = None
        if args.references:
            helix_application = helix_build()
            helix = {}
            for row in (r for r in rows if r.startswith('pile-')):
                helix[row] = median_of([helix_run(helix_application, row) for _ in range(args.runs)])
                report(f'helix-box2d {row}', helix[row])
    except (RuntimeError, subprocess.CalledProcessError, subprocess.TimeoutExpired) as e:
        print(f'measure_physics2d: {e}', file=sys.stderr)
        return 1
    if args.write:
        baseline = json.loads(BASELINE.read_text()) if BASELINE.exists() else {}
        kept = dict(baseline.get('physics2d', {}).get('rows', {})) if args.rows else {}
        kept.update(measured)
        references = baseline.get('physics2d', {}).get('references', {})
        if helix is not None:
            references = {'helix-box2d': {'commit': commit(HELIX), 'rows': helix}}
        baseline['physics2d'] = {'commit': commit(), 'cpu': cpu_name(), 'variant': VARIANT, 'runs': args.runs,
                                 'rows': kept, 'references': references}
        BASELINE.write_text(json.dumps(baseline, indent=1, sort_keys=True) + '\n')
        subprocess.run([sys.executable, str(ROOT / 'tools' / 'measure_sizes.py'), '--render'], check=True)
        print(f'measure_physics2d: wrote {BASELINE.relative_to(ROOT)}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
