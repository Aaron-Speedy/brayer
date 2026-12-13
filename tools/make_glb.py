#!/usr/bin/env python3
# Writes web/assets/valve.glb: a gate valve (flanged body, bonnet, stem,
# a handwheel that turns, bolts) as one binary glTF, for the web gallery's
# model scene (a model fetched by the page, its pictures decoded by the
# browser and filled in as they arrive). Made here so the repository holds
# no third-party model: profiles turned about an axis, smooth along each
# run of a profile and creased between runs; a painted cast-iron picture
# (PNG); a keyframed animation of the wheel. Run from the project root.
import json, math, os, random, struct, zlib

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def png(w, h, px):   # px: bytes, RGB rows top first
    raw = b''.join(b'\0' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

def cast_iron(n=256):
    # painted cast iron: a blue-grey coat, mottled (value noise at three
    # scales), worn lighter at speckles
    random.seed(7)
    def grid(k):
        return [[random.random() for _ in range(k + 1)] for _ in range(k + 1)]
    octaves = [(grid(8), 8, 0.5), (grid(32), 32, 0.3), (grid(96), 96, 0.2)]
    out = bytearray()
    for y in range(n):
        for x in range(n):
            v = 0
            for g, k, wgt in octaves:
                fx, fy = x / n * k, y / n * k
                ix, iy = int(fx) % k, int(fy) % k
                tx, ty = fx - int(fx), fy - int(fy)
                tx, ty = tx * tx * (3 - 2 * tx), ty * ty * (3 - 2 * ty)
                a = g[iy][ix] * (1 - tx) + g[iy][ix + 1] * tx
                b = g[iy + 1][ix] * (1 - tx) + g[iy + 1][ix + 1] * tx
                v += wgt * (a * (1 - ty) + b * ty)
            worn = random.random() < 0.004
            base = (58, 84, 112) if not worn else (150, 150, 150)
            k = 0.82 + 0.36 * v
            out += bytes(min(255, int(c * k)) for c in base)
    return png(n, n, bytes(out))

class Mesh:
    def __init__(self): self.p, self.n, self.uv, self.ix = [], [], [], []
    def add(self, p, n, uv):
        self.p.append(p); self.n.append(n); self.uv.append(uv)
        return len(self.p) - 1

def lathe(m, runs, seg, frame):
    # runs: lists of (r, y); each run smooth, creased where runs meet.
    # frame(x, y, z) -> world (turns the y axis where it is wanted)
    for run in runs:
        nrm = []
        for i in range(len(run)):
            ts = []
            if i > 0: ts.append((run[i][0] - run[i - 1][0], run[i][1] - run[i - 1][1]))
            if i < len(run) - 1: ts.append((run[i + 1][0] - run[i][0], run[i + 1][1] - run[i][1]))
            tr = sum(t[0] for t in ts); ty = sum(t[1] for t in ts)
            l = math.hypot(tr, ty) or 1
            nrm.append((ty / l, -tr / l))
        base = len(m.p)
        for k in range(seg + 1):
            a = 2 * math.pi * k / seg
            c, s = math.cos(a), math.sin(a)
            for i, (r, y) in enumerate(run):
                nr, ny = nrm[i]
                m.add(frame(r * c, y, r * s), frame(nr * c, ny, nr * s, True), (k / seg, i / max(1, len(run) - 1)))
        L = len(run)
        for k in range(seg):
            for i in range(L - 1):
                a = base + k * L + i; b = a + L
                m.ix += [a, a + 1, b, b, a + 1, b + 1]

def axis_y(ox=0, oy=0, oz=0):
    return lambda x, y, z, d=False: (x, y, z) if d else (x + ox, y + oy, z + oz)

def axis_x(ox=0, oy=0, oz=0):   # the profile's y along +x
    return lambda x, y, z, d=False: (y, x, z) if d else (y + ox, x + oy, z + oz)

def box(m, lo, hi):
    for axis in range(3):
        for side in (0, 1):
            n = [0, 0, 0]; n[axis] = 1 if side else -1
            u, v = [(1, 2), (2, 0), (0, 1)][axis]
            base = len(m.p)
            for a, b in ((0, 0), (1, 0), (1, 1), (0, 1)):
                p = [0, 0, 0]
                p[axis] = hi[axis] if side else lo[axis]
                p[u] = hi[u] if a else lo[u]
                p[v] = hi[v] if b else lo[v]
                m.add(tuple(p), tuple(n), (a, b))
            q = [base, base + 1, base + 2, base, base + 2, base + 3]
            if not side: q = [base, base + 2, base + 1, base, base + 3, base + 2]
            m.ix += q

# --- the parts --------------------------------------------------------
body, steel, wheel, bolts = Mesh(), Mesh(), Mesh(), Mesh()
# the body: a bulb, the bore's two stubs and flanges along x, the bonnet
lathe(body, [[(0.001, -0.42), (0.20, -0.40), (0.30, -0.28), (0.33, -0.05), (0.32, 0.12), (0.26, 0.24)],
             [(0.26, 0.24), (0.18, 0.26)], [(0.18, 0.26), (0.16, 0.50)],
             [(0.16, 0.50), (0.24, 0.50)], [(0.24, 0.50), (0.24, 0.58)], [(0.24, 0.58), (0.06, 0.60)]], 48, axis_y())
for side in (-1, 1):
    f = axis_x() if side > 0 else (lambda x, y, z, d=False: (-y, x, -z) if d else (-y, x, -z))
    lathe(body, [[(0.17, 0.0), (0.17, 0.50)], [(0.17, 0.50), (0.36, 0.50)], [(0.36, 0.50), (0.36, 0.60)],
                 [(0.36, 0.60), (0.11, 0.60)], [(0.11, 0.60), (0.11, 0.40)]], 48, f)
# the stem (polished) and the yoke's posts
lathe(steel, [[(0.035, 0.55), (0.035, 1.18)], [(0.035, 1.18), (0.001, 1.20)]], 20, axis_y())
for x in (-0.17, 0.17):
    box(steel, (x - 0.03, 0.58, -0.03), (x + 0.03, 0.98, 0.03))
box(steel, (-0.20, 0.96, -0.045), (0.20, 1.02, 0.045))
# the handwheel (its own node, turned by the animation): rim, hub, spokes
def torus(m, R, r, seg, tube, frame):
    base = len(m.p)
    for i in range(seg + 1):
        a = 2 * math.pi * i / seg
        for j in range(tube + 1):
            b = 2 * math.pi * j / tube
            nx, ny, nz = math.cos(a) * math.cos(b), math.sin(b), math.sin(a) * math.cos(b)
            m.add(frame((R + r * math.cos(b)) * math.cos(a), r * math.sin(b), (R + r * math.cos(b)) * math.sin(a)),
                  (nx, ny, nz), (i / seg, j / tube))
    for i in range(seg):
        for j in range(tube):
            a = base + i * (tube + 1) + j; b = a + tube + 1
            m.ix += [a, b, a + 1, a + 1, b, b + 1]
torus(wheel, 0.30, 0.028, 64, 16, lambda x, y, z: (x, y, z))
lathe(wheel, [[(0.001, -0.04), (0.06, -0.04)], [(0.06, -0.04), (0.06, 0.04)], [(0.06, 0.04), (0.001, 0.04)]], 24, axis_y())
for k in range(5):
    a = 2 * math.pi * k / 5
    c, s = math.cos(a), math.sin(a)
    lathe(wheel, [[(0.016, 0.05), (0.016, 0.29)]], 10,
          lambda x, y, z, d=False, c=c, s=s: (c * y - s * z, x, s * y + c * z))   # the profile's axis outward
# bolts round each flange
for side in (-1, 1):
    for k in range(8):
        a = 2 * math.pi * (k + 0.5) / 8
        y, z = 0.29 * math.cos(a), 0.29 * math.sin(a)
        lathe(bolts, [[(0.025, 0), (0.025, 0.14)], [(0.025, 0.14), (0.001, 0.15)]], 6,
              lambda px, py, pz, d=False, y=y, z=z, side=side:
              ((side * py, px, pz) if d else (side * (py + 0.48), px + y, pz + z)))

# --- the file -----------------------------------------------------------
bin_ = bytearray()
views, accs = [], []

def put(data, target=None):
    while len(bin_) % 4: bin_.append(0)
    views.append({'buffer': 0, 'byteOffset': len(bin_), 'byteLength': len(data), **({'target': target} if target else {})})
    bin_.extend(data)
    return len(views) - 1

def acc(view, ctype, count, typ, lo=None, hi=None):
    a = {'bufferView': view, 'componentType': ctype, 'count': count, 'type': typ}
    if lo is not None: a['min'], a['max'] = lo, hi
    accs.append(a)
    return len(accs) - 1

def prim(m, mat):
    pv = put(b''.join(struct.pack('<3f', *p) for p in m.p), 34962)
    lo = [min(p[i] for p in m.p) for i in range(3)]; hi = [max(p[i] for p in m.p) for i in range(3)]
    nv = put(b''.join(struct.pack('<3f', *[c / (math.sqrt(sum(q * q for q in n)) or 1) for c in n]) for n in m.n), 34962)
    tv = put(b''.join(struct.pack('<2f', *t) for t in m.uv), 34962)
    iv = put(b''.join(struct.pack('<I', i) for i in m.ix), 34963)
    return {'attributes': {'POSITION': acc(pv, 5126, len(m.p), 'VEC3', lo, hi), 'NORMAL': acc(nv, 5126, len(m.n), 'VEC3'),
                           'TEXCOORD_0': acc(tv, 5126, len(m.uv), 'VEC2')},
            'indices': acc(iv, 5125, len(m.ix), 'SCALAR'), 'material': mat}

img = put(cast_iron())
materials = [
    {'name': 'painted cast iron', 'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicFactor': 0.0, 'roughnessFactor': 0.55}},
    {'name': 'polished steel', 'pbrMetallicRoughness': {'baseColorFactor': [0.92, 0.92, 0.9, 1], 'metallicFactor': 1.0, 'roughnessFactor': 0.18}},
    {'name': 'red handwheel', 'pbrMetallicRoughness': {'baseColorFactor': [0.72, 0.06, 0.04, 1], 'metallicFactor': 0.0, 'roughnessFactor': 0.35}},
    {'name': 'zinc bolts', 'pbrMetallicRoughness': {'baseColorFactor': [0.75, 0.76, 0.78, 1], 'metallicFactor': 1.0, 'roughnessFactor': 0.45}},
]
meshes = [{'primitives': [prim(body, 0)]}, {'primitives': [prim(steel, 1)]}, {'primitives': [prim(wheel, 2)]},
          {'primitives': [prim(bolts, 3)]}]
