#!/usr/bin/env python3
# Downloads what the examples use, into examples/assets/ and
# examples/third_party/ (neither is in git). Run once:
#
#   python3 examples/fetch_assets.py
#
# Everything fetched is CC0 (Poly Haven, https://polyhaven.com/license) or
# public domain / MIT (the stb headers); THIRD-PARTY.md lists each item.
# Files already present are kept, so the script can be run again to resume.
import json, os, sys, urllib.request

here = os.path.dirname(os.path.abspath(__file__))
assets = os.path.join(here, 'assets')
third = os.path.join(here, 'third_party')

# 4k: each is also the visible background (BR_SKY), drawn at the picture's
# own resolution: 4096 / 2pi = 652 texels a radian, against 935 pixels a
# radian on a 1080p screen at a 60 degree field (2k would be 326). On the
# GPU each takes 85 MiB with its mips while it is the environment.
HDRIS = [   # (name, resolution)
    ('spruit_sunrise', '4k'),            # still life: golden hour
    ('kiara_1_dawn', '4k'),              # still life: alternative light
    ('photo_studio_loft_hall', '4k'),    # showroom
    ('golden_bay', '4k'),                # night alley
    ('industrial_workshop_foundry', '4k'),   # plant
]
MODELS = [  # glTF, 1k textures
    # still life
    'brass_vase_03', 'ceramic_vase_02', 'antique_ceramic_vase_01', 'wooden_bowl_01', 'food_apple_01',
    'lemon', 'food_pomegranate_01', 'food_pears_asian_01', 'brass_candleholders', 'book_encyclopedia_set_01',
    'round_wooden_table_01',
    # showroom
    'bronze_ray_statue', 'vintage_microscope', 'Camera_01', 'brass_goblets',
    # night alley
    'barrel_stove', 'fire_hydrant', 'metal_trash_can', 'concrete_road_barrier', 'Barrel_01', 'WetFloorSign_01',
    # plant
    'power_box_01', 'Barrel_02', 'modular_industrial_pipes_01',
    # viewer (default model)
    'drill_press_01',
]
TEXTURES = [   # 1k: color, normals (OpenGL), and occlusion-roughness-metal
    'large_sandstone_blocks_01', 'clay_plaster', 'cobblestone_floor_08',
]
STB = [
    ('stb_image.h', 'https://raw.githubusercontent.com/nothings/stb/master/stb_image.h'),
    ('stb_truetype.h', 'https://raw.githubusercontent.com/nothings/stb/master/stb_truetype.h'),
]

def get(url, path):
    if os.path.exists(path) and os.path.getsize(path) > 0:
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    print('  ', os.path.relpath(path, here))
    req = urllib.request.Request(url, headers={'User-Agent': 'brayer-examples-fetch'})
    with urllib.request.urlopen(req, timeout=120) as r, open(path + '.part', 'wb') as f:
        f.write(r.read())
    os.replace(path + '.part', path)

def files(name):
    req = urllib.request.Request('https://api.polyhaven.com/files/' + name, headers={'User-Agent': 'brayer-examples-fetch'})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)

def main():
    print('stb headers')
    for name, url in STB:
        get(url, os.path.join(third, name))
    print('HDRIs (Poly Haven, CC0)')
    for name, res in HDRIS:
        f = files(name)
        path = os.path.join(assets, 'hdri', name + '.hdr')
        mark = path + '.res'   # the resolution fetched: a change fetches again
        if not os.path.exists(mark) or open(mark).read().strip() != res:
            if os.path.exists(path): os.remove(path)
        get(f['hdri'][res]['hdr']['url'], path)
        with open(mark, 'w') as m: m.write(res + '\n')
    print('models (Poly Haven, CC0)')
    for name in MODELS:
        f = files(name)
        g = f['gltf']['1k']['gltf']
        d = os.path.join(assets, 'models', name)
        get(g['url'], os.path.join(d, name + '.gltf'))
        for rel, inc in g.get('include', {}).items():
            get(inc['url'], os.path.join(d, rel))
    print('textures (Poly Haven, CC0)')
    for name in TEXTURES:
        f = files(name)
        d = os.path.join(assets, 'textures', name)
        for key, short in (('Diffuse', 'diff'), ('nor_gl', 'nor_gl'), ('arm', 'arm')):
            get(f[key]['1k']['jpg']['url'], os.path.join(d, '%s_%s_1k.jpg' % (name, short)))
    print('done')

if __name__ == '__main__':
    sys.exit(main())
