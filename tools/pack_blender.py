#!/usr/bin/env python3
"""Pack the Blender add-on (tools/blender/libwgf_export/) as the zip Blender installs, the same
bytes for the same files.

    tools/pack_blender.py OUT.zip

In Blender 4.2 or newer: Preferences, Get Extensions, Install from Disk; or
`blender --command extension install-file -r user_default -e OUT.zip`. Staging runs this
(tools/stage_variant.py), into dist/tools/libwgf_export.zip. Standard library only."""
import argparse
import zipfile
from pathlib import Path

SOURCE = Path(__file__).resolve().parent / 'blender' / 'libwgf_export'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('out', type=Path, help='the zip to write')
    out = parser.parse_args().out
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as packed:
        for file in sorted(p for p in SOURCE.iterdir() if p.suffix in ('.py', '.toml')):
            entry = zipfile.ZipInfo(file.name, (1980, 1, 1, 0, 0, 0))
            entry.compress_type, entry.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
            packed.writestr(entry, file.read_text(encoding='utf-8').encode('utf-8'))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