# the wheel turns a full turn every 4 seconds, about +y (keys each quarter)
times = [0, 1, 2, 3, 4]
rots = [(0, math.sin(-math.pi / 4 * k), 0, math.cos(-math.pi / 4 * k)) for k in range(5)]
tin = put(b''.join(struct.pack('<f', t) for t in times))
rin = put(b''.join(struct.pack('<4f', *q) for q in rots))
anim = {'name': 'turn', 'samplers': [{'input': acc(tin, 5126, 5, 'SCALAR', [0], [4]), 'output': acc(rin, 5126, 5, 'VEC4'),
                                      'interpolation': 'LINEAR'}],
        'channels': [{'sampler': 0, 'target': {'node': 3, 'path': 'rotation'}}]}
gltf = {
    'asset': {'version': '2.0', 'generator': 'brayer tools/make_glb.py'},
    'scene': 0, 'scenes': [{'nodes': [0]}],
    'nodes': [{'name': 'valve', 'children': [1, 2, 3, 4], 'translation': [0, 0.45, 0]},
              {'name': 'body', 'mesh': 0}, {'name': 'stem', 'mesh': 1},
              {'name': 'handwheel', 'mesh': 2, 'translation': [0, 1.10, 0]}, {'name': 'bolts', 'mesh': 3}],
    'meshes': meshes, 'materials': materials,
    'textures': [{'source': 0}], 'images': [{'bufferView': img, 'mimeType': 'image/png'}],
    'animations': [anim],
    'buffers': [{'byteLength': 0}], 'bufferViews': views, 'accessors': accs,
}
while len(bin_) % 4: bin_.append(0)
gltf['buffers'][0]['byteLength'] = len(bin_)
js = json.dumps(gltf, separators=(',', ':')).encode()
while len(js) % 4: js += b' '
glb = struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(bin_)) + struct.pack('<II', len(js), 0x4E4F534A) + js + \
      struct.pack('<II', len(bin_), 0x004E4942) + bytes(bin_)
os.makedirs(os.path.join(root, 'web', 'assets'), exist_ok=True)
open(os.path.join(root, 'web', 'assets', 'valve.glb'), 'wb').write(glb)
print('web/assets/valve.glb: %d bytes, %d triangles' % (len(glb), sum(len(m.ix) for m in (body, steel, wheel, bolts)) // 3))
