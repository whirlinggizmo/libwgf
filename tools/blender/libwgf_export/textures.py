"""Images kept outside the `.glb`. Blender's exporter writes such only beside a `.gltf`, so that is what it
writes, to a temporary folder; the images are placed in the folder the settings name, and the `.glb` made
of the rest names them by relative paths. libwgf loads one texture for the models that name one file."""
import json
import os
import struct
from urllib.parse import quote, unquote

JSON, BIN = 0x4E4F534A, 0x004E4942  # a .glb's chunks


class Placed:
    """What became of the images: how many files they are, which are new, and which were there and are changed;
    and the names that two different images had, each but the first numbered."""

    def __init__(self):
        self.files, self.new, self.changed, self.clashes = {}, [], [], []


def read(path):
    with open(path, 'rb') as file:
        return file.read()


def place(data, extension, name, folder, placed):
    """An image's bytes in `folder` as `name`, or as the file of this export that has them already: its path."""
    for path, there in placed.files.items():
        if there == data:
            return path
    path, number = os.path.join(folder, name + extension), 1
    while path in placed.files:
        if number == 1:
            placed.clashes.append(name)
        path, number = os.path.join(folder, f'{name}-{number}{extension}'), number + 1
    if not os.path.exists(path):
        placed.new.append(path)
    elif read(path) != data:
        placed.changed.append(path)
    if path in placed.new or path in placed.changed:
        with open(path, 'wb') as file:
            file.write(data)
    placed.files[path] = data
    return path


def chunk(kind, data, fill):
    data += fill * (-len(data) % 4)
    return struct.pack('<II', len(data), kind) + data


def pack(gltf, glb, folder):
    """`glb` made of the `.gltf` at `gltf`, its images in `folder`; what became of them."""
    document, placed, source = json.loads(read(gltf)), Placed(), os.path.dirname(gltf)
    images = document.get('images', [])
    if images:
        os.makedirs(folder, exist_ok=True)
    for image in images:
        written = os.path.join(source, unquote(image['uri']))
        extension = os.path.splitext(written)[1]
        name = image.get('name') or os.path.splitext(os.path.basename(written))[0]
        name = ''.join('_' if c in '/\\:*?"<>|' or ord(c) < 32 else c for c in name)
        path = place(read(written), extension, name, folder, placed)
        image['uri'] = quote(os.path.relpath(path, os.path.dirname(glb)).replace(os.sep, '/'))
    binary = b''
    if document.get('buffers'):  # Blender's exporter writes one
        binary = read(os.path.join(source, unquote(document['buffers'][0].pop('uri'))))
    text = json.dumps(document, separators=(',', ':')).encode('utf-8')
    body = chunk(JSON, text, b' ') + (chunk(BIN, binary, b'\0') if binary else b'')
    with open(glb, 'wb') as file:
        file.write(struct.pack('<4sII', b'glTF', 2, 12 + len(body)) + body)
    return placed
