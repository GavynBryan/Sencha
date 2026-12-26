# Baked Lighting

Three baked products, all zone-scoped, all streamed with the zone that owns
them, all sampled by the same forward fragment shader.

| Product | Storage | Vulkan format | Sampled through | Modulates |
|---|---|---|---|---|
| Static direct diffuse | per-zone lightmap atlas | `E5B9G9R9_UFLOAT_PACK32` (RGB9E5) | bindless set 1, by push-constant index | added after the light loop, diffuse only |
| Ambient occlusion | per-zone plane sharing the atlas parameterization | `R8_UNORM` | bindless set 1, by push-constant index | the ambient term only |
| Irradiance | per-zone L1 SH probe volumes | `R16G16B16A16_SFLOAT` 3D, three per volume | set 2 binding 2, by frame-UBO header | replaces hemispheric ambient where a volume covers |

The bake itself lives in the cook (`cook/src/assets/cook`, `level/src/cook`), and its
settings in the project's cook profiles (`docs/editor/level-design.md`, "Cook
profiles"): `Probe.MaxRayDistance` below is a profile's Probe reach. This document
covers what the renderer consumes, and how baked light crosses static links
("Light through links").

## Baked static direct

A light authored `LightBakeContribution::Direct` has its diffuse contribution
baked into the zone's lightmap atlas, and at runtime stays in the forward set
**flagged baked** (`kGpuLightBakedBit` in `GpuLight::Type`): a receiver that
owns a chart skips it in the fragment loop -- which is what prevents double
counting, since the shader adds the baked term for exactly those receivers --
while movable and uncharted receivers are lit by it live. Baked lights pack
strictly after every live light (they can fill empty cap slots, never evict
live light) and never request a runtime shadow slot.

### Addressing

`StaticMeshVertex` carries a `unorm16` lightmap UV pair, read as
`VK_FORMAT_R16G16_UNORM` at location 8. Two authoring cases share one code path:

- **Cooked cell meshes** store absolute atlas texel-center coordinates, and
  their instance uses the identity `LightmapScaleBias` of `(1, 1, 0, 0)`.
- **Instanceable meshes** store a `[0,1]` sheet, and the cook assigns each
  placement a rect; `StaticMeshComponent::LightmapScaleBias` remaps it.

The vertex shader computes `outLightmapUv = inLightmapUv * scaleBias.xy +
scaleBias.zw`, so the fragment shader sees atlas coordinates either way.

Zero is a safe lightmap UV on an unbaked mesh: with the identity remap it lands
on the atlas's reserved black border texel, and items with no atlas skip the
term entirely.

### Resolution and per-draw plumbing

`ZoneLightmapComponent` holds the zone's atlas texture and its AO plane
(`TextureHandle` each, either may be invalid). The level cook emits one per
cooked zone scene that bakes a lightmap: one with Direct lights of its own, or
one Direct light reaches through a link ("Light through links").

`RenderExtractionSystem::Extract` resolves both to bindless indices **once per
registry pass**, then stamps them on every item that registry emits. Both
indices are part of the run-merge identity, because they are uniform-per-draw
push constants: the same mesh resident in two zones must not share a run.

### Shader

```glsl
vec3 SampleBakedDirect()
{
    if (pushData.LightmapTextureIndex == 0xFFFFFFFFu) return vec3(0.0);
    return texture(BindlessTextures[pushData.LightmapTextureIndex], inLightmapUv).rgb;
}
```

One bilinear fetch. RGB9E5 decodes per texel **before** filtering, so the
filtered result is linear in radiance, which is why the format was chosen over
RGBM. `render.baked_direct.enabled` gates the addition at the frame level.

## Baked ambient occlusion

An `R8_UNORM` plane sharing the lightmap atlas's charts, gutters, dilation, and
UVs, baked by cosine-weighted hemisphere rays against the same occlusion BVH
(neighbor halo included) at one estimate per luxel.

```glsl
float SampleBakedAo()
{
    if (pushData.AoTextureIndex == 0xFFFFFFFFu || frame.BakedAoEnabled == 0u) return 1.0;
    return texture(BindlessTextures[pushData.AoTextureIndex], inLightmapUv).r;
}
```

**AO modulates the ambient term only.** It joins the material's own occlusion
channel (`orm.r`) on `baseColor * ambient` and never touches direct light, baked
direct, or emission. AO is not a substitute for a shadow map, and it must never
contain sunlight; when directional lights land, that rule is what keeps the two
mechanisms separable.

