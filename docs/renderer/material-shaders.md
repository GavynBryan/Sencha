# Material shaders

A game gives a material its own look by registering a fragment shader, and a vertex shader
if it moves the mesh, not by writing render code. Every material that names the shader draws with it instead of
the built-in shading, through the same pipelines, sort and passes.

## Registering a shader

`Game::OnRegisterMaterialShaders(MaterialShaderCatalog&)` runs at startup, before
content loads, and Kyusu calls it when it loads a project's module. A
`MaterialShaderDesc` is a name and SPIR-V. Registration refuses, and the engine
logs, a duplicate name, words that are not SPIR-V, a shader that reads an input its
vertex stage does not write, and push constants past the mesh block.

Compile with `sencha_compile_shader`, as for [post effects](post-effects.md):

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mesh_view.glsli"
#include "mesh_material.glsli"

layout(location = 0) out vec4 outColor;

void main()
{
    vec4 base = SampleBaseColor();
    float seconds = frame.ViewPositionTime.w;
    outColor = MeshOutput(base.rgb, pushData.Params[0].rgb * seconds, base.a);
}
```

## The interface

| What | Where |
|---|---|
| World position, normal, tangent, UV0 | the inputs `mesh_material.glsli` declares |
| Camera position and time | `frame.ViewPositionTime`: simulation seconds in a game, which stand still while it is paused; the editor's clock in a viewport |
| A world position's place in clip space | `frame.EyeRelativeViewProjection * vec4(p - frame.ViewPositionTime.xyz, 1.0)`; the block holds no matrix that takes `p` itself ([shaders.md](shaders.md#projecting-from-the-eye)) |
| The material's factors and four texture slots | `pushData`, with `SampleBaseColor`, `ResolveEmission` and the other samplers |
| The [tint](mesh-tints.md) the mesh wears | in `SampleBaseColor` and `ResolveEmission` already; a shader with colours of its own passes them through `TintedSurface` and `TintedEmission` |
| How far a [sweep](mesh-sweeps.md) of the mesh has gone, and from where | `MeshSweep()`, for a shader registered with `ReadsSweep`, which gives up the second row of its `shader_params` for it |
| Two `vec4`s that mean whatever the shader says | `pushData.Params`, from the material's `shader_params` |
| The room, in a reflection volume | `ReflectRoom(worldPos, direction, roughness)` in `reflection_sampling.glsli`, with its `Weight`, 0 outside every volume; `RoomReflectance` for how much of it a surface shows ([reflections.md](reflections.md#what-a-surface-shows-of-it)) |
| How far the opaque scene lies behind a blended pixel | `MetresToSceneBehind()` in `scene_behind.glsli`, for a shader registered with `SceneReads::Depth`. 10 km where the view has no depth to sample, as in a linked view |
| What the opaque scene looks like at another pixel of the view | `SceneColorAt(pixel)` there, for a shader registered with `SceneReads::Color`, and only where `HasSceneColor()`: never in a linked view or an editor one |
| Lit, masked, blended and decal variants | the `MATERIAL_UNLIT`, `MATERIAL_ALPHA_MASK` and `MATERIAL_COMPOSITE` constants |

Write the colour through `MeshOutput`: it premultiplies when the material blends, so
glass's emission is not dimmed by its coverage and a decal's is, and it cuts a link's opening out of a wall, which a
shader that does not call it would draw over the opening. The depth, shadow, outline and debug passes draw a
material shader's surfaces with their own shaders.

`Reads` on the `MaterialShaderDesc` (`graphics/SceneReads.h`) asks for the scene's depth, its colour or both while a
blended material that names the shader is in view. Either costs that frame a second scope over the scene, and the
colour a copy of it ([frame.md](frame.md#scene-post-and-output)).

### What a surface mirrors on screen

A blended surface that mirrors the scene on screen brings a second fragment stage, `MirroredFragmentSpirv`, which draws
what it mirrors beforehand, at half the size. Searching the scene in the surface's own shader made the fluid's too large
for an Intel GPU to run on 16 pixels at once ([below](#what-is-held-through-the-lights)). The stage has the surface's inputs and vertex
stage, writes the light with `MirroredOutput`, and discards what the scene hides, since no depth is tested. The surface reads it with
`MirroredHere()`, whose alpha is 0 where nothing was drawn, where `REFLECTION_SOURCE` is `REFLECTS_MIRRORED_IMAGE`, and must
do without it elsewhere: a linked view, an editor one and one without perspective have no such image. Where there
is one, `ReflectRoom` finds nothing in the surface's own shader, `StandardLighting`'s call included: the stage looks the room up. Both functions are in
`scene_reflection.glsli`. `sencha_fluid_mirrored.frag.glsl` is one.

An opaque surface brings `PolishedFragmentSpirv` for the same. It is drawn over the surface at full size and added to it, so it
writes `PolishedOutput` of the `LitSurface` that its first stage gave `StandardLighting`, and discards what that one does of
its own accord; `PolishedOutput` leaves openings out, as `MeshOutput` does.
Without it the surface shows the room's picture alone. `mesh_polished.frag.glsl` is the built-in shading's. A
polished stage needs nothing in `Reads`: having one is what asks for the scene, while such a surface is in view.

### The built-in lighting

A shader that only decides what a surface is like leaves the lights to the engine: it fills in a `LitSurface` and calls
`StandardLighting`, which is what a material without a shader draws with. It takes these includes in this order:

```glsl
#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "reflection_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "standard_lighting.glsli"
```

A material shader has no variant that draws light carried through links.

### Moving the mesh

A shader may bring a vertex stage, which includes `mesh_vertex.glsli` and calls `WriteMeshVertex` with where in the
world it puts each vertex. That passes on all the fragment stage's inputs; its own start at location 7. It reads the
view block, `pushData` and textures too (`mesh_material_values.glsli`), and samples with `textureLod`.

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "mesh_vertex.glsli"
#include "mesh_material_values.glsli"

void main()
{
    vec4 world = InstanceWorld() * vec4(inPosition, 1.0);
    world.y += pushData.Params[0].x * sin(world.x + frame.ViewPositionTime.w);
    WriteMeshVertex(world);
}
```

