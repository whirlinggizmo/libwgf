"""The pinned sokol-shdc, for the tools that require it: tools/setup_shdc.py fetches it,
tools/stage_variant.py copies it from the cache beside wgf-pack-shader, tools/gen_shaders.py
generates gfx's shaders with it.

    import shdc
    shdc.fetch()                # this machine's, downloaded into the cache where it isn't: a path, or None
    shdc.cached('windows-x64')  # another system's, only where the cache has it: a path, or None

It is downloaded from floooh/sokol-tools-bin at the commit deps/sokol/VERSION records, or from
the mirror (whirlinggizmo/sokol-tools-bin, a fork that preserves the pin's tag) when floooh's can't
provide it; checked against its SHA-256 below, wherever it came from; and stored in the per-user
cache (tools/usercache.py: ~/.cache/libwgf/sokol-shdc/<commit>/<system>/), a system named as
bin/<os>-<cpu>/ names it. A cached copy that doesn't match is downloaded again. To move to a
newer commit, change the pin in deps/sokol/VERSION, HASHES_PIN, and the hashes together, and
tag the new pin in the mirror (pin-<first 12 characters>). As libwgt's. Standard library only.
"""
import hashlib
import os
import platform
import stat
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
from usercache import cache_dir  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ('floooh/sokol-tools-bin', 'whirlinggizmo/sokol-tools-bin')  # tried in order
HASHES_PIN = 'b893e838089db3d36ae1090655ccf0b25d788c87'  # the sokol-tools-bin commit the hashes are for
BINARIES = {  # a system, as bin/<os>-<cpu>/ names it: (path in the repository, SHA-256)
    'linux-x64': ('linux/sokol-shdc', 'f1a5b91e55696d4e4f615b5d1cf524ac2636fc9a052dac6d568d448e2af86b39'),
    'linux-arm64': ('linux_arm64/sokol-shdc', 'df5241ba3140afc30e816e0bff1309eaa25b6e3e022166d3297d056770f6f686'),
    'macos-x64': ('osx/sokol-shdc', 'b27a6cf91b95774829e72896bd824307efd1ad7c7ea92fd1a347f30c0f176d2e'),
    'macos-arm64': ('osx_arm64/sokol-shdc', 'fb4491a0386db41944544075061e35f5dfdd960155f10ebd0a84059803ddb770'),
    'windows-x64': ('win32/sokol-shdc.exe', '5faecfe8dd5efcc6e8453d2ae631aeb389e37fb0c4dcb70e5dc9178b8e20f5d9'),
}
# this machine, as BINARIES names it
HOST = {('Linux', 'x86_64'): 'linux-x64', ('Linux', 'aarch64'): 'linux-arm64', ('Darwin', 'x86_64'): 'macos-x64',
        ('Darwin', 'arm64'): 'macos-arm64', ('Windows', 'AMD64'): 'windows-x64'}.get((platform.system(), platform.machine()))


def say(text):
    print(f'shdc: {text}', file=sys.stderr, flush=True)


def pinned_commit():
    """The sokol-tools-bin commit deps/sokol/VERSION pins: its `sokol-tools-bin <commit>` line."""
    version = ROOT / 'deps' / 'sokol' / 'VERSION'
    if not version.exists():
        return HASHES_PIN
    for line in version.read_text().splitlines():
        words = line.split()
        if len(words) == 2 and words[0] == 'sokol-tools-bin':
            return words[1]
    return None


def download(path, sha256, commit):
    """The tool's bytes from the first source that provides the pinned one; None if the sources don't."""
    failures = []
    for source in SOURCES:
        url = f'https://github.com/{source}/raw/{commit}/bin/{path}'
        say(f'downloading {url}')
        try:
            with urllib.request.urlopen(url, timeout=120) as response:
                data = response.read()
        except OSError as error:  # unreachable, or gone: the next source
            failures.append(f'{url}: {error}')
            continue
        digest = hashlib.sha256(data).hexdigest()
        if digest != sha256:  # never used, wherever it came from
            failures.append(f'{url}: SHA-256 {digest}, not the pinned {sha256}')
            continue
        return data
    say('the sources didn\'t provide the pinned sokol-shdc:\n  ' + '\n  '.join(failures))
    return None


def cached(system=None):
    """The pinned sokol-shdc for a system (this machine's by default) where it is in the cache
    and matches its SHA-256, without fetching it; None where it isn't."""
    system = system or HOST
    if system not in BINARIES or pinned_commit() != HASHES_PIN:
        return None
    path, sha256 = BINARIES[system]
    tool = cache_dir('sokol-shdc', HASHES_PIN[:12], system) / Path(path).name
    if tool.exists() and hashlib.sha256(tool.read_bytes()).hexdigest() == sha256:
        return tool
    return None


def fetch(system=None):
    """The pinned sokol-shdc for a system (this machine's by default), downloaded into the cache
    where it isn't there; None, reported why, where it can't be had."""
    system = system or HOST
    if system not in BINARIES:
        say(f'no sokol-shdc for {system or platform.system() + " " + platform.machine()}')
        return None
    commit = pinned_commit()
    if commit != HASHES_PIN:
        say(f'deps/sokol/VERSION pins sokol-tools-bin {commit}, but the hashes here are for {HASHES_PIN}; '
            'change them together')
        return None
    tool = cached(system)
    if tool:
        return tool
    path, sha256 = BINARIES[system]
    tool = cache_dir('sokol-shdc', commit[:12], system) / Path(path).name
    data = download(path, sha256, commit)  # a cached copy that doesn't match is replaced
    if data is None:
        return None
    partial = tool.with_name(tool.name + '.part')
    partial.write_bytes(data)
    if os.name != 'nt':
        partial.chmod(partial.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    partial.replace(tool)
    return tool


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: there isn\'t anything to run.').parse_args()
    raise SystemExit('shdc.py: a module the other tools import: there isn\'t anything to run')