`render.ao.enabled` gates it at the frame level.

## Irradiance probe volumes

### Data

A zone cooks a `.sprobe` file (`engine/include/assets/probes/ProbeVolumeFormat.h`,
magic `SPRB`, version 2) and its scene names it by asset reference
(`docs/assets/pipeline.md`, "The cooked scene"). A scene that names none authored
no volumes, which is not an error; one whose file is missing or damaged is, and its zone
is lit by the hemispheric fallback.

The file is a hashed chunk file (`core/serialization/HashedChunkFile.h`), so a damaged
one is refused before any volume is read.

Each volume record carries a `GridTransform3d` lattice, a priority, a stable
cook-order index, and three fp16 channel planes (R, G, B) of
`PointCount() * 4` coefficients in `(c1x, c1y, c1z, c0)` order and
`GridTransform3d` point order. That is exactly one 3D-texture upload per
channel with no repacking at load. An optional validity bit plane marks probes
that were dilated rather than
baked; the runtime ignores it and the editor overlay tints with it.

### Residency

`ProbeVolumeSet` (`engine/src/render/ProbeVolumeSet.cpp`) creates three RGBA16F
3D images per volume, uploads the planes verbatim, and points a set 2 binding 2
slot triple at them. Slots are assigned at load and stay stable until the owning
zone releases them.

There are `kMaxActiveProbeVolumes = 8` slots. A volume that finds them all taken
waits, in memory, and renders with the hemispheric fallback until a slot is
reclaimed. A slot is reclaimed once the
frames that named it have retired, so a level loaded again as it is unloaded waits a
few frames for its own slots, and a zone that arrives before its neighbour leaves
takes that neighbour's. Nothing resident is evicted for a waiting volume. The log
warns when more wait than there are slots being reclaimed.

Volumes are held per storage partition. A `PartitionProbeResidency` calls
`ReleasePartition` when it goes. `AttachZoneProbes` puts one in the zone's resources, so
a zone that streams out releases its volumes with no hook in the game. `LoadedLevel`
holds one for a world scene, whose volumes are in the persistent partition: they are
there as long as the world is, and take their share of the eight for all of it.
An engine without graphics never reads the probe files.

Threading: `AddVolumes` and `ReleasePartition` run on the owner thread at the
async drain point; extraction, and then `BeginFrame`, which reclaims slots and uploads
the waiting volumes, run on the same thread later in the same frame.
There is no concurrent access. Binding 2 is `UPDATE_AFTER_BIND` precisely so a
slot swap is legal while frames holding the set are still in flight.

`AppendActive` copies the resident headers of every listed partition into
`RenderLightSet::ProbeVolumes` for each view, in order of precedence
(`VolumePrecedence`): highest priority, then smallest world volume, then lowest
cook-order index. Volumes equal in all three, which only different scenes can
hold, keep the order they were loaded in. A shader takes the first volume that
covers a point.

### GPU header

`GpuProbeVolume`, 64 bytes, built by `MakeGpuProbeVolume`:

| Field | Contents |
|---|---|
| `ScaleChannelBase` | xyz world-to-uvw scale, w the first binding-2 array element for this volume (`slot * 3`) |
| `Bias` | xyz world-to-uvw bias |
| `UvwMin` | xyz where coverage begins: the first texel centre less the edge margin |
| `UvwMax` | xyz where coverage ends: the last texel centre plus the edge margin |

### Sampling

`engine/shaders/probe_sampling.glsli`:

```glsl
for each of the view's volumes:
    uvw = worldPos * ScaleChannelBase.xyz + Bias.xyz
    stop if uvw is inside [UvwMin, UvwMax]
if none covers: return the caller's hemispheric ambient

base  = uint(covering.ScaleChannelBase.w)
shR/G/B = texture(ProbeVolumes[nonuniformEXT(base + 0/1/2)], uvw)
eval  = vec4(normal * PROBE_SH_C1, PROBE_SH_C0)
return max(vec3(dot(shR, eval), dot(shG, eval), dot(shB, eval)), vec3(0))
```

Points worth knowing:

- The order of precedence is the same every frame, so the winning volume cannot flicker
  between frames or reloads.
