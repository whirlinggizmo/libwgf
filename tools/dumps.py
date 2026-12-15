"""What `wgf inspect` and `wgf watch` read, and the staged `tools/watch_run.py` for a binding's runs:
an autopilot's dumps of the ecs's world, a scene file's text for each frame dumped, with the probes
and any JS expressions evaluated then, parsed into actors and their components' values, selected,
and summed up as text an agent reads in one call.

A selector names actors as the dump has them:
  _0, world/player   the actor at that path (its name, and its parents' names, as a scene file
                     writes them); a path with * or ? is a pattern (world/goblin*)
  @Rock              every actor with the behavior Rock
  *                  every actor
A key names a value: <component>.<field>, as a scene file's line has it (transform.position,
motion.velocity, collider.radius, behavior.size), a number of a list by .x .y .z .w or its
index (transform.position.x, shape2d.polygon.3), or `count`, how many actors the selector
matched. A truth is 1 or 0; a value that isn't a number (a color, a name) is compared as text.
Worked out from those:
  up, up.x, up.y, up.z  the actor's up direction from its rotation (up.y 1 upright, 0 on its side,
                        -1 upside down), which doesn't wrap as the rotation's angles do
  tilt                  degrees between its up and the world's (0 upright)
  speed                 how fast it moves, in units a second, between samples, an autopilot's frames
                        being 60 a second (one actor; a jump, such as a reset, reads as a spike)
And the probes the game publishes, whatever the selector: probe.<name> (probe.racer.speed); and in
a JS game run headless, any JavaScript expression, evaluated at each frame dumped: js:<expression>
(js:wgfInspect.hp, js:wgfInspect.enemies.length). It sees what is global, so a game puts its state
there (the template's globalThis.wgfInspect); a Haxe game's is its generated JavaScript's.

Standard library only.
"""
import fnmatch
import json
import math
import shlex

DUMP = 'wgf_autopilot: DUMP ecs'
AXES = {'x': 0, 'y': 1, 'z': 2, 'w': 3}
OPS = {'==': lambda a, b: a == b, '!=': lambda a, b: a != b, '<': lambda a, b: a < b,
       '<=': lambda a, b: a <= b, '>': lambda a, b: a > b, '>=': lambda a, b: a >= b}


def autopilot(base, frames):
    """An autopilot that flies `base` (an autopilot's text, or None) with a dump after each of
    `frames`, and ends after the last. The base's own end, dumps, and screenshots are left out."""
    lines = ['wgf-autopilot 1']
    for line in (base or '').splitlines()[1:]:
        words = line.split('#', 1)[0].split()
        if len(words) >= 3 and words[0] == 'at' and words[2] in ('end', 'dump', 'screenshot'):
            continue
        lines.append(line)
    lines += [f'at {frame} dump' for frame in frames]
    lines.append(f'at {frames[-1] + 1} end')
    return '\n'.join(lines) + '\n'


def value_of(text):
    """A scene file's value: a list of numbers, a truth as 1 or 0, else the text itself."""
    if text in ('true', 'false'):
        return [1.0 if text == 'true' else 0.0]
    try:
        return [float(part) for part in text.split(',')]
    except ValueError:
        return text


class World(list):
    """A frame's actors, with the probes then ({name: number or text}) and the JS expressions'
    values ({expression: value})."""
    probes = None
    js = None


PROBES = 'wgf_autopilot: DUMP probes'
JS = 'wgf_autopilot: DUMP js| '  # then the expression as a JSON string, a space, and its value


def js_value(text):
    """A JS expression's value from its dump line: a number, a tuple of numbers, a text, or its
    JSON as text; an exception as '!<why>'."""
    if text.startswith('!'):
        return text
    try:
        value = json.loads(text)
    except ValueError:
        return text
    if isinstance(value, bool):
        return 1.0 if value else 0.0
    if isinstance(value, (int, float)):
        return float(value)
    if isinstance(value, list) and value and all(isinstance(v, (int, float)) and not isinstance(v, bool) for v in value):
        return tuple(float(v) for v in value)
    return value if isinstance(value, str) else json.dumps(value)


