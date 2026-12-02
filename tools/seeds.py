#!/usr/bin/env python3
# Writes the fuzz seeds (fuzz/seeds/*.bin): glTF (GLB and JSON with data
# URIs) and PNG inputs made here, so the corpus holds no third-party
# content. The first byte of each file selects the target and arena sizes
# (see fuzz/fuzz.c): bit 7 set for PNG.
import base64, json, os, struct, zlib

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = os.path.join(root, 'fuzz', 'seeds')
os.makedirs(out, exist_ok=True)

def png(w, h, ctype, depth, rows, plte=None, trns=None, filters=(0,)):
    raw = b''
    for y, row in enumerate(rows):
        raw += bytes([filters[y % len(filters)]]) + row
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    s = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, ctype, 0, 0, 0))
    if plte: s += chunk(b'PLTE', plte)
    if trns: s += chunk(b'tRNS', trns)
    s += chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
    return s

def rgba_png(w, h):
    rows = [bytes((x * 37 + y * 11) & 255 for x in range(w * 4)) for y in range(h)]
    return png(w, h, 6, 8, rows, filters=(0, 1, 2, 3, 4))

pngs = {
    'png_rgba': rgba_png(16, 9),
    'png_rgb': png(7, 5, 2, 8, [bytes(range(21)) for _ in range(5)], trns=b'\x00\x01\x00\x02\x00\x03', filters=(1, 4)),
    'png_grey16': png(5, 4, 0, 16, [bytes(10) for _ in range(4)], filters=(2,)),
    'png_greya': png(4, 4, 4, 8, [bytes(range(8)) for _ in range(4)], filters=(3,)),
    'png_pal4': png(9, 3, 3, 4, [bytes([0x12, 0x34, 0x50, 0x10, 0x20]) for _ in range(3)], plte=bytes(range(48)), trns=b'\x80\x40'),
    'png_grey1': png(13, 2, 0, 1, [b'\xa5\x5a' for _ in range(2)]),
}
for k, v in pngs.items():
    open(os.path.join(out, k + '.bin'), 'wb').write(b'\x83' + v)

# geometry: a quad (two triangles), uvs, normals, tangents, colors, a line
pos = struct.pack('<12f', 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0)
nrm = struct.pack('<12f', *([0, 0, 1] * 4))
tan = struct.pack('<16f', *([1, 0, 0, 1] * 4))
uv = struct.pack('<8f', 0, 0, 1, 0, 1, 1, 0, 1)
col = struct.pack('<16B', *([255, 128, 0, 255] * 4))
idx16 = struct.pack('<6H', 0, 1, 2, 0, 2, 3)
idx8 = struct.pack('<4B', 0, 1, 1, 2)
times = struct.pack('<3f', 0, 0.5, 1)
trs = struct.pack('<9f', 0, 0, 0, 1, 0, 0, 0, 2, 0)
rots = struct.pack('<12f', 0, 0, 0, 1, 0, 0.7071, 0, 0.7071, 0, 1, 0, 0)
cubic = struct.pack('<27f', *([0, 0, 0] * 9))
img = rgba_png(8, 8)
parts = [pos, nrm, tan, uv, col, idx16 + b'\0\0', idx8, times, trs, rots, cubic, img]
buf, views, off = b'', [], 0
for p in parts:
    views.append({"buffer": 0, "byteOffset": off, "byteLength": len(p)})
    buf += p + b'\0' * ((4 - len(p) % 4) % 4)
    off = len(buf)
