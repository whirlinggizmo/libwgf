"""What an object says of its collision, and the body a scene file gives it. The most deliberate wins: its
libwgf setting (Object Properties), then its rigid body, then its name, `Wall-col` being Wall's shape."""
import re
from dataclasses import dataclass

SHAPES = {'BOX': 'box', 'SPHERE': 'sphere', 'CAPSULE': 'capsule', 'CONVEX_HULL': 'convex', 'MESH': 'mesh'}
MOST_LAYERS = 15  # a body's layer and mask, in bits
NAMED = re.compile(r'(.+)-col(\.\d+)?')


@dataclass
class Body:
    type: str
    shape: str
    settings: object = None  # the rigid body its friction, mass, and collections are, if any
    model: str = ''  # the object under it whose mesh is its shape; '' its own


def unnumbered(name):
    return re.sub(r'\.\d+$', '', name)


def is_shape(obj):
    """Whether its name states that it is another's collision shape."""
    return NAMED.fullmatch(obj.name) is not None


def owner(obj, objects):
    """The object `obj`, one named -col, is the shape of: its parent where that has the name, else the one so
    named, a duplicate's number with it first; None where there isn't one."""
    name, number = NAMED.fullmatch(obj.name).groups()
    if obj.parent is not None and unnumbered(obj.parent.name) == unnumbered(name):
        return obj.parent
    named = {o.name: o for o in objects}
    return named.get(name + (number or '')) or named.get(name)


def rigid_type(rigid):
    if rigid.kinematic:
        return 'kinematic'
    return 'dynamic' if rigid.type == 'ACTIVE' and rigid.enabled else 'static'


def type_of(obj):
    """'none', a body's type, or '' where neither its setting nor a rigid body states one."""
    setting = obj.wgf_object.collision
    if setting != 'AUTO':
        return setting.lower()
    return rigid_type(obj.rigid_body) if obj.rigid_body is not None else ''


def shape_of(obj, kind):
    setting = obj.wgf_object.shape
    if setting != 'AUTO':
        return setting.lower()
    if obj.rigid_body is not None:
        return SHAPES.get(obj.rigid_body.collision_shape, 'convex')
    return {'static': 'mesh', 'sensor': 'box'}.get(kind, 'convex')


def decide(objects):
    """Each object's body, by its name, for those that have one; and what is worth stating, (object, text)."""
    found, notes, shaped = {}, [], {}
    for obj in objects:
        if is_shape(obj) and obj.wgf_object.collision != 'NONE':
            of = owner(obj, objects)
            if of is not None:
                shaped.setdefault(of.name, []).append(obj)
    for obj in objects:
        kind, rigid = type_of(obj), obj.rigid_body
        if rigid is not None and obj.wgf_object.collision != 'AUTO' and rigid_type(rigid) != kind:
            notes.append((obj, f'its libwgf setting ({kind}) is used, not its rigid body ({rigid_type(rigid)})'))
        if is_shape(obj):
            of = owner(obj, objects)
            whole = type_of(of) if of is not None else ''
            if kind == 'none' or whole == 'none':
                if kind != 'none':
                    notes.append((obj, f'it isn\'t used: {of.name}\'s libwgf setting is no collision'))
                continue
            if whole not in ('', 'static'):
                continue  # noted once, at the object it is the shape of
            if obj.wgf_object.collision == 'AUTO':
                kind = 'static'
            found[obj.name] = Body(kind, shape_of(obj, kind),
                                   of.rigid_body if of is not None and of.rigid_body is not None else rigid)
        elif kind not in ('', 'none'):
            shapes = shaped.get(obj.name, [])
            if shapes and kind == 'static':
                continue  # its shapes are the bodies
            under = [o for o in shapes if o in obj.children_recursive]
            found[obj.name] = Body(kind, 'convex' if under else shape_of(obj, kind), rigid,
                                   under[0].name if under else '')
            for other in shapes:
                if other not in under:
                    notes.append((obj, f'{other.name} isn\'t under it, and so isn\'t its shape as it moves: make it its child'))
                elif other is not under[0]:
                    notes.append((obj, f'it moves, and has one shape: {under[0].name}, not {other.name}'))
        body = found.get(obj.name)
        if body is None:
            continue
        given = obj.rigid_body.collision_shape if rigid is not None and obj.wgf_object.shape == 'AUTO' else ''
        if given and given not in SHAPES and not body.model:
            notes.append((obj, f'its rigid body\'s shape is a {given.lower()}, which libwgf doesn\'t have: its hull '
                               'is used'))
        if body.shape == 'mesh' and body.type != 'static':
            notes.append((obj, f'a mesh is a static body\'s shape alone: this one is {body.type}, so its hull is used'))
            body.shape = 'convex'
        under = [c.name for c in obj.children_recursive if c.type == 'MESH' and c in objects]
        if body.shape in ('mesh', 'convex') and under and not body.model:
            notes.append((obj, f'its shape has the meshes under it too: {", ".join(under[:4])}'
                               + (f', and {len(under) - 4} more' if len(under) > 4 else '')))
        if body.settings is not None and any(body.settings.collision_collections[MOST_LAYERS:]):
            notes.append((obj, f'its rigid body is in a collision collection past {MOST_LAYERS}, which is left out'))
    return found, notes


def layers(body):
    """The collections of a body's rigid body, as bits: Blender's two bodies meet where they share one."""
    if body.settings is None:
        return 1
    return sum(1 << i for i, on in enumerate(body.settings.collision_collections[:MOST_LAYERS]) if on) or 1
