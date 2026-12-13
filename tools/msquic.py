"""The pinned MsQuic, which a native WebTransport session loads (wgf_net_quic.c), for the tools that
require it: tools/setup_msquic.py fetches it, tools/stage_variant.py copies an android-arm64
variant's from the cache into its staged folder, which cmake/wgf_apk.cmake packs into an APK, and
tools/run_adb.py pushes it beside a test on the device.

    import msquic
    msquic.fetch('android-arm64')   # downloaded into the cache where it isn't: a path, or None
    msquic.cached('android-arm64')  # only where the cache has it: a path, or None

It is downloaded from whirlinggizmo/msquic-bin at the commit below, as sokol-shdc is from
sokol-tools-bin (tools/shdc.py). That repository's Build workflow makes every file there: Android's
and Linux's built from Whirling Gizmo's fork of MsQuic (whirlinggizmo/msquic, Microsoft's tags
unchanged) with quictls linked in, Windows's Microsoft's own from its NuGet packages (Schannel's,
which an application ships, and OpenSSL's, for wgf-echo, the test server); its README
states how. Each is checked against its SHA-256 below and stored in the per-user cache
(tools/usercache.py: ~/.cache/libwgf/msquic/<commit>/<system>/), a system named as bin/<os>-<cpu>/
names it. A cached copy that doesn't match is downloaded again. Android's is built for API 29, not
libwgf's 26: MsQuic calls glob(), which Android has from API 28, and 29 is MsQuic's own CI's; on an
older device it doesn't load, and a session is CLOSED with why. To move to a newer MsQuic, or a
rebuild: run msquic-bin's Build workflow with the tag, then change COMMIT and the hashes together
(its bin/SHA256SUMS lists them). Standard library only.
"""
import hashlib
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # an embedded Python (Windows) doesn't add it
from usercache import cache_dir  # noqa: E402

REPOSITORY = 'whirlinggizmo/msquic-bin'
COMMIT = 'e130d0285629021faafbd015e9ecf17e2c86f68e'  # MsQuic v2.6.5
BINARIES = {  # a system, as bin/<os>-<cpu>/ names it: (path in the repository, SHA-256)
    'android-arm64': ('bin/android-arm64/libmsquic.so',
                      'e99b23ebe0dfd5cb216bf36549469f70828f1d11980287433036ce46b6060ce9'),
    'linux-x64': ('bin/linux-x64/libmsquic.so', '401cd89e991ba58aced754f55aefd3cabb18b5be67b2a4a381d5ab9a6c4dc429'),
    'windows-x64': ('bin/windows-x64/msquic.dll', '62ec00e47a20b6140eafcf5eac0baf2ad87e5e6d65e5b08e48f47b96f9dc0deb'),
    # OpenSSL's, which reads a PEM certificate, for wgf-echo, a server; an application ships Schannel's
    'windows-x64-openssl': ('bin/windows-x64-openssl/msquic.dll',
                            '7aac9f083547518625a0838a0f6d5d8a5719696d8d0b000b127490eeaece2cc9'),
}


def say(text):
    print(f'msquic: {text}', file=sys.stderr, flush=True)


def place(system):
    """Where the cache keeps a system's."""
    return cache_dir('msquic', COMMIT[:12], system) / Path(BINARIES[system][0]).name


def cached(system):
    """The pinned MsQuic for a system where it is in the cache and matches its SHA-256, without
    fetching it; None where it isn't."""
    if system not in BINARIES:
        return None
    library = place(system)
    if library.exists() and hashlib.sha256(library.read_bytes()).hexdigest() == BINARIES[system][1]:
        return library
    return None


def fetch(system):
    """The pinned MsQuic for a system, downloaded into the cache where it isn't there; None,
    reported why, where it can't be had."""
    if system not in BINARIES:
        say(f'no MsQuic for {system}')
        return None
    library = cached(system)
    if library:
        return library
    path, sha256 = BINARIES[system]
    url = f'https://github.com/{REPOSITORY}/raw/{COMMIT}/{path}'
    say(f'downloading {url}')
    try:
        with urllib.request.urlopen(url, timeout=300) as response:
            data = response.read()
    except OSError as error:
        say(f'{url}: {error}')
        return None
    digest = hashlib.sha256(data).hexdigest()
    if digest != sha256:  # never used
        say(f'{url}: SHA-256 {digest}, not the pinned {sha256}')
        return None
    library = place(system)
    partial = library.with_name(library.name + '.part')
    partial.write_bytes(data)
    partial.replace(library)
    return library


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the other tools import: tools/setup_msquic.py runs it.').parse_args()
    raise SystemExit('msquic.py: a module the other tools import: tools/setup_msquic.py runs it')
