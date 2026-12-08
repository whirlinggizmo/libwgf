"""libwgf's optional parts a game links on purpose: what each is, the web host's export that
links it, and the C call an application makes instead.

A part a game's data requires, though its code never names it (a scene file's model path=, its emitter
lines), is a feature it declares in wgf.json ("features"): a fact about the game, the same in
every build. The autopilot's runner and reload are the build's instead: the tool's own builds
have them, and an export doesn't (the runner unless --keep-autopilot). The tool doesn't read a game's files to guess: an
application that reaches a part it didn't declare reports so, naming the feature, and an export's
smoke run and playthrough fly the trimmed build, so a miss fails there, before it ships.
Standard library only."""

from collections import namedtuple

Feature = namedtuple('Feature', 'export call what')

FEATURES = {
    'gltf': Feature('_wgf_mesh_create', 'wgf_mesh_create',
                    "glTF files: a scene file's model path= lines"),
    'emitters': Feature('_wgf_emitter2d_create', 'wgf_emitter2d_create',
                        "particles: a scene file's emitter2d and emitter3d lines"),
    'environments': Feature('_wgf_environment_create', 'wgf_environment_create',
                            "environments: a scene file's layer3d environment= and background= lines"),
    'characters': Feature('_wgf_physics3d_enable_characters', 'wgf_physics3d_enable_characters',
                          "characters: a body of type character (Jolt's CharacterVirtual), in code or a scene file"),
    'vehicles': Feature('_wgf_physics3d_enable_vehicles', 'wgf_physics3d_enable_vehicles',
                        "vehicles: a vehicle component (Jolt's wheeled vehicle), in code or a scene file"),
    'bitmap_fonts': Feature('_wgf_font_enable_bitmaps', 'wgf_font_enable_bitmaps',
                            "bitmap fonts: a font created from a .fnt or an image of glyphs"),
    'autopilot': Feature('_wgf_app_enable_autopilot', 'wgf_app_enable_autopilot',
                         "the autopilot's runner: the build's, not the game's (--keep-autopilot)"),
    'reload': Feature('_wgf_scene_file_enable_reload', 'wgf_scene_file_enable_reload',
                      "loading a saved asset again in place, scene files too (wgf serve): the build's, not the game's"),
}

# Features a game declares; the rest are a build's.
DECLARED = ('gltf', 'emitters', 'environments', 'characters', 'vehicles', 'bitmap_fonts')


def check(names, where):
    """A game's declared features, checked: a list of known names; an error's text, or None."""
    if not isinstance(names, list) or not all(isinstance(n, str) for n in names):
        return f'{where}: "features" is a list of names'
    for name in names:
        if name not in DECLARED:
            known = ', '.join(DECLARED)
            if name in FEATURES:
                return f'{where}: "{name}" is a build\'s, not a feature a game declares (known: {known})'
            return f'{where}: no feature "{name}" (known: {known})'
    return None


def exports(names):
    """The web host's exports for `names`."""
    return {FEATURES[n].export for n in names}


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module the wgf tool imports: there isn\'t anything to run.').parse_args()
    raise SystemExit('features.py: a module the wgf tool imports: there isn\'t anything to run')
