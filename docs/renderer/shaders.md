# Shaders

## Inventory

All engine GLSL lives in `engine/shaders`. There is no runtime shader
directory: engine shaders are compiled at build time and baked into the binary.

| File | Kind | Compiled into |
|---|---|---|
| `mesh_forward.vert.glsl` | vertex | `kMeshForwardVertSpv` |
| `mesh_forward.frag.glsl` | fragment | `kMeshForwardFragSpv` |
| `outline_mask.vert.glsl` | vertex | `kOutlineMaskVertSpv` |
| `mesh_debug_view.frag.glsl` | fragment | `kMeshDebugViewFragSpv`, only when `SENCHA_ENABLE_RENDER_PROFILING` |
| `shadow_depth.vert.glsl` | vertex | `kShadowDepthVertSpv` |
| `shadow_depth.frag.glsl` | fragment | `kShadowDepthFragSpv` (empty body; depth only) |
| `sky_gradient.vert.glsl` | vertex | `kSkyGradientVertSpv` (full-screen triangle, no vertex buffer) |
| `sky_gradient.frag.glsl` | fragment | `kSkyGradientFragSpv` |
| `fullscreen.vert.glsl` | vertex | `kFullscreenVertSpv`, the bufferless triangle of every `FullscreenPass`, and of a `BufferlessPass` that brings no vertex shader |
| `output_present.frag.glsl` | fragment | `kOutputPresentFragSpv`, the present draw |
| `outline_composite.frag.glsl` | fragment | `kOutlineCompositeFragSpv`, the outline drawn over the presented frame |
| `fluid_ripple_mask.vert.glsl`, `.frag.glsl` | vertex, fragment | `kFluidRippleMaskVertSpv`, `kFluidRippleMaskFragSpv`, where a `FluidRippleMap` has water |
| `fluid_ripple_step.frag.glsl`, `fluid_ripple_dip.frag.glsl` | fragment | `kFluidRippleStepFragSpv`, `kFluidRippleDipFragSpv`, one step of the waves on fluids and one push on them |
| `fluid_ripple_map.frag.glsl` | fragment | `kFluidRippleMapFragSpv`, how those waves lean and lift a surface |
| `skin_pose.comp.glsl` | compute | `kSkinPoseCompSpv`, the posed vertices of one skinned mesh |
| `reflection_blur.comp.glsl` | compute | `kReflectionBlurCompSpv`, one level of a room's picture ([reflections.md](reflections.md#the-blur)) |
| `mesh_view.glsli` | include | frame UBO block and its structs |
| `clip_depth.glsli` | include | the depth convention ([depth.md](depth.md)) |
| `fullscreen_triangle.glsli` | include | one triangle over the target at the far plane, from no vertex buffer |
| `eye_relative_position.glsli` | include | the clip position of every pass that depth tests against the scene ([below](#projecting-from-the-eye)) |
| `mesh_position.glsli` | include | that position for a mesh vertex, for the forward pass and the outline mask |
| `mesh_instance.glsli` | include | per-instance attributes, the instance world matrix and the clip distance a clipped variant writes |
| `mesh_clip_fragment.glsli` | include | the fragment discard of the discard clip variant; empty otherwise |
| `mesh_material.glsli` | include | fragment inputs, what is sampled of the material, the mesh's output |
| `mesh_material_values.glsli` | include | push constants and the bindless textures they name, for either stage |
| `mesh_vertex.glsli` | include | a mesh's vertex stage but for where the vertex goes, for one that moves it ([material-shaders.md](material-shaders.md#moving-the-mesh)) |
| `fluid_ripple_state.glsli` | include | the waves on fluids as they are kept between steps, and where there is water |
| `fluid_surface.glsli`, `fluid_ripples.glsli` | include | what a fluid's surface reads of its material, and of the waves on it, in either stage |
| `light_reach.glsli` | include | what of a light or light image reaches a point: the tests every light loop shares, falloff and cone |
| `lighting.glsli` | include | direct-light terms and shadow visibility composition |
| `standard_lighting.glsli` | include | the built-in shading of a lit surface, given what the surface is like ([material-shaders.md](material-shaders.md#the-built-in-lighting)) |
| `specular_lobe.glsli` | include | how sharp a surface's highlight is for its roughness, for the lights and the reflections |
| `scene_depth.glsli` | include | how far behind a blended fragment the opaque scene lies |
| `scene_behind.glsli` | include | that along the eye's ray, and the scene's colour, for a material shader |
| `scene_reflection.glsli` | include | the scene on screen along a mirrored ray, for a material shader's mirrored or polished stage, and what the mirrored one drew |
| `polished_surface.glsli` | include | what a polished stage adds to a smooth opaque surface |
| `mesh_polished.frag.glsl` | frag | that stage, for a material without a shader of its own |
| `shadow_sampling.glsli` | include | spot and point shadow filters |
| `probe_sampling.glsli` | include | probe volume selection and SH evaluation |
| `reflection_sampling.glsli` | include | which reflection volume holds a point, and what a surface there shows of its picture |
| `tonemap.glsli` | include | exposure and the shoulder curve, included only by `output_present.frag` |
| `display_encode.glsli` | include | the sRGB encode for a target the hardware does not encode |

Editor shaders live under `editor/common/shaders`, `editor/level_editor/shaders` and
`editor/material_editor/shaders` with their own pipelines. They are built the same way and may
include the engine's `.glsli` files.

## Include topology

```mermaid
graph TD
  frag[mesh_forward.frag.glsl] --> frame[mesh_view.glsli]
  frag --> shadow[shadow_sampling.glsli]
  frag --> probe[probe_sampling.glsli]
  frag --> mat[mesh_material.glsli]
  frag --> light[lighting.glsli]
  frag --> std[standard_lighting.glsli]
  std -.calls.-> light
  std -.calls.-> probe
  std -.calls.-> refl
  dbg[mesh_debug_view.frag.glsl] --> frame
  dbg --> shadow
  dbg --> mat
  dbg --> light
  vert[mesh_forward.vert.glsl] --> mv[mesh_vertex.glsli]
  mv --> frame
  mv --> pos[mesh_position.glsli]
  mat --> val[mesh_material_values.glsli]
  fv[sencha_fluid_surface.vert.glsl] --> mv
  fv --> fsv[fluid_surface.glsli]
  fv --> fr[fluid_ripples.glsli]
  fsv --> val
  fr --> val
  pos --> inst[mesh_instance.glsli]
  pos --> eye[eye_relative_position.glsli]
  lv[linked_view_surface.vert.glsl] --> eye
  pq[particle_billboard.vert.glsl] --> eye
  pq --> frame
  pq --> reach[light_reach.glsli]
  light --> reach
  light --> lobe[specular_lobe.glsli]
  blur[reflection_blur.comp.glsl] --> lobe
  frag --> refl[reflection_sampling.glsli]
  dbg --> refl
  refl -.reads.-> frame
  pf[particle_billboard.frag.glsl] --> frame
  pf --> sd[scene_depth.glsli]
  sd --> depth
  pm[particle_mesh.vert.glsl] --> eye
  eye --> depth[clip_depth.glsli]
  shadow --> depth
  comp --> depth
  full[fullscreen_triangle.glsli] --> depth
  fs[fullscreen, sky_gradient .vert.glsl] --> full
  col[colored.vert.glsl, colored_instanced.vert.glsl] --> eye
  ed[editor_wideline, editor_solid, grid .vert.glsl] --> eye
  mask[outline_mask.vert.glsl] --> frame
  mask --> pos
  sdv[shadow_depth.vert.glsl] --> inst
  frag --> clipf[mesh_clip_fragment.glsli]
  dbg --> clipf
  out[output_present.frag.glsl] --> tone[tonemap.glsli]
  out --> enc[display_encode.glsli]
  comp[outline_composite.frag.glsl] --> enc
  shadow -.reads.-> frame
  probe -.reads.-> frame
  light -.reads.-> mat
```

`tonemap.glsli` is the exception to the pattern below: it declares no descriptors
and reads no globals, taking exposure and knee as arguments.

Include order is load bearing and not defensive: the `.glsli` files declare no
include guards and assume their dependencies are already in scope.
`shadow_sampling.glsli` reads `frame.SpotShadows`, `probe_sampling.glsli` reads
`frame.ProbeVolumes` and the `MAX_*` constants, and `lighting.glsli` reads
`pushData.ReceiveShadows` and `pushData.SpecularIntensity`; `standard_lighting.glsli` calls them all. Keep the order used
by `mesh_forward.frag.glsl`.

`mesh_debug_view.frag.glsl` defines `SENCHA_DEBUG_VIEWS` before including
`shadow_sampling.glsli`, which is what pulls in the raw (nearest,
non-comparison) samplers at set 2 bindings 4 and 5. The production shader never
sees those bindings, and shipping layouts stop at binding 3.

## Projecting from the eye

Every vertex shader whose depth is tested against the scene projects a position measured
from the eye: `WorldClipPosition(M, eye, world)` in `eye_relative_position.glsli` is
`M * vec4(world - eye, 1)`. `MakeEyeRelativeViewProjection(camera)`
(`render/EyeRelativeViewProjection.h`) returns `M` transposed for upload and the eye as a
`Vec4`, both from the one `CameraRenderData`. `M` is the projection times the view's rotation:
the eye is where the view stands, so nothing of its position is left to round.

**Why.** The product `ViewProjection * vec4(world, 1)` sums terms as large as the world
coordinates that cancel down to the distance from the eye. In 32 bits each clip component is
then wrong by about the coordinate times 2^-24, by a different amount at every vertex, so two
coplanar primitives with different vertices land on different depths: at 212 m a wall covered
half of an aperture set flat on it. Measured from the eye the terms are as small as the distance
to what is drawn, and the error is a few parts in 2^24 of them
(`EyeRelativeViewProjection.CoplanarTrianglesKeepOneDepthAtEveryDistanceFromTheOrigin`,
under 2 steps at 0, 50, 212 and 1000 m over its eyes; measured at 1.5 to 1.7).

**Agreement.** Every pass takes `M` and the eye it subtracts from one
`MakeEyeRelativeViewProjection(camera)` call, so they cannot disagree.
`CameraRenderData::Position` must be where `View` stands, shake included: the scene is drawn
from there.

The include makes `gl_Position` invariant, which a pass testing for equal depth over the same
vertices (the outline mask) needs, and the subtraction `precise`, so a compiler cannot
distribute the matrix over it.

**What still limits it.** The world position itself is a 32-bit float before the eye is
subtracted: the sum in a model matrix, or in an aperture's corner, rounds to the nearest
float. Floats are 15 micrometres apart between 128 and 256 m from the origin, so the worst error
there is 8 micrometres, and 61 apart between 512 and 1024 m, so 30. A vertex on a plane floats
hold exactly (an axis-aligned wall, cooked brushes on the grid) loses nothing. What is laid flat on
a tilted one ties with it to within a few of those spacings. A link's opening has the wall cut
away under it, by a slab that allows for them
([linked-views.md](linked-views.md#the-wall-an-opening-lies-on)).

**Who uses it.** `mesh_forward` and `outline_mask` (through `mesh_position.glsli`),
`linked_view_surface`, `particle_billboard`, `particle_mesh`, `colored`, `colored_instanced`,
`editor_wideline` and `editor_solid`. The editor grid's push constants are full (128 bytes), so
`GpuGridRenderer` subtracts the eye on the CPU from the grid's origin and from the plane it draws
on, and the shader builds its square under the eye and calls `ClipPositionFromEye`. Shadow depth
keeps its own matrices, which no other pass shares, in world positions
([shadows.md](shadows.md#far-from-the-origin) measures what that costs far out). The sky,
full-screen and UI passes project no world position.

The cost is one three-component subtraction per vertex, and one matrix product per view or
draw on the CPU to build `M`.

## Build pipeline

Offline, through CMake. Nothing compiles GLSL at runtime unless
`SENCHA_ENABLE_HOT_RELOAD` is on.

```
engine/shaders/foo.frag.glsl
  -> sencha_compile_shader   (glslc, -fshader-stage=frag --target-env=vulkan1.3 -O, -MD depfile)
  -> ${CMAKE_CURRENT_BINARY_DIR}/shaders/foo.frag.glsl.spv
  -> sencha_embed_spirv      (cmake -P EmbedSpirv.cmake)
  -> ${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/kFooFragSpv.h
  -> #include <shaders/kFooFragSpv.h>
  -> Shaders->CreateModuleFromSpirv(kFooFragSpv, kFooFragSpvWordCount, "name")
```

`cmake/SenchaShaders.cmake` provides `sencha_compile_shader`,
`sencha_embed_spirv`, and `sencha_embed_text`. Wiring for the engine's
shaders is in `engine/CMakeLists.txt`.
`sencha_compile_shader(... VARIANT <name> DEFINES ...)` compiles the same source
again under extra defines; the mesh forward, outline mask and shadow depth shaders
are compiled that way into the clip variants of
[straddling-meshes.md](straddling-meshes.md#clip-method), embedded as
`k<Name>ClipDistanceSpv` (vertex shaders) and `k<Name>ClipDiscardSpv`. The mesh forward
and debug-view fragment shaders are also compiled under `MESH_LIGHT_IMAGES` into
`k<Name>LightImagesSpv` and `k<Name>LightImagesClipDiscardSpv`, the variants a view with
light images draws with ([linked-lights.md](linked-lights.md#cost)).

glslc is invoked with `-MD -MF` and CMake consumes the depfile, so touching a
`.glsli` rebuilds only the shaders that include it, not the engine.

The generated header exposes a `constexpr uint32_t[]` plus a `WordCount`
constant. Module creation is therefore file-IO free, compiler-dependency free,
and costs nothing at startup beyond `vkCreateShaderModule`.

## Descriptor and interface contract

Every engine shader binds the same three sets. See
[vulkan-backend.md](vulkan-backend.md#descriptor-sets) for the full table.

```glsl
layout(set = 0, binding = 0) uniform MeshView { ... } frame;          // dynamic UBO
layout(set = 1, binding = 0) uniform sampler2D BindlessTextures[1024]; // material textures
layout(set = 2, binding = 0) uniform sampler2DShadow        SpotShadowAtlas;
layout(set = 2, binding = 1) uniform samplerCubeArrayShadow PointShadowCubes;
layout(set = 2, binding = 2) uniform sampler3D ProbeVolumes[8 * 3];
layout(push_constant) uniform MeshPush { ... } pushData;               // 124 bytes, either stage
```

Vertex attribute locations are shared between the forward and shadow vertex
shaders so the instance-matrix convention cannot drift: locations 3 to 6 are
always the four rows of the per-instance world matrix, whatever else a shader
declares.

The push block lives in one GLSL place: `mesh_material.glsli`, which both
fragment shaders include. The vertex shader carried a byte-identical copy for
years without reading a field of it, and the copy drifted -- stale names over
the right offsets -- so it was deleted and the push range narrowed to the
fragment stage. A vertex-stage consumer must widen the range in
`MeshForwardPass::Setup` and the `vkCmdPushConstants` flags together, which is
what makes a second silent copy impossible rather than merely discouraged.

## Specialization constants

`MATERIAL_UNLIT` (`constant_id = 0`) and `MATERIAL_ALPHA_MASK` (`constant_id = 1`),
both bool, and `MATERIAL_COMPOSITE` (`constant_id = 2`), an int, are declared once in
`mesh_material.glsli` for every shader that includes it, with `MESH_DRAWN_IN_PART`
(`constant_id = 3`), true in the drawn-in-part family: it compiles in the test against
the openings a draw is cut at, so an ordinary draw has no discard and keeps early
depth rejection. `REFLECTION_SOURCE` (`constant_id = 4`), an int in `reflection_sampling.glsli`, says where a surface gets
what it reflects: nowhere, for a view with no reflection volume, the rooms' pictures, or the mirrored image. The two are the parts of
`MeshDrawVariant` that share a module. `MATERIAL_COMPOSITE` says how a colour meets what is under it: opaque,
blended or decal (`MaterialComposite` in `MeshForwardPass.h`). `MeshOutput` there is the
one place a mesh fragment's colour is assembled: the clipped variant is cut there, a
blended colour is written premultiplied, so emission adds at full strength whatever the
coverage, and a decal's alpha scales its emission too. The pipeline cache hashes fragment
specialization constants as part of the pipeline
desc, so the eight opaque variants are distinct `VkPipeline` objects sharing
two `VkShaderModule` objects.

Use a specialization constant, not a uniform branch, when the value is constant
for the whole draw and there are few enough combinations to enumerate. Use a
push constant when it varies per draw. Use the frame UBO when it varies per
frame.

## Keeping CPU and GPU structs in sync

There is no reflection step. Three mechanisms hold the contract:

1. **`static_assert` walls.** `engine/src/render/pass/MeshForwardPass.cpp` asserts the
   offset of every field of `MeshPushConstants`, `MeshInstanceData`,
   `MeshViewUniforms`, `GpuSpotShadow`, `GpuPointShadow`, and `GpuLight`, plus
   the total size of each. Adding a field in the wrong place fails the build.
2. **Hand-mirrored caps.** `engine/shaders/mesh_view.glsli` opens with
   `MAX_LIGHTS`, `MAX_LIGHT_IMAGES`, `MAX_SPOT_SHADOWS`, `MAX_POINT_SHADOWS`,
   `MAX_PROBE_VOLUMES`, `MAX_REFLECTION_VOLUMES`, `REFLECTION_CUBE_LEVELS`, and `PROBE_VOLUME_CHANNELS`, with a comment pointing at the C++ header. These
   are not generated; changing one side without the other produces a silently
   wrong UBO.
3. **`std140` discipline.** The frame block is a plain uniform block, so it obeys
   std140: `vec3` occupies 16 bytes, arrays of scalars are padded to 16, and
   struct members align to their largest member. The C++ side matches that by
   hand with explicit `Pad` members, which is why `MeshViewUniforms` has
   `ShadowPad1`, `ProbePad0`, `DebugViewPad0`, and so on.

The matrix convention: `Mat4` is row-major on the CPU and every upload
transposes (`MakeEyeRelativeViewProjection(camera)` does, `item.WorldMatrix.Transposed()`),
so GLSL sees column-major matrices and `M * v` works as written.

## Hot reload

Under `SENCHA_ENABLE_HOT_RELOAD` (OFF in release), `VulkanShaderCache` gains
`LoadFromFile` (compiles GLSL through glslang, caches a `.spv` side-car
invalidated by mtime) and `CompileFromSource`. glslang targets Vulkan 1.3 and
SPIR-V 1.6, matching the offline glslc target.

Replacing a module does **not** invalidate pipelines. `VulkanPipelineCache` keys
on the `ShaderHandle`, so a reloaded module produces a new handle and the next
`GetGraphicsPipeline` call with the new desc creates a new pipeline; entries
referencing the old handle stay until the cache is destroyed. Any caller
implementing live reload has to re-run its `EnsurePipelines` equivalent with the
new handles.

## Debug-view shader

`mesh_debug_view.frag.glsl` implements fourteen channels selected by
`frame.DebugView` (see [instrumentation.md](instrumentation.md#debug-views)).
It is a separate shader on purpose: the production fragment shader contains no
debug branch, and the whole debug pipeline family is excluded from the build
when render profiling is off.

## Adding a shader

See [extending.md](extending.md#add-an-engine-shader).