def worlds(output):
    """Each dump in a run's output: {frame: World of actors}, an actor {'path', 'lines',
    'values': {'component.field': value}, 'behaviors': [names]}."""
    found, frame, actor = {}, None, None
    for line in output.splitlines():
        if DUMP + ' BEGIN at frame ' in line:
            frame = int(line.rsplit(' ', 1)[1])
            found.setdefault(frame, World())
            continue
        if PROBES + ' BEGIN at frame ' in line:
            words = line.split(PROBES + ' BEGIN at frame ', 1)[1].split()
            world = found.setdefault(int(words[0]), World())
            world.probes = {}
            frame = None
            continue
        if JS in line and found:
            text = line.split(JS, 1)[1]
            try:
                expression, end = json.JSONDecoder().raw_decode(text)
            except ValueError:
                continue
            world = found[max(found)]
            if world.js is None:
                world.js = {}
            world.js[expression] = js_value(text[end:].strip())
            continue
        if PROBES + '| ' in line and found:
            name, _, raw = line.split(PROBES + '| ', 1)[1].partition(' ')
            world = found[max(found)]
            if world.probes is not None:
                world.probes[name] = raw.strip('"') if raw.startswith('"') else float(raw)
            continue
        if frame is None or DUMP + '| ' not in line:
            continue
        text = line.split(DUMP + '| ', 1)[1]
        if text.startswith('actor'):
            words = shlex.split(text)
            actor = {'path': words[1] if len(words) > 1 else '', 'lines': [text], 'values': {}, 'behaviors': []}
            found[frame].append(actor)
            continue
        if actor is None or not text.startswith('    '):
            if text.strip() == 'end':
                actor = None
            continue
        actor['lines'].append(text)
        try:
            words = shlex.split(text.strip())
        except ValueError:
            continue
        component = words[0]
        for word in words[1:]:
            if '=' not in word:
                continue
            field, raw = word.split('=', 1)
            actor['values'][f'{component}.{field}'] = value_of(raw)
            if component == 'behavior' and field == 'name':
                actor['behaviors'].append(raw)
    return found


def matches(actor, selector):
    if selector == '*':
        return True
    if selector.startswith('@'):
        return selector[1:] in actor['behaviors']
    if any(c in selector for c in '*?['):
        return fnmatch.fnmatchcase(actor['path'], selector)
    return actor['path'] == selector


def select(world, selector):
    return [actor for actor in world if matches(actor, selector)]


def up_of(actor):
    """The actor's up direction, from its rotation as wgf_quat_from_euler makes it, or None."""
    rotation = actor['values'].get('transform.rotation')
    if not isinstance(rotation, list) or len(rotation) < 3:
        return None
    cx, sx = math.cos(rotation[0] / 2), math.sin(rotation[0] / 2)
    cy, sy = math.cos(rotation[1] / 2), math.sin(rotation[1] / 2)
    cz, sz = math.cos(rotation[2] / 2), math.sin(rotation[2] / 2)
    x = sx * cy * cz - cx * sy * sz
    y = cx * sy * cz + sx * cy * sz
    z = cx * cy * sz - sx * sy * cz
    w = cx * cy * cz + sx * sy * sz
    # (0, 1, 0) turned by the quaternion: the matrix's second column
    return (2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x))


def read(actor, key):
    """The actor's value for `key`: a number, a text, or None where it doesn't have one."""
    if key == 'up' or key.startswith('up.') or key == 'tilt':
        up = up_of(actor)
        if up is None:
            return None
        if key == 'tilt':
            return math.degrees(math.acos(max(-1.0, min(1.0, up[1]))))
        return up if key == 'up' else up[AXES.get(key[3:], 0)]
    parts = key.split('.')
    if len(parts) < 2:
        return None
    index = None
    if len(parts) >= 3:
        last = parts[-1]
        index = AXES.get(last, int(last) if last.isdigit() else None)
        if index is not None:
            parts = parts[:-1]
    value = actor['values'].get('.'.join(parts))
    if value is None or isinstance(value, str):
        return value
    if index is None:
        return value[0] if len(value) == 1 else tuple(value)
    return value[index] if index < len(value) else None


def probe(world, key):
    """A probe's value (probe.<name>), or a JS expression's (js:<expression>)."""
    if key.startswith('js:'):
        return (world.js or {}).get(key[3:])
    return (world.probes or {}).get(key[len('probe.'):])


