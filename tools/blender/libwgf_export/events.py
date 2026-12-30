"""Markers as events: what a clip's markers are, and their names and times written into its `extras`
as libwgf reads them, `event.NAME`, a time in seconds or a list of them. Blender's names have 63 bytes at
most, as an event's do."""
import bpy

PREFIX = 'event.'

# What is exported now: None while Blender's exporter runs for anything else, which is left alone.
current = None


class Export:
    """One export: whose markers are events ('ACTION', 'SCENE', or 'NONE'), what clips are ('ACTIONS',
    'EVERY', 'NLA', 'TIMELINE', or 'NONE'), and, once written, each clip's name with its events, and the names
    of the clips whose markers aren't written, since where the clip starts isn't known."""

    def __init__(self, clips, markers):
        self.clips, self.markers, self.written, self.lost = clips, markers, [], []
        self.spans = {}  # each clip's or object's key: where it starts and ends, by the object it is of

    def keep(self, ranges):
        """Keeps the spans Blender's exporter has now: it forgets an object's NLA track at its next one."""
        for of, spans in ranges.items():
            for key, span in spans.items():
                self.spans.setdefault(key, {})[of] = dict(span)


def source(settings):
    """Whose markers `settings` makes events of: 'ACTION', 'SCENE', or 'NONE'."""
    if settings.clips == 'NONE' or settings.events == 'NONE':
        return 'NONE'
    if settings.events == 'AUTO':
        return 'SCENE' if settings.clips == 'TIMELINE' else 'ACTION'
    return settings.events


def strip_markers(strip):
    """An NLA strip's action's markers as (name, the timeline's frame), one a repeat."""
    if strip.action is None:
        return
    length = strip.action_frame_end - strip.action_frame_start
    for marker in strip.action.pose_markers:
        at = marker.frame - strip.action_frame_start
        if not 0 <= at <= length:
            continue
        if strip.use_reverse:
            at = length - at
        turn = 0
        while turn == 0 or (length > 0 and turn < strip.repeat):
            frame = strip.frame_start + (turn * length + at) * strip.scale
            if frame <= strip.frame_end + 1e-3:
                yield marker.name, frame
            turn += 1


def clip_markers(name, clips, markers, scene):
    """The markers of the clip named `name`, as (event, frame)."""
    if markers == 'SCENE':
        return [(m.name, m.frame) for m in scene.timeline_markers] if clips == 'TIMELINE' else []
    if markers != 'ACTION':
        return []
    if clips in ('ACTIONS', 'EVERY'):
        action = bpy.data.actions.get(name)
        return [(m.name, m.frame) for m in action.pose_markers] if action is not None else []
    if clips == 'NLA':
        found = []
        for obj in scene.objects:
            for track in obj.animation_data.nla_tracks if obj.animation_data is not None else ():
                if track.name == name:
                    found += [m for strip in track.strips if not strip.mute for m in strip_markers(strip)]
        return found
    return []


def seconds(frame, scene):
    """A frame's time as Blender's exporter reckons it, so that an event is on its key."""
    return frame / (scene.render.fps * scene.render.fps_base)


def extras_of(markers, start, end, scene):
    """The markers within a clip from `start` to `end`, as its extras: a time a name, or a list of them."""
    times = {}
    for name, frame in sorted(markers, key=lambda m: m[1]):
        if name and start - 1e-3 <= frame <= end + 1e-3:
            at = round(max(seconds(frame - start, scene), 0.0), 6)
            if at not in times.setdefault(PREFIX + name, []):
                times[PREFIX + name].append(at)
    return {key: at[0] if len(at) == 1 else at for key, at in times.items()}


class Extension:
    """Called by Blender's glTF exporter; it writes nothing but during an export of ours."""

    def post_animation_track_switch_hook(self, *args):
        if current is not None:
            current.keep(args[-1]['ranges'])

    def gather_gltf_extensions_hook(self, gltf, export_settings):
        if current is None or current.clips == 'NONE':  # without clips, the exporter hasn't any ranges either
            return
        scene = bpy.context.scene
        current.keep(export_settings['ranges'])
        for clip in gltf.animations or []:
            # where each clip starts and ends, as the exporter sampled it, a clip or an object a key
            spans = [span for key, of in current.spans.items() for span in of.values()
                     if key == clip.name or current.clips == 'TIMELINE']
            markers = clip_markers(clip.name, current.clips, current.markers, scene)
            if markers and not spans:
                current.lost.append(clip.name)
            elif markers:
                extras = extras_of(markers, min(s['start'] for s in spans), max(s['end'] for s in spans), scene)
                if extras:
                    clip.extras = {**(clip.extras or {}), **extras}
            current.written.append((clip.name, dict(clip.extras or {})))
