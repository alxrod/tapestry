#!/usr/bin/env python3
"""Write the viewer's two test models, models/knot.glb and models/steps.obj (+ steps.mtl).

Both are made here from nothing but math, for this spike, and dedicated to the public domain
(CC0 1.0): models/LICENSE. Run again to regenerate them byte for byte.

- knot.glb: a (2,3) torus knot tube with per-vertex colors along its length, under a node with a
  rotation and a scale, so the loader's node transforms, normals and COLOR_0 get exercised.
- steps.obj: a stepped pyramid of boxes, quads without normals (the loader triangulates and makes
  flat normals), two materials from steps.mtl.
"""
import json
import math
from pathlib import Path
import struct

OUT = Path(__file__).resolve().parents[1] / 'models'


def knot(segments=96, sides=10, tube=0.18):
    def centre(t):
        p, q = 2, 3
        r = 0.6 + 0.25 * math.cos(q * t)
        return (r * math.cos(p * t), r * math.sin(p * t), 0.25 * math.sin(q * t))

    def sub(a, b):
        return tuple(x - y for x, y in zip(a, b))

    def cross(a, b):
        return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])

    def norm(a):
        n = math.sqrt(sum(x * x for x in a)) or 1.0
        return tuple(x / n for x in a)

    positions, normals, colors, indices = [], [], [], []
    for i in range(segments):
        t = 2 * math.pi * i / segments
        c, ahead = centre(t), centre(t + 1e-3)
        tangent = norm(sub(ahead, c))
        side = norm(cross(tangent, (0.0, 0.0, 1.0)))
        up = cross(side, tangent)
        hue = i / segments
        rgb = tuple(0.5 + 0.5 * math.cos(2 * math.pi * (hue + k / 3)) for k in range(3))
        for j in range(sides):
            a = 2 * math.pi * j / sides
            n = tuple(math.cos(a) * s + math.sin(a) * u for s, u in zip(side, up))
            positions.append(tuple(cc + tube * nn for cc, nn in zip(c, n)))
            normals.append(n)
            colors.append(rgb + (1.0,))
    for i in range(segments):
        for j in range(sides):
            a = i * sides + j
            b = ((i + 1) % segments) * sides + j
            c = ((i + 1) % segments) * sides + (j + 1) % sides
            d = i * sides + (j + 1) % sides
            indices += [a, b, c, a, c, d]
    return positions, normals, colors, indices


def write_glb(path):
    positions, normals, colors, indices = knot()
    blob = bytearray()

    def add(data, align=4):
        while len(blob) % align:
            blob.append(0)
        offset = len(blob)
        blob.extend(data)
        return offset, len(data)

    pos = add(b''.join(struct.pack('<3f', *p) for p in positions))
    nrm = add(b''.join(struct.pack('<3f', *n) for n in normals))
    col = add(b''.join(struct.pack('<4f', *c) for c in colors))
    idx = add(b''.join(struct.pack('<H', i) for i in indices))
    while len(blob) % 4:
        blob.append(0)
    mins = [min(p[k] for p in positions) for k in range(3)]
    maxs = [max(p[k] for p in positions) for k in range(3)]
    views = [{'buffer': 0, 'byteOffset': o, 'byteLength': n, 'target': 34962} for o, n in (pos, nrm, col)]
    views.append({'buffer': 0, 'byteOffset': idx[0], 'byteLength': idx[1], 'target': 34963})
    # Tipped back 35 degrees about X and scaled: a node transform the loader has to bake in.
    angle = math.radians(-35) / 2
    doc = {
        'asset': {'version': '2.0', 'generator': 'tapestry stereo-viewer tools/make_models.py',
                  'copyright': 'CC0 1.0 (public domain dedication)'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': [{'mesh': 0, 'rotation': [math.sin(angle), 0, 0, math.cos(angle)], 'scale': [2, 2, 2]}],
        'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'COLOR_0': 2}, 'indices': 3,
                                    'material': 0}]}],
        'materials': [{'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, 1], 'metallicFactor': 0,
                                                'roughnessFactor': 0.6}}],
        'accessors': [
            {'bufferView': 0, 'componentType': 5126, 'count': len(positions), 'type': 'VEC3', 'min': mins,
             'max': maxs},
            {'bufferView': 1, 'componentType': 5126, 'count': len(normals), 'type': 'VEC3'},
            {'bufferView': 2, 'componentType': 5126, 'count': len(colors), 'type': 'VEC4'},
            {'bufferView': 3, 'componentType': 5123, 'count': len(indices), 'type': 'SCALAR'},
        ],
        'bufferViews': views,
        'buffers': [{'byteLength': len(blob)}],
    }
    text = json.dumps(doc, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    total = 12 + 8 + len(text) + 8 + len(blob)
    with open(path, 'wb') as out:
        out.write(struct.pack('<III', 0x46546C67, 2, total))
        out.write(struct.pack('<II', len(text), 0x4E4F534A) + text)
        out.write(struct.pack('<II', len(blob), 0x004E4942) + bytes(blob))


def write_obj(path):
    lines = ['# A stepped pyramid. CC0 1.0: made by tools/make_models.py for the stereo viewer spike.',
             'mtllib steps.mtl']
    vertex = 0
    for level in range(4):
        half = 0.5 - level * 0.12
        y0, y1 = level * 0.15, (level + 1) * 0.15
        lines.append(f'usemtl {"stone" if level % 2 == 0 else "glow"}')
        corners = [(x, y, z) for y in (y0, y1) for z in (-half, half) for x in (-half, half)]
        for x, y, z in corners:
            lines.append(f'v {x:.4f} {y:.4f} {z:.4f}')
        # Corners: 1 (-,-) 2 (+,-) 3 (-,+) 4 (+,+) at the bottom, 5-8 the same on top.
        for face in ((1, 2, 4, 3), (5, 7, 8, 6), (1, 5, 6, 2), (3, 4, 8, 7), (1, 3, 7, 5), (2, 6, 8, 4)):
            lines.append('f ' + ' '.join(str(vertex + k) for k in face))
        vertex += 8
    path.write_text('\n'.join(lines) + '\n')
    (path.parent / 'steps.mtl').write_text(
        '# CC0 1.0: made by tools/make_models.py for the stereo viewer spike.\n'
        'newmtl stone\nKd 0.80 0.74 0.62\nd 1.0\n\n'
        'newmtl glow\nKd 0.25 0.70 0.95\nd 1.0\n')


if __name__ == '__main__':
    OUT.mkdir(exist_ok=True)
    write_glb(OUT / 'knot.glb')
    write_obj(OUT / 'steps.obj')
    print('wrote', OUT / 'knot.glb', OUT / 'steps.obj', OUT / 'steps.mtl')
