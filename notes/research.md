# Research notes

What the best renderers do, where they fall short for brayer's job (one
library for plant HMIs, CAD viewers and small games, on integrated GPUs),
and what brayer takes from each.

## Libraries and engines

**sokol_gfx** (single-header C). The model for style: a small 3D API over
GL, Metal, D3D11 and WebGPU, with fixed-size resource pools, handles of
`{uint32_t id}` and zero-initialized descriptor structs with documented
defaults. It is a graphics *API*, not a renderer: no scene, lighting,
shadows or materials, so every app rebuilds them. Brayer copies the pools,
handles and descriptor defaults, and is the renderer sokol leaves out.

**bgfx**. Portable submission layer with sort keys: every draw becomes a
64-bit key (view, program, depth) and the backend radix-sorts the keys. The
idea is sound and cheap; brayer sorts draws the same way. bgfx's weak point
is its shader toolchain (shaderc, its own dialect, offline compilation),
which makes small programs heavy to build.

**Filament**. The best documentation of a physically based renderer for
modest GPUs. Its choices are deliberate and measured on phones: forward
shading (MSAA works, transparency is easy, bandwidth is low), lights
assigned to "froxels" *on the CPU*, the standard model (GGX, height-
correlated Smith visibility, Schlick Fresnel, Lambert diffuse), a DFG
lookup table with multiple-scattering energy compensation, spherical
harmonics for diffuse image lighting, a prefiltered cubemap for specular,
specular occlusion from ambient occlusion, and parameters in perceptual
terms (roughness squared, reflectance remapped to f0). Brayer uses the
same model and the same equations, and checks them against a reference.
Filament's cost is its size (C++, a material compiler, matc and cmgen
tools, about 200k lines) and its material system needing offline
compilation.

**Raylib**. Superb ergonomics for beginners, but immediate mode with a
fixed-function feel: one draw call per model, no culling, basic lighting
left to examples. It shows that the simple case must be one or two calls.

**The Forge**. GPU-driven rendering on every API, visibility buffer,
triangle filtering by compute. Excellent on discrete GPUs and consoles;
the visibility buffer's material resolve pass and bindless requirement do
not pay off on a Vega 3 with few materials and little overdraw, and it is
far from a small library.

**Godot 4 and Bevy**. Both moved to render graphs and multiple renderers
(Godot: Forward+, Mobile, Compatibility). Godot's split is exactly the
composability problem seen from the inside: three renderers, each with its
own feature matrix. Bevy's render graph is general but its plugin
scheduling and ECS make the cost of a frame hard to see. Brayer instead
has one renderer whose passes are switched on by feature bits, so a lean
view and a rich view differ only in which passes exist.

**Unreal and Unity (URP/HDRP)**. Unity's Scriptable Render Pipeline split
proved that apps need different pipelines, and also that two pipelines
with incompatible materials split an ecosystem. Unreal's deferred renderer
with TAA is the high end: excellent at 60 fps on large GPUs, but TAA's
ghosting and softness are wrong for an HMI where text and thin lines on
equipment must stay crisp, and deferred shading costs bandwidth that an
integrated GPU sharing DDR4 with the CPU does not have.

**three.js and Babylon.js**. The best API ergonomics: a scene of objects
with position, rotation and scale; materials as parameter bags; one call
to render. Their weak points are per-object JavaScript overhead (one draw
per mesh, matrices recomputed every frame) and animation by rewriting
positions every frame from the app (the "flipbook" pattern brayer rules
out).

**Our Machinery's writings** (data-oriented engine design). Store state in
flat arrays indexed by handle; keep hot loops over dense arrays; make the
cost of every feature visible; keep the core small and add plugins
through narrow C interfaces. Brayer follows this: nodes are columns of
arrays, a frame is a few linear passes over them, and extension is through
hooks with C function pointers.

## Frame graphs

Frostbite's FrameGraph (O'Donnell, GDC 2017): each frame declares passes
and the resources they read and write; the graph culls passes nobody
reads, computes resource lifetimes, and aliases transient memory. The
lesson for brayer is the declaration and culling, not the generality: an
HMI view and a game view are the same graph with passes switched off, and
transient targets are pooled by format and size so they persist across
frames with no allocation.

## Lighting

**Clustered forward (Forward+)** keeps MSAA and transparency, and with
lights binned per cluster on the CPU (as Filament does) costs nothing on
the GPU beyond the shading itself. Deferred shading on an integrated GPU
writes and reads four or more full-screen targets per frame; at 1080p on
dual-channel DDR4 that bandwidth alone is a large fraction of a 16 ms
budget. Forward+ is the right default for this hardware.

**MSAA versus TAA on integrated GPUs.** 4x MSAA on a forward renderer
costs bandwidth for the multisampled target but no extra shading;
TAA costs a full-screen pass and history buffer and blurs or ghosts under
motion. For HMIs and CAD, thin geometry must not shimmer or smear.
Brayer uses MSAA for motion and adds *refinement*: when the picture stops
changing, it accumulates jittered frames into a supersampled image (as CAD
viewers and offline renderers do), then stops drawing entirely. Still
pictures converge to many samples per pixel; moving ones stay sharp.

**GPU-driven rendering and visibility buffers.** Multi-draw-indirect with
per-instance data in storage buffers removes per-object state changes:
brayer submits each pipeline's draws in one `glMultiDrawElementsIndirect`.
Compute culling and visibility buffers pay off with millions of instances
and heavy overdraw; neither is the case for the target scenes, and CPU
culling over dense arrays handles 100k nodes in well under a millisecond.

## Low-power and idle rendering

An HMI shows the same picture most of the time. The cheapest frame is the
one not drawn: the renderer must know when nothing has changed, and must
know *in advance* when something will (the next point where a motion
starts, ends, or needs drawing), so the host can sleep until then. This
requires that motion be data the engine evaluates (a speed, a target, a
duration), not positions the app pushes every frame. Brayer's motion
model, `br_update` and `br_wake`, are built for this: when nothing moves,
the cost of a frame is a version-number comparison and no GPU work.

## Shader portability

Shokado and Bento (alpha 0.1.0, about 2.4 MB of C) generate SPIR-V, DXIL,
AIR and GLSL from one IR. A test compile of a GGX fragment shader worked,
but the GLSL output marks every operation `precise` (which forbids fused
multiply-add and reordering), requires GLSL 4.50, and the library is
larger than brayer itself. Brayer therefore writes its shaders in a small
GLSL 4.50 subset and offers a source hook through which a host can
substitute or translate any shader (Bento output included). When a
Vulkan or Metal backend exists, Bento is the natural route to their
shader formats.

## Graphics API

Measured on the target hardware: Mesa 26 gives a GL 4.6 core context on
the Vega 3 (radeonsi) and on Intel UHD 620 (iris), headless through EGL
surfaceless. GL 4.5 brings direct state access, `glClipControl` (reversed
depth, needed for CAD scale ranges), multi-draw-indirect and compute. See
the header's "Graphics API" comment for the decision.