def global_key(key):
    """Whether a key is the run's, not an actor's: a probe or a JS expression."""
    return key.startswith('probe.') or key.startswith('js:')


def speeds(found, selector):
    """{frame: [speed]} for one actor: distance from its place at the sample before, over the time
    between them, an autopilot's frames being 60 a second (its fixed step)."""
    out, last = {}, None
    for frame in sorted(found):
        actors = select(found[frame], selector)
        place = actors[0]['values'].get('transform.position') if len(actors) == 1 else None
        here = (frame, place) if isinstance(place, list) else None
        value = None
        if here and last:
            seconds = (frame - last[0]) / 60
            if seconds > 0:
                value = math.dist(here[1][:3], last[1][:3]) / seconds
        out[frame] = [value] if actors else []
        last = here
    return out


def series(found, selector, key):
    """{frame: [value of each matched actor]} (count: [how many matched]; a probe: [its value])."""
    if key == 'speed':
        return speeds(found, selector)
    out = {}
    for frame in sorted(found):
        if global_key(key):
            out[frame] = [probe(found[frame], key)]
            continue
        actors = select(found[frame], selector)
        out[frame] = [len(actors)] if key == 'count' else [read(a, key) for a in actors]
    return out


def number(text):
    try:
        return float(text)
    except ValueError:
        return text.strip('"')


def condition(text):
    """`<key> <op> <value>` as (key, op, value); the key may have spaces (a js: expression)."""
    words = text.rsplit(None, 2)
    if len(words) != 3 or words[1] not in OPS:
        raise ValueError(f'a condition is "<key> <op> <value>", the op one of {" ".join(OPS)}: {text!r}')
    return words[0], words[1], number(words[2])


def holds(value, op, wanted):
    if value is None:
        return False
    if isinstance(value, tuple):
        return False
    if isinstance(wanted, float) != isinstance(value, float):
        return OPS[op](str(value), str(wanted))
    return OPS[op](value, wanted)


def fmt(value):
    if value is None:
        return '-'
    if isinstance(value, float):
        return f'{value:.6g}'
    if isinstance(value, tuple):
        return '(' + ', '.join(f'{v:.6g}' for v in value) + ')'
    return str(value)


def summary(frames_values, single):
    """Lines describing one key's series: per actor when `single`, else across the matched ones."""
    frames = sorted(frames_values)
    lines = []
    if single:
        points = [(f, frames_values[f][0] if frames_values[f] else None) for f in frames]
        present = [(f, v) for f, v in points if v is not None]
        lines.append(f'  present in {len(present)} of {len(points)} frame(s) sampled ({frames[0]} to {frames[-1]})')
        if not present:
            return lines
        numbers = [(f, v) for f, v in present if isinstance(v, float)]
        lines.append(f'  first {fmt(present[0][1])} at {present[0][0]}, last {fmt(present[-1][1])} at {present[-1][0]}')
        if numbers:
            low = min(numbers, key=lambda p: p[1])
            high = max(numbers, key=lambda p: p[1])
            mean = sum(v for _, v in numbers) / len(numbers)
            lines.append(f'  min {fmt(low[1])} at {low[0]}, max {fmt(high[1])} at {high[0]}, mean {fmt(mean)}')
        changes = [(f, prev, v) for (_, prev), (f, v) in zip(present, present[1:]) if v != prev]
        shown = ', '.join(f'{f}: {fmt(a)} -> {fmt(b)}' for f, a, b in changes[:6])
        more = f' (and {len(changes) - 6} more)' if len(changes) > 6 else ''
        lines.append(f'  changed {len(changes)} time(s)' + (f': {shown}{more}' if changes else ''))
        return lines
    counts = [len(frames_values[f]) for f in frames]
    lines.append(f'  matched {min(counts)} to {max(counts)} actor(s) a frame, over {len(frames)} frame(s) '
                 f'({frames[0]} to {frames[-1]})')
    numbers = [(f, v) for f in frames for v in frames_values[f] if isinstance(v, float)]
    if numbers:
        low = min(numbers, key=lambda p: p[1])
        high = max(numbers, key=lambda p: p[1])
        lines.append(f'  across them: min {fmt(low[1])} at {low[0]}, max {fmt(high[1])} at {high[0]}, '
                     f'mean {fmt(sum(v for _, v in numbers) / len(numbers))}')
    return lines


