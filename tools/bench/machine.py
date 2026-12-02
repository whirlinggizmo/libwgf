"""What a benchmark records beside its numbers: the machine's CPU and libwgf's commit, for
tools/bench/measure_actors.py, measure_frames.py, and measure_physics2d.py. Standard library only."""
import platform
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def cpu_name():
    """The CPU's model name, as /proc/cpuinfo names it, or what Python reports elsewhere."""
    try:
        for line in Path('/proc/cpuinfo').read_text().splitlines():
            if line.startswith('model name'):
                return line.split(':', 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or platform.machine()


def commit(repo=ROOT):
    """A checkout's last commit: its short hash and date."""
    done = subprocess.run(['git', '-C', str(repo), 'log', '-1', '--format=%h %cs'], capture_output=True, text=True)
    return done.stdout.strip()


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('machine.py: a module the other tools import: there isn\'t anything to run')