- A volume covers its lattice and `kVolumeEdgeMargin` (1 cm) past it. A volume is
  usually fitted to a room, so walls, floors and ceilings lie exactly on its edge, and
  rounding in a pixel's position would otherwise put neighbouring pixels on either side
  of it and speckle the surface. That error is about 1 mm at 4 km from the origin and
  5 mm at 16 km, and passes the margin somewhere beyond 30 km. Inside the margin the
  sampler clamps, so a surface there takes the edge probes' light.
- Past the margin coverage stops at once, with no fade: a floor that runs out of a volume
  changes to hemispheric ambient along a straight line. End a volume at a wall.
- Volume selection is per fragment, so the sampler index is not dynamically
  uniform within a draw. That is why the fragment shader requires
  `GL_EXT_nonuniform_qualifier` and the device floor requires
  `shaderSampledImageArrayNonUniformIndexing`.
- Validity is resolved at bake time by dilation, so runtime sampling is plain
  hardware trilinear with no per-tap validity logic.
- `PROBE_SH_C0 = 0.2820948` and `PROBE_SH_C1 = 0.4886025 * (2/3)` fold the
  Lambert cosine-lobe convolution and the `1/pi` diffuse factor into the basis
  constants. They must match the CPU reference `EvaluateProbeShL1` in
  `assets/cook/ProbeBake` in formulation, not just numerically.

### Measured cost

Probe sampling was measured at 0.04 to 0.06 ms per frame on an RTX 4060 Laptop
against a 0.3 ms budget. Evidence lives in
`docs/plans/evidence/probe-sampling-cost/`.

## Light through links

A static spatial link (`docs/zone/links.md`) carries baked light from the
front of one aperture to the front of the other, through the rectangle and
nowhere else. Light travels in the link's authored `Directions` only: a link
that lets a traveller go from A to B carries light from A's side into B's.
Live light crosses by the same mapping, rectangle and directions while the game
runs, through a link set to carry it ([linked-lights.md](linked-lights.md)); there
a `Direct` light is drawn live through an authored link for uncharted and movable
receivers only, and for every receiver through a link made during play, which no
cook saw. Live light is not
yet blocked by anything in its path, where baked light is.

### The optical model

The mapping from the source aperture to the destination aperture is rigid and
unit scale, so a source light has a virtual image behind the destination
aperture at the same distance along the path. For a destination sample:

1. take the segment from the sample to the image;
2. require it to enter the destination rectangle from the front, at least
   `ApertureTolerance::TransmissionInset` inside the edge (the authored rim
   wins at its edge);
3. evaluate the ordinary point or spot model with the image
   (`EvaluateUnoccludedDirect`), so range, cone and falloff cover the whole
   path;
4. test the sample to the destination crossing against the destination's
   occluders, and the source crossing to the real light against the source
   domain (`TransmittedPathVisible`). Geometry close to either plane covers
   the aperture, so a wall left across an opening blocks (see "Tolerances");
5. stop. One link per path.

Step 2 is what keeps the carried light from lighting the room around the wall.

### Linked halos

`CollectWorldCookInput` gives each zone one `LinkedBakeHalo`
(`assets/cook/LinkedLightTransport.h`) per direction of each spatial link whose
destination aperture it holds. It is built from the cooked manifest's aperture
frames, after link validation, by `BuildLinkedBakeHalo`:

| Field | Contents |
|---|---|
| `Link`, `Direction` | the link and the `DockDirection` bit carried |
| `Destination`, `Source`, the two mappings | the frames and `ApertureMapping` both ways |
| `DirectLights` | source Direct lights that reach the source rectangle within range and cone (`LightReachesAperture`, conservative for the cone) |
| `BounceLights` | source Direct and Indirect lights whose sphere reaches the box within `Probe.MaxRayDistance` of the source aperture |
| `ProbeReach` | the box within `Probe.MaxRayDistance` of the source aperture |
| `Triangles`, `LightmapTriangleHash`, `ProbeTriangleHash` | source occluders either use can meet, and a hash of each use's own |
| `FeedsProbes` | whether the destination's probe rays follow the halo |
| `FurtherApertures` | the destination apertures of the source zone's own linked halos inside `ProbeReach` |

The source triangles are a separate domain (`LinkedBakeDomain`, its own
`TriangleBvh`). They are never merged into the destination's occluders: carried
into destination space they would sit behind the wall, and a path that never
crossed the rectangle could hit them.

