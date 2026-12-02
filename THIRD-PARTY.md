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

## Used during development, not distributed

Khronos glTF sample models (Box, BoxTextured, BoxAnimated, Duck,
WaterBottle, MetalRoughSpheres, CesiumMilkTruck) were loaded during
development to check the glTF loader. They are not in this repository,
and the fuzz corpus was rebuilt from brayer's own seeds
(`tools/seeds.py`) so that it holds none of their data.