It is compiled twice, as it is for `VertexSpirv` and with `MESH_CLIP_DISTANCE` defined for
`VertexClipDistanceSpirv`, which draws a mesh that stands half through a link. Registration refuses one without the
other. A mesh is culled by its own bounds, so what moves it must stay in them: those of a `.smesh` may be wider
than its vertices (`MeshSerializer`). Its shadow and its outline stay where the mesh is, and only a mesh of enough
vertices can bend.

### What is held through the lights

On an Intel GPU a shader runs on 16 pixels at once when its values fit the registers and on 8 when they
do not, with nothing said. The loop over the lights is where most is held. A shader that finishes what needs
no light before that loop holds less: ordering `sencha.fluid_surface` so took it from 2.49 to 1.72 ms with the
same picture. Where what is shown is a plain sum over the lights, work out beforehand how much of each kind of
light is shown and add every light straight to the colour, so that the loop holds one colour and not one for each
kind. Most of what a light costs can be deciding that it adds nothing, so decide it first, by the cheapest test that
never rejects a light whose part could be seen. `INTEL_DEBUG=fs` with `MESA_SHADER_CACHE_DISABLE=true` prints the
widths a shader compiled at.

## The engine's own

`RegisterEngineMaterialShaders` puts these in every catalog before a game adds to it:

| Name | Draws |
|---|---|
| `sencha.fluid_surface` | a fluid's surface ([fluid-volumes.md](../physics/fluid-volumes.md#how-it-looks)) |

## Authoring

```json
{ "version": 2, "shader": "game.surface", "shader_params": [[0.2, 0.6, 1.0, 4.0], [1, 0, 0, 0]] }
```

Any texture slot may name a target texture, `"emissive_texture": "target:NAME"`, whose
pixels something draws at runtime: a document on a screen
([resources.md](resources.md#target-textures)). The shader samples it like any other
slot.

A material resolves the name when it loads. A name nothing registered logs a warning
and draws with the built-in shading, as does a shader whose pipelines fail to build.

A material's pipeline is built in the first frame drawn after it loads, whether or not anything in view uses it, so
load it before it is needed. One whose shader reads the mirrored image, and a surface drawn in part, build theirs when
first drawn.

## Not implemented

The shadow and outline of a mesh where its shader moved it
([deferred.md](../deferred.md), "Shadows and outlines of a mesh its shader moves").

Shader hot reload: rebuild the game and reload the module. Editing a material's
values reloads live.