Each halo is narrowed to what its destination bakes (`NarrowLinkedBakeHalo`).
Collection drops a use the cook profile does not select, drops the Direct
lights when their images cannot reach any surface the lightmap charts (brushes
and every placement, casting or not; `LinkedLightReaches`), and drops the probe
use when the destination aperture
lies beyond `Probe.MaxRayDistance` plus the longest bounce-light range of every
probe volume (`LinkedHaloReachesProbes`); a halo with no use left is dropped.
Each use culls and hashes its own triangles: the lightmap's are those in the box
of the source rectangle and its lights grown by `Cover`, the probes' those in the probe reach
box and its bounce lights. Further apertures outside the reach box are not
recorded. A link that reaches none of a zone's surfaces or probes therefore
neither feeds nor restales it.

A zone with no Direct light of its own still bakes a lightmap atlas when Direct
light arrives through a link (`BakesLightmap`). That has two consequences for
the whole zone. Its receivers become charted, and the forward shader skips
baked-flagged lights for charted receivers, so the zone stops receiving the
live contribution of Direct lights in neighbouring zones; their light reaches
it only through the bake, which is the link. And it bakes ambient occlusion,
as any zone with an atlas does.

### Direct

`BakeDirectLightmapChart` adds `EvaluateTransmittedRadiance` over the linked
domains to each sample's local radiance, into the same atlas. Only Direct
lights are carried this way.

### Probes

The ray table and accumulation order are unchanged. Each ray's nearest event is:

- geometry: unchanged; a front-face hit bounces the local lights plus the
  Direct and Indirect light carried through every linked domain;
- environment: unchanged;
- a destination aperture entered from the front, strictly inside, and at
  least `ApertureTolerance::Cover` before any geometry: the point and direction
  are carried through the mapping and the ray continues in that domain with
  the distance left. A hit there bounces the halo's `BounceLights` against the
  domain's triangles; a miss takes the hemispheric environment by the carried
  direction;
- a further aperture met after that hop: the ray ends and contributes nothing.

Between apertures at one distance the lower link id wins, then the lower
direction bit. Layers still bake independently and counters are summed in
layer order, so the serial and job paths stay bit-identical.

### Tolerances

`TransmissionInset` and `Cover` (`ApertureTolerance`) are absolute distances in
metres. Geometry covers an aperture when it lies on the destination side within
`Cover` past the crossing, or on the source side no more than about 1e-4 m
behind the plane: the source query starts `Cover` behind the plane, and
`TriangleBvh::FirstHit` ignores hits nearer than 1e-4 m to its origin. Being
absolute, both lose meaning at kilometre-scale coordinates, where float
spacing approaches them, and on paths grazing the plane.

### Identity

The direct fingerprint folds, for each followed halo carrying Direct light, its
link, direction, frames, lightmap triangle hash and Direct lights; the probe
fingerprint folds, for each halo probes follow, the same frames, its probe
triangle hash, bounce lights and further apertures; the document key folds
both. Neither occlusion nor AO folds anything from a link, because neither
follows one. With no followed halo nothing is folded, so a zone no link
lights keeps the fingerprint it had before links carried light. Halos are
selected and sorted by link id and direction, so input order does not change a
byte.

### Counters

`WorldCookResult::LinkedHaloCount` counts halos built.
`DocumentCookResult::LinkedHaloCount`, `LinkedDirect` and `LinkedProbes` count
what one zone's cook did through them (`LinkedTransportCounters`): path
candidates, paths evaluated (each traces up to two segments) and lit, and
probe rays reaching an aperture, crossing it, and stopped by the one-hop rule.
A reused step did no work and counts none. The world cook logs one line per
zone that followed a halo.

### Cost and limits

Direct work is samples times carried lights after culling, with one
rectangle test per pair and visibility only for pairs whose path passes it.
Probe work is unchanged plus one rectangle test per ray per followed halo and
the continued trace for rays that cross. There is no cap: a zone follows one
halo per link direction that lights it.

- A continued probe ray sees only the halo's culled triangles, not the source
  zone's own neighbour halos.
- Ambient occlusion does not follow links.
- A level without a world bakes through its own links (`docs/zone/links.md`,
  "A level without a world"). A world zone cooked on its own, as a dependent
  recook does, has no halos; light through a world's links is baked by the
  world cook.

## Interaction summary

The ambient path, in order:

```
hemi ambient (AmbientGround..AmbientSky by normal.y)
  -> replaced by probe irradiance where a volume covers the fragment
  -> raised to render.style.min_ambient
  -> multiplied by material occlusion (orm.r)
  -> multiplied by baked AO
```

The direct path is untouched by any of that, and baked direct is added after
both.
