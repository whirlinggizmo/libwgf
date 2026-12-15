#!/usr/bin/env python3
"""Watch an application's run: values over frames, from what an autopilot's dumps logged, for a
binding's run as `wgf watch` is for a JS game's. Staged in the SDK's tools/ with tools/dumps.py.

    tools/watch_run.py autopilot [--base FILE] [--from F] [--frames N] [--every K]
    tools/watch_run.py inspect OUTPUT SELECTOR [--frame N] [--limit N]
    tools/watch_run.py summary OUTPUT SELECTOR KEY... [--until COND] [--rows N]

A binding's run is in three steps, its own runner in the second:
  1. `autopilot` prints an autopilot that flies --base (if given; its own end, dumps, and
     screenshots left out) and dumps after each frame from F, N of them, every K, then ends.
  2. The binding runs its application with that autopilot (natively the file LIBWGF_AUTOPILOT
     names; on the web the module's wgfAutopilot), and saves what it logged as OUTPUT ("-" for
     standard input). For JavaScript expressions (js:<expression> keys), a JS runner evaluates
     them each time a line contains "wgf_autopilot: DUMP probes BEGIN at frame " and logs
     "wgf_autopilot: DUMP js| <the expression as a JSON string> <its value as JSON>" after it
     (libwgf's own: tools/wgf/node_host.mjs, given them as WGF_WATCH_JS).
  3. `inspect` shows the actors SELECTOR matches at a frame dumped; `summary` sums up KEY's values
     over the frames dumped (first, last, min, max, mean, when they changed), with a table of
     frames, and --until the first frame a condition holds.

Selectors and keys are tools/dumps.py's: an actor's path, a pattern, @<behavior>, or *; a
component's field (transform.position.x), count, up, tilt, speed, probe.<name>, js:<expression>.
Exits 0 when it read what it states; 1 when nothing matched or a condition never held; 2 for an
argument it doesn't accept. Standard library only.
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
import dumps  # noqa: E402


def read_output(path):
    return sys.stdin.read() if path == '-' else Path(path).read_text(encoding='utf-8', errors='replace')


def cmd_autopilot(args):
    if args.every < 1 or args.frames < 1:
        sys.exit('watch_run: --frames and --every are at least 1')
    base = Path(args.base).read_text(encoding='utf-8') if args.base else None
    sys.stdout.write(dumps.autopilot(base, list(range(args.start, args.start + args.frames, args.every))))
    return 0


def worlds_of(path):
    found = dumps.worlds(read_output(path))
    if not found:
        sys.exit(f'watch_run: {path}: no dump in it (the run wasn\'t flown by `watch_run.py autopilot`\'s file, '
                 'or ended before its first dump frame)')
    return found


def cmd_inspect(args):
    found = worlds_of(args.output)
    frame = args.frame if args.frame is not None else min(found)
    if frame not in found:
        sys.exit(f'watch_run: frame {frame} wasn\'t dumped (dumped: {min(found)} to {max(found)})')
    lines, code = dumps.inspect_report(found, args.selector, frame, args.limit)
    print('\n'.join(lines))
    return code


def cmd_summary(args):
    if args.until:
        try:
            dumps.condition(args.until)
        except ValueError as error:
            sys.exit(f'watch_run: {error}')
    found = worlds_of(args.output)
    frames = sorted(found)
    every = frames[1] - frames[0] if len(frames) > 1 else 1
    lines, code, _ = dumps.watch_report(found, args.selector, args.keys, args.rows, args.until, every)
    print('\n'.join(lines))
    return code


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='command', required=True, metavar='COMMAND')
    p = sub.add_parser('autopilot', help='an autopilot that dumps at each frame watched, printed')
    p.add_argument('--base', help='an autopilot file to fly meanwhile')
    p.add_argument('--from', dest='start', type=int, default=0, help='the first frame (default 0)')
    p.add_argument('--frames', type=int, default=120, help='how many frames from it (default 120)')
    p.add_argument('--every', type=int, default=1, help='one frame of every N dumped (default 1)')
    p.set_defaults(run=cmd_autopilot)
    p = sub.add_parser('inspect', help='the actors a selector matches at a frame dumped')
    p.add_argument('output', help='what the run logged, or - for standard input')
    p.add_argument('selector', help='an actor\'s path, a pattern, @<behavior>, or *')
    p.add_argument('--frame', type=int, help='the frame (default the first dumped)')
    p.add_argument('--limit', type=int, default=20, help='the most actors shown (default 20)')
    p.set_defaults(run=cmd_inspect)
    p = sub.add_parser('summary', help='values over the frames dumped, summed up')
    p.add_argument('output', help='what the run logged, or - for standard input')
    p.add_argument('selector', help='an actor\'s path, a pattern, @<behavior>, or *')
    p.add_argument('keys', nargs='+', help='<component>.<field>[.x|.y|.z|.w|.<n>], count, up[.x|.y|.z], tilt, '
                   'speed, probe.<name>, or js:<expression>')
    p.add_argument('--until', help='"<key> <op> <value>": the first frame it holds, and that actor\'s values')
    p.add_argument('--rows', type=int, default=10, help='frames shown as a table (default 10; 0 for none)')
    p.set_defaults(run=cmd_summary)
    args = ap.parse_args()
    return args.run(args)


if __name__ == '__main__':
    sys.exit(main())