def table(found, selector, keys, rows):
    """Up to `rows` frames, evenly spread, a line each: the frame, then each key's value
    (one actor) or mean (several)."""
    frames = sorted(found)
    if len(frames) > rows:
        step = (len(frames) - 1) / (rows - 1)
        frames = sorted({frames[round(i * step)] for i in range(rows)})
    out = ['  frame  ' + '  '.join(keys)]
    every = {key: series(found, selector, key) for key in keys if key == 'speed'}
    for frame in frames:
        actors = select(found[frame], selector)
        cells = []
        for key in keys:
            if key == 'count':
                cells.append(str(len(actors)))
                continue
            if global_key(key):
                cells.append(fmt(probe(found[frame], key)))
                continue
            values = every[key][frame] if key in every else [read(a, key) for a in actors]
            if len(values) == 1:
                cells.append(fmt(values[0]))
            else:
                numbers = [v for v in values if isinstance(v, float)]
                cells.append(f'mean {fmt(sum(numbers) / len(numbers))}' if numbers else '-')
        out.append(f'  {frame:>5}  ' + '  '.join(cells))
    return out


def until(found, selector, text):
    """The first frame at which the condition holds for one of the matched actors, and that
    actor (None for `count`), or (None, None)."""
    key, op, wanted = condition(text)
    speed = speeds(found, selector) if key == 'speed' else None
    for frame in sorted(found):
        actors = select(found[frame], selector)
        if global_key(key) or key == 'speed':
            value = probe(found[frame], key) if speed is None else (speed[frame] or [None])[0]
            if holds(value, op, wanted):
                return frame, None
            continue
        if key == 'count':
            if holds(float(len(actors)), op, wanted):
                return frame, None
            continue
        for actor in actors:
            if holds(read(actor, key), op, wanted):
                return frame, actor
    return None, None



def expressions_of(keys, conditions=()):
    """The JS expressions a run evaluates for these keys and conditions (js:<expression>), once each."""
    named = list(keys) + [condition(c)[0] for c in conditions if c]
    return list(dict.fromkeys(k[3:] for k in named if k.startswith('js:')))


def inspect_report(found, selector, frame, limit):
    """(lines, exit code): the actors `selector` matches at `frame`, their dump's lines."""
    world = found.get(frame, [])
    actors = select(world, selector)
    lines = [f'frame {frame}: {len(actors)} of {len(world)} actor(s) match {selector}']
    for actor in actors[:limit]:
        lines += actor['lines']
    if len(actors) > limit:
        lines.append(f'(and {len(actors) - limit} more: --limit)')
    return lines, 0


def watch_report(found, selector, keys, rows=10, until_text=None, every=1):
    """(lines, exit code, the frame `until_text` first held or None): each key summed up over the
    frames dumped, a table of `rows` of them, and the first frame the condition holds."""
    first = found[min(found)]
    single = not selector.startswith('@') and not any(c in selector for c in '*?[')
    if not all(global_key(k) for k in keys) and not any(select(found[f], selector) for f in found):
        named = ', '.join(sorted({a['path'] or '(unnamed)' for a in first})[:20]) or 'none'
        return [f'{selector}: no actor matches in any frame sampled ({min(found)} to {max(found)}); at frame '
                f'{min(found)}: {named}'], 1, None
    lines = [f'{selector}, frames {min(found)} to {max(found)}' + (f', every {every}' if every > 1 else '')
             + f' ({len(found)} sampled)']
    for key in keys:
        lines.append(f'{key}:')
        lines += summary(series(found, selector, key), single or key == 'count' or global_key(key))
    if rows:
        lines += table(found, selector, keys, rows)
    if not until_text:
        return lines, 0, None
    frame, who = until(found, selector, until_text)
    if frame is None:
        return lines + [f'until {until_text}: never, in the frames sampled'], 1, None
    lines.append(f'until {until_text}: first at frame {frame}' + (f' ({who["path"] or "an unnamed actor"}):' if who else ''))
    if who:
        lines += who['lines']
    return lines, 0, frame


if __name__ == '__main__':
    import argparse
    argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                            epilog='A module that wgf and watch_run.py import: there isn\'t anything to run.').parse_args()
    raise SystemExit('dumps.py: a module that wgf and watch_run.py import: there isn\'t anything to run')