acc = [
    {"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
    {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3"},
    {"bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC4"},
    {"bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC2"},
    {"bufferView": 4, "componentType": 5121, "normalized": True, "count": 4, "type": "VEC4"},
    {"bufferView": 5, "componentType": 5123, "count": 6, "type": "SCALAR"},
    {"bufferView": 6, "componentType": 5121, "count": 4, "type": "SCALAR"},
    {"bufferView": 7, "componentType": 5126, "count": 3, "type": "SCALAR"},
    {"bufferView": 8, "componentType": 5126, "count": 3, "type": "VEC3"},
    {"bufferView": 9, "componentType": 5126, "count": 3, "type": "VEC4"},
    {"bufferView": 10, "componentType": 5126, "count": 9, "type": "VEC3"},
]
attrs = {"POSITION": 0, "NORMAL": 1, "TANGENT": 2, "TEXCOORD_0": 3, "COLOR_0": 4}
doc = {
    "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0, 3]}],
    "nodes": [{"mesh": 0, "children": [1, 2], "translation": [1, 2, 3], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1]},
              {"mesh": 1, "matrix": [1, 0, 0, 0, 0, 2, 0, 0, 0, 0, -1, 0, 3, 4, 5, 1]},
              {"name": "empty"}, {"mesh": 0}],
    "meshes": [{"primitives": [{"attributes": attrs, "indices": 5, "material": 0},
                               {"attributes": {"POSITION": 0}, "indices": 6, "mode": 1, "material": 1}]},
               {"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 3}, "material": 1}]}],
    "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [1, 0.5, 0.2, 1], "metallicFactor": 0.3, "roughnessFactor": 0.6,
                                            "baseColorTexture": {"index": 0}, "metallicRoughnessTexture": {"index": 0}},
                   "normalTexture": {"index": 0, "scale": 0.5}, "occlusionTexture": {"index": 0, "strength": 0.7},
                   "emissiveTexture": {"index": 0}, "emissiveFactor": [1, 1, 1], "alphaMode": "MASK", "alphaCutoff": 0.4,
                   "doubleSided": True, "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 2}}},
                  {"alphaMode": "BLEND", "extensions": {"KHR_materials_unlit": {}}}],
    "textures": [{"source": 0}], "images": [{"bufferView": 11, "mimeType": "image/png"}],
    "animations": [{"channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}},
                                 {"sampler": 1, "target": {"node": 1, "path": "rotation"}},
                                 {"sampler": 2, "target": {"node": 3, "path": "scale"}},
                                 {"sampler": 3, "target": {"node": 3, "path": "weights"}}],
                    "samplers": [{"input": 7, "output": 8, "interpolation": "STEP"},
                                 {"input": 7, "output": 9, "interpolation": "LINEAR"},
                                 {"input": 7, "output": 10, "interpolation": "CUBICSPLINE"},
                                 {"input": 7, "output": 8}]}],
    "bufferViews": views, "accessors": acc, "buffers": [{"byteLength": len(buf)}],
}

def glb(d, b):
    j = json.dumps(d).encode()
    j += b' ' * ((4 - len(j) % 4) % 4)
    body = struct.pack('<II', len(j), 0x4E4F534A) + j + struct.pack('<II', len(b), 0x004E4942) + b
    return b'glTF' + struct.pack('<II', 2, 12 + len(body)) + body

for sel, name in ((0x00, 'glb_small'), (0x07, 'glb'), (0x0b, 'glb_big')):
    open(os.path.join(out, name + '.bin'), 'wb').write(bytes([sel]) + glb(doc, buf))
doc2 = json.loads(json.dumps(doc))
doc2["buffers"] = [{"byteLength": len(buf), "uri": "data:application/octet-stream;base64," + base64.b64encode(buf).decode()}]
doc2["images"] = [{"uri": "data:image/png;base64," + base64.b64encode(img).decode()}]
open(os.path.join(out, 'gltf_text.bin'), 'wb').write(b'\x07' + json.dumps(doc2).encode())
del doc2["scenes"], doc2["scene"]   # no scene: every node a root
open(os.path.join(out, 'gltf_noscene.bin'), 'wb').write(b'\x05' + json.dumps(doc2).encode())
print('wrote', len(os.listdir(out)), 'seeds to', out)
