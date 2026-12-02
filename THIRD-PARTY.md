# Third-party material

Brayer is under the Unlicense (`LICENSE`), with one exception: the
inflate in the hosted layer. Everything else in this repository (code,
shaders, test scenes, golden images, fuzz seeds and corpus) was written or
generated for brayer.

## Code derived from third-party code

**Inflate** (`br__inf` through `br__inflate`, in the hosted layer of
`brayer.h`).

- Origin: `puff.c` version 2.3 by Mark Adler, distributed with zlib.
- License: the zlib license, which is permissive and compatible with
  distributing brayer under any terms.
- What it requires, and where it is done:
  - keep the notice in source distributions: it is in `brayer.h`, above
    the code;
  - mark the source as altered: done in the same comment;
  - do not claim it as original: the comment and this file say whose it
    is;
  - an acknowledgment in documentation is appreciated: this file.

Only the hosted layer (`BRAYER_HOSTED`) contains it. A build without the
hosted layer is entirely under the Unlicense.

## Methods implemented from publications

The code follows published methods and copies no code from them:

- **Shading model** (GGX, height-correlated Smith visibility, Schlick
  Fresnel, Lambert diffuse, multiple-scattering compensation, the DFG
  table): Romain Guy and Mathias Agopian, "Physically Based Rendering in
  Filament", Google.
- **Split-sum image lighting, filtered importance sampling**: Brian Karis,
  "Real Shading in Unreal Engine 4", SIGGRAPH 2013.
- **Spherical harmonics irradiance**: Ramamoorthi and Hanrahan, "An
  Efficient Representation for Irradiance Environment Maps", 2001.
- **Specular occlusion**: Lagarde and de Rousiers, "Moving Frostbite to
  PBR", 2014.
- **PBR Neutral tone mapping**: the Khronos Group's PBR Neutral
  specification.
- **ACES filmic approximation**: Krzysztof Narkowicz, "ACES Filmic Tone
  Mapping Curve", 2016.
- **Shadow filtering** (a 5x5 tent in 9 taps): Ignacio Castano, "Shadow
  Mapping Summary", 2013.
- **Interleaved gradient noise and the bloom downsample filter**: Jorge
  Jimenez, "Next Generation Post Processing in Call of Duty: Advanced
  Warfare", SIGGRAPH 2014.
- **Clustered lighting on the CPU**: Olsson, Billeter and Assarsson,
  "Clustered Deferred and Forward Shading", 2012, and Filament's froxels.
- **Formats**: RFC 1950 and 1951 (zlib, deflate), the W3C PNG
  specification, the Khronos glTF 2.0 specification.

## Fetched by the examples, not in this repository

`examples/fetch_assets.py` downloads these into `examples/assets/` and
`examples/third_party/` (both ignored by git). Pictures and videos in
`docs/gallery/` are renders of them.

**Poly Haven assets**, all CC0 (public domain dedication,
https://polyhaven.com/license): no attribution is required; it is given
here anyway.

HDRIs:

- `spruit_sunrise`: https://polyhaven.com/a/spruit_sunrise
- `kiara_1_dawn`: https://polyhaven.com/a/kiara_1_dawn
- `photo_studio_loft_hall`: https://polyhaven.com/a/photo_studio_loft_hall
- `golden_bay`: https://polyhaven.com/a/golden_bay
- `industrial_workshop_foundry`: https://polyhaven.com/a/industrial_workshop_foundry

Models (glTF, 1k textures):

- `brass_vase_03`: https://polyhaven.com/a/brass_vase_03
- `ceramic_vase_02`: https://polyhaven.com/a/ceramic_vase_02
- `antique_ceramic_vase_01`: https://polyhaven.com/a/antique_ceramic_vase_01
- `wooden_bowl_01`: https://polyhaven.com/a/wooden_bowl_01
- `food_apple_01`: https://polyhaven.com/a/food_apple_01
- `lemon`: https://polyhaven.com/a/lemon
- `food_pomegranate_01`: https://polyhaven.com/a/food_pomegranate_01
- `food_pears_asian_01`: https://polyhaven.com/a/food_pears_asian_01
- `brass_candleholders`: https://polyhaven.com/a/brass_candleholders
- `book_encyclopedia_set_01`: https://polyhaven.com/a/book_encyclopedia_set_01
- `WoodenTable_02`: https://polyhaven.com/a/WoodenTable_02
- `dining_table`: https://polyhaven.com/a/dining_table
- `round_wooden_table_01`: https://polyhaven.com/a/round_wooden_table_01
- `bronze_ray_statue`: https://polyhaven.com/a/bronze_ray_statue
- `vintage_microscope`: https://polyhaven.com/a/vintage_microscope
- `Camera_01`: https://polyhaven.com/a/Camera_01
- `brass_goblets`: https://polyhaven.com/a/brass_goblets
- `barrel_stove`: https://polyhaven.com/a/barrel_stove
- `fire_hydrant`: https://polyhaven.com/a/fire_hydrant
- `metal_trash_can`: https://polyhaven.com/a/metal_trash_can
- `concrete_road_barrier`: https://polyhaven.com/a/concrete_road_barrier
- `Barrel_01`: https://polyhaven.com/a/Barrel_01
- `WetFloorSign_01`: https://polyhaven.com/a/WetFloorSign_01
- `power_box_01`: https://polyhaven.com/a/power_box_01
- `Barrel_02`: https://polyhaven.com/a/Barrel_02
- `modular_industrial_pipes_01`: https://polyhaven.com/a/modular_industrial_pipes_01
- `drill_press_01`: https://polyhaven.com/a/drill_press_01

Textures (1k: color, normals, occlusion-roughness-metal):

- `large_sandstone_blocks_01`: https://polyhaven.com/a/large_sandstone_blocks_01
- `clay_plaster`: https://polyhaven.com/a/clay_plaster
- `rough_linen`: https://polyhaven.com/a/rough_linen
- `concrete_tiles`: https://polyhaven.com/a/concrete_tiles
- `cobblestone_floor_08`: https://polyhaven.com/a/cobblestone_floor_08

**stb_image.h and stb_truetype.h** by Sean Barrett
(https://github.com/nothings/stb): dual-licensed, public domain or MIT, at
the user's choice. Fetched from the repository's master branch; the
examples use them to decode JPEG and PNG and to rasterize a font.

**Font**: the examples draw text with a sans-serif font found on the
system through fontconfig (`fc-match`); none is distributed.

## Used during development, not distributed

Khronos glTF sample models (Box, BoxTextured, BoxAnimated, Duck,
WaterBottle, MetalRoughSpheres, CesiumMilkTruck) were loaded during
development to check the glTF loader. They are not in this repository,
and the fuzz corpus was rebuilt from brayer's own seeds
(`tools/seeds.py`) so that it holds none of their data.
