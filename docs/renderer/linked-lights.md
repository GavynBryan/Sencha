# Lights through links

A point or spot light in front of one end of an active link that carries live light
lights what stands in front of the other end, through the opening and nowhere else. It
does so in the main view and in linked views, and follows the light, the link and the
zones as they move, appear and go. This is the live counterpart of the light the cook
carries through authored links ([baked-lighting.md](baked-lighting.md#light-through-links)).

## Which links carry light

A link carries live light only when its `WorldLink::CarriesLiveLight` is set: **Carries
Live Light** on the link's sheet in Kyusu, off by default. A link authored before the
field existed, a link made during play and a link placed in the editor all start without
it. The choice is the link's, both ways it lets a traveller go; the baked light the cook
carries through an authored link does not read it.

`ResolvedLinks` copies the field into each active link's record when it rebuilds, which
an edit to a `WorldLink` triggers. The gather reads the record and skips a link without
it. When no active link carries live light, `ExtractLinkedViews` runs neither the gather
nor the selection (`AnyLinkCarriesLiveLight`), so every view draws no image
([Cost](#cost)).

The light is drawn as a *light image*: the same light carried through the link's
mapping (`docs/zone/links.md`, "Frame convention"), which puts it behind the far
aperture at the distance its light has travelled. The mapping is rigid and unit scale,
so range, cone and falloff cover the whole path. An image is render-domain data in a
view's light set. It is not an entity and no system can query it.

An image of a light that casts shadows casts them too ([Shadows](#shadows)): a crate in
front of the opening and one past it both stand in its light, and a wall between the light
and the near aperture keeps it in. An image of a light that casts none passes through
everything on both sides, as the light itself does.

## Where it lives

| Piece | File | Owns |
|---|---|---|
| `CarriesLiveLight` | `zone/WorldConnectionComponents.h`, `zone/ResolvedLinks.h` | the link's choice, authored, and the copy each active link's record holds |
| `AnyLinkCarriesLiveLight` | `render/extract/LightImageExtraction.h` | whether the frame gathers and selects images at all |
| `LightWalk` | `render/extract/LightWalk.h` | the one walk of a partition set's usable lights, where each stands; `LightExtractionSystem` and `LightImageExtraction` both call it |
| `LightImageExtraction` | `render/extract/LightImageExtraction.h` | the frame's one gather of lights whose light passes a link |
| `CarryLightThroughLink`, `LightImageSelection` | `render/LightImageSelection.h` | one light carried one way; which images each view draws |
| `GpuLightImage`, `MakeGpuLightImage`, `LightImageReaches` | `render/LightGpuTypes.h` | the record the shader reads, and the CPU twin of its test |
| `RenderLightSet::LightImages` | `render/RenderLight.h` | a view's images, beside its ordinary lights |
| `LightShadowSettingsOf`, `WithoutSteepLight`, `MakeLightImageShadowRequest` | `render/LightImageShadow.h` | which lights want it, the one view an image's shadow is drawn from, and how wide that view may open |
| `LightPassage` | `render/LightPassage.h` | the way a carried light takes: the mapping and the planes in front of each opening, in their own rooms |
| `LightImageCasterFilter` | `render/LightImageCasters.h` | what blocks an image, in which room, cut where |
| `ViewShadowRequests::LightImages`, `FinishFrame` | `render/ViewShadowRequests.h` | which images ask for a shadow in the frame, and the report of those that go without |
| `ShadowResidency::UpdateLightImages` | `render/ShadowResidency.h`, `src/render/ShadowResidencyLightImages.cpp` | their tiles, after every other light's |
| `LightImageReaches`, the second light loop | `light_reach.glsli`, `standard_lighting.glsli`, `mesh_debug_view.frag.glsl` | the fragment test and shading |
| `LightImageVariantOf`, the light image families | `render/pass/MeshForwardPass.h` | which shader variant a view draws with ([Cost](#cost)) |

`RenderViewExtraction` drives it inside `Extract/LinkedViews`, after the main view's
lights and as each linked view is extracted.

## Gathering

Once a frame, `LightImageExtraction::Gather`:

1. lists the ways light may pass: each active link that carries live light and each
   direction its `Directions` let a traveller go (`LetsTravellerIn`, the rule the cook
   follows), where both zones are in the frame's visible set;
2. walks the lights of each zone some way leaves by, once however many ways leave it,
   and the persistent partition's once for every way (a light stored there stands in
   no zone, so it is tested against every way by its position alone);
3. keeps each light whose range reaches the near aperture from its front and whose cone
   meets it (`SphereReachesApertureFromFront`, `ConeReachesSphere`, shared with the
   cook), carried through the mapping.

A light is taken where it stands, not where it is stored (`CollectDisplacedInto`), so a
glowing bolt fired through a link shines back through it from the far side. The gather
works on the ECS during extraction, on the owner thread; the backend only reads the
packed records. An awaiting or invalid link is not active and has no ways.

A link is one hop. Images are made from lights, never from images, so light does not
cross two links, whatever the depth of the view that looks at it.

## The record

`GpuLightImage` is 112 bytes: an ordinary `GpuLight` and three vectors holding the far
aperture's axes, its half extents and its place, measured from the carried light rather
than in world space, so a link far from the origin loses no precision. The rectangle is
drawn in by `ApertureTolerance::TransmissionInset`, the bake's rim.

A surface is lit when the segment from it to the carried light crosses the far
aperture's plane from its front, inside the rectangle (`LightImageReaches`). A path
parallel to the plane, or one that would meet it past either end, is refused by the same
comparison. The ordinary shading model does the rest. The CPU twin is tested against
`CrossApertureFromFront`, the rule the bake follows
(`LightImage.TheFragmentRuleIsTheCrossingRuleTheBakeUses`).

`GpuLight` is unchanged, so an ordinary light carries nothing for images. The images sit
last in the view block, after everything a view without one reads.

### Baked lights

A light with `Direct` contribution already lights the far side's charted surfaces
through a link that existed at cook. Its image keeps `kGpuLightBakedBit` there, so
charted receivers skip it and movable and uncharted ones are lit. A link made during
play was never cooked, so its images are never flagged and light every receiver. Which a
link is follows from its entity's persistent id (`HasAuthoredPersistentId`); the
`LinkId` does not say. Removing an authored link leaves its baked light behind.

## Shadows

All the light an image gives passes through the far aperture, so one perspective view from
where the light is carried to, through that rectangle, holds everything the image can
light. Every image has that one view, whether its light is a point or a spot light, and the
view takes one tile of the spot shadow atlas. `GpuLightImage::Light.ShadowIndex` names the
tile's slot record, and the image loop samples it with the spot lights' own filter
(`ResolveLightImageShadowVisibility` in `lighting.glsli`).

The view is off centre: it looks along the far aperture's normal, and its window is the
rectangle as the light sees it, wider by a rim so that the filter and the receiver's offset
find depths past the rectangle's edge and no bright line runs along it. The rim follows the
light's softness and bias scale and the steepness of its light (`WidenedByFilterRim`): about 6%
with the defaults, straight on. A spot light's cone is not considered: what it does not light
is dark already.

A receiver is offset along its normal by as many texels as the filter reaches to a side,
2.5 at a softness of one, so that a lit face the light grazes does not read its own depth.
The texels are measured at the surface's own depth along the view, not at the light's range
as for an ordinary spot light: through a near, wide aperture a texel at the end of the range
may be half a metre across.

A face turned from the light is in the shadow of the solid it belongs to, but the diffuse
wrap still lights it a little, and the offset carries its samples past the solid's edge,
where the map's texels read as slanting stripes. So an image's shadow also fades out over
the three degrees behind the light's horizon (`LightImageFacingShare`). An ordinary spot
light has no such fade, and its larger offset lets more light onto such a face.

### What blocks an image

Casters are taken from the frame's one caster set and drawn in the lit room's coordinates
(`LightImageCasterFilter`):

- those in the light's room that stand in front of the near aperture, carried through the
  mapping;
- those in the lit room that stand in front of the far aperture.

A caster that reaches behind its room's aperture is cut at the aperture's plane by the
shadow pass's clipped pipelines, the ones that cut the halves of a mesh straddling a link,
and is drawn double sided, since light comes in through the cut.

The plane stands in front of the aperture by the half thickness of the slab a wall is cut
at (`MakeOpeningCut`: one millimetre and what positions round to there). A wall an
aperture lies on therefore never shadows its own opening, whether the opening is cut out
of the level or the wall is solid behind it, and a wall within a millimetre of the plane
counts as on it. If the clipped pipelines do not build, images draw without shadows: drawn
uncut, such a wall would black out its opening.

An item holds one clip plane. The half of a mesh straddling one link that also reaches
behind the aperture of another is cut at the second only, for that light's shadow
([deferred.md](../deferred.md), "A caster cut by two links at once").

### When it is drawn again

An image's slot follows the light's `shadow_update`. `OnChange` draws again when the light
or either end of the link moves or changes size, and when a caster moves in either room:
the bounds of what moved are tested against the view carried back into the light's room
and against the view itself. `Static` ignores casters but not the link, since its map is of
one placing of it. An image no view draws any more gives up its slot that frame: its light
out of reach, the link gone, waiting or no longer carrying light, or either zone out of
sight.

The slot's key is the light's entity with a scope hashed from the link, the side and the
kind of light (`ShadowSlotKeyOf`), so one light carried by two links, or both ways through
one, holds a tile for each.

Who gets a tile when there are too few is in [shadows.md](shadows.md#lights-carried-through-links).

## Choosing

A candidate is an image whose far zone the view draws and whose lit space meets the
view's frustum. `LightImageSelection::Select` ranks a view's candidates by:

1. far aperture on screen;
2. screen area of the space the image can light;
3. `LightImportanceScore` of the carried light, the ordinary lights' measure;
4. drawn in this view last frame;
5. `LinkId`, then the side and the light's key.

The last step tells any two candidates apart, so the choice does not depend on the order they
were found in.

The frame's few shadow tiles go by another measure, over the images the views draw: the light's
`LightImportanceScore` times the share of the view the image lights (`Ranked::ShadowScore`), so a strong
light that lights a sliver of the view gives its tile to a weaker one that lights the screen. An image drawn by
two views counts at its best, and a tie is told apart by the slot key. Which images are packed is not changed by it. A view is told apart from frame to frame by its `LinkedViewPath`. Neither
the depth nor the distance of a view changes how its images are drawn.

## Limits

| Limit | Default | Set by | Past it |
|---|---|---|---|
| Light images per view | 8, `kMaxLightImages` | `render.light_images.max`, live, 0 to 8 | the lowest ranked are not drawn; counted in `light_images_dropped_count`, logged once when a run of frames with drops starts and once when it ends |
| Shadowed light images per frame, over all its views | 2, `kDefaultShadowedLightImages` | `render.light_images.max_shadowed`, live, 0 to 8 | the images whose missing shadow would spoil least of the view ("Choosing") draw unshadowed, so what a wall before their aperture should keep dark is lit; counted in `light_image_shadows_denied_count`, logged once at each end of a run of frames with any |
| Slope of a shadowed image's light | 8 metres aside for each metre from the aperture's plane, about 83 degrees from its normal, `kSteepestShadowedImageSlope` | fixed | steeper light is not carried: the lit patch ends there in a straight edge. An image with none shallower is not drawn |
| Casters nearest a carried light | a tenth of its distance to the near aperture, at least 2 cm and at most the light's ordinary near plane | fixed | a caster nearer the light than that is not in the map, and casts nothing |
| Rim around a shadowed image's window | an eighth of the smallest tile to each side | fixed | with a softness or bias scale well above the defaults, or light near the steepest carried, the filter reads past the map at the lit patch's edge, and a shadow there ends in a thin bright line |

The nearer a light stands to its aperture, the wider its view opens and the fewer texels any
part of it gets; hence the limit on slope. It is met only by a light nearer the aperture's
plane than an eighth of its distance along the plane to the aperture's farthest edge: 19 cm
from the middle of an opening 3 m wide. What such an image loses is the light that would
leave within 7 degrees of the wall. It loses it whether or not it holds a tile that frame, so
the patch does not change size as tiles come and go. With `render.light_images.max_shadowed` at 0 no image
asks for a shadow and none is narrowed.

Two images keep their places against a third until it matters a quarter more than one of
them (`ShadowResidency::kHolderScoreMultiplier`), so the shadows of lights that matter
alike do not flicker. Images that tie are told apart by their slot keys.

At 0, as when no active link carries live light, the gather and the selection do not run,
and nothing is counted or logged.

Images never take one of a view's 64 ordinary lights, nor the reverse
(`LightImageCap.ImagesNeverTakeAnOrdinaryLightsSlot`). `kMaxLightImages` is what the
view block holds: the images take 896 of its 8064 bytes, and
`graphics.scratchViewFloorBytes` is sized so that the main view and three linked views
keep theirs guaranteed
([constraints.md](constraints.md), "Main view-uniform floor").

## Counters

`light_image_candidates_count`, `light_images_packed_count` and
`light_images_dropped_count`, summed over the frame's views, so a light two views see
through a link counts twice. `light_image_shadows_count` and
`light_image_shadows_denied_count` count an image once however many views draw it: those
drawn with a shadow, and those whose light casts one that were drawn without. Their tiles
are in `shadow_tile_bytes` and the atlas tile counts, and their views in the shadow pass's.

CPU time is in `Extract/LinkedViews`. The `light_complexity` debug view counts images with
lights, and the shadow views show their maps.

## Cost

Measured in a Release build on an RTX 4060 Laptop GPU at 1280x720. Each figure is a median over
500 to 1,000 frames, and three runs agreed within 0.01 ms. The scene is the render host on
`levels/golden_linked_views`, with the `render_host.link` figure `light_through` for one view and
`corridor` for facing ends. `render_host.link.live_light 1` makes the figure's links carry light,
and `render_host.link.lights` and `render_host.link.light_range 25` share that many point lights
of 25 m range between the link's two ends. "Without" is the same scene with
`render.light_images.max` at 0.

| Scene | GPU without | Images add, GPU | Choosing them, CPU |
|---|---|---|---|
| one view through the link, 16 lights | 0.21 ms | 0.05 ms | 0.005 ms |
| one view, 64 lights | 0.65 ms | 0.06 ms | 0.015 ms |
| facing ends, 4 nested views, 64 lights | 1.05 ms | 0.04 ms | 0.09 ms |
| facing ends, 6 nested views, 64 lights | 1.12 ms | 0.05 ms | 0.13 ms |

GPU is `Phase/MainColor` and `LinkedViews` together, CPU is `Extract/LinkedViews`. The GPU
cost grows with the pixels shaded. The 64 ordinary lights cost ten times what the images do.

A Debug build shades at the same speed and chooses about 40 times slower: with the same 64
lights, 0.7 ms for one view through the link, 3.6 ms for four nested views and 4.9 ms for six.

A shadowed image, measured the same way with the figure `light_shadows`, its camera pose from
`linked_light_shadows`, and `render.light_images.max_shadowed` at 2 against 0, adds 0.008 ms of GPU
and 0.001 ms of CPU a frame (0.097 against 0.089 ms GPU; `Extract/ShadowResidency` and
`Extract/LinkedViews` together 0.010 against 0.009 ms). Nothing in that scene moves, so the map
is drawn once and these are the cost of sampling it. Drawing it again is one spot shadow view
over the casters inside it, paid on the frames its light or casters change, and is not timed here.

What follows is the work behind those times.

**A frame with no link that carries live light** pays a test of one flag per active link
(`AnyLinkCarriesLiveLight`) and nothing more for images: no light walk, gather, selection
or allocation, and every view's image count is zero. A frame with no active link does not
test even that. `render.light_images.max` is read with the other linked-view cvars on any
frame with an active link. Each view's uniform block is 896 bytes larger whether or not it
has images; only the images a view has are written.

**A view without images runs the exact shader it ran before images existed.** The image
loop is compiled only into a separate variant of `mesh_forward.frag.glsl` and
`mesh_debug_view.frag.glsl` (`MESH_LIGHT_IMAGES`), and `MeshForwardPass` draws a view
with it only when the view's light set has an image (`LightImageVariantOf`). Even a loop
that never runs changed how the driver compiled the ordinary loop, and with it the
rounding of the ordinary lighting: golden images moved by one level in a pixel or two. The
two loops share their light tests through the macros `CONTINUE_UNLESS_LIGHT_LIVE` and
`CONTINUE_UNLESS_LIGHT_IN_RANGE` in `light_reach.glsli`. A function would do the same work,
but inlining its early returns gives the ordinary loop different SPIR-V; the macros leave
it byte for byte what it was, apart from the block's declaration of the trailing
`LightImages`, which no instruction reads.

The variant is built on the first frame in which the main view draws a mesh, a link that carries
live light is active and `render.light_images.max` is above 0
(`RenderLightSet::LightImagesMayAppear`). It does not wait for a light to come near the link. It
costs:

- *Pipelines.* The eight opaque and four transparent pipelines again, for each clip variant
  the pass has built: 12, or 24 with the clipped family that an active link warms. Under
  `SENCHA_ENABLE_RENDER_PROFILING` a debug view with images builds four more per clip
  variant. Building them all adds about 300 ms to that frame when the driver has none of
  them cached, and about 11 ms when it has: the first frame's `render_record_ms` with images
  less the same without, uncached by pointing `__GL_SHADER_DISK_CACHE_PATH` at an empty folder.
  It is paid once. For a link that is there when its level loads, that is the first frame drawn,
  not the frame the first carried light comes into view. A link that arrives later, with a zone
  or in play, pays it then. A game in which no link carries live light builds none.
- *Modules.* Two fragment modules, four under profiling.
- *Switches.* None added. Every item of one view draws with one variant, and the pass
  already binds a pipeline at the start of each view.

If the variant fails to build, views draw without images from then on and the pass logs
once.

**Each link that carries live light** costs, per light and per direction it lets light
pass:

- *Gather, once a frame.* The lights of each zone a way leaves by are walked once, and each
  is tested against every way leaving its zone: the sphere against the near aperture, the
  cone for a spot, and the carry through the mapping for one that reaches. The persistent
  partition's lights are tested against every way. The work is the source zones' lights
  times the ways out of each, plus the persistent partition's lights times all ways.
- *Selection, once per view.* Every candidate is tested against the view's partitions and
  frustum; each that survives has two screen rectangles projected and is ranked, and the
  view keeps at most `render.light_images.max`. A light whose image two views can see is
  ranked, and drawn, in both.
- *Shading, per pixel.* Every fragment a view shades loops over that view's images, at most
  8: a range test for each, and for an image in range the aperture test and the light's
  ordinary shading. A fragment pays the range test for every image of its view, including
  images whose lit space it is nowhere near, because an image is not yet culled per object
  ([deferred.md](../deferred.md), "Cheaper light images").
- *Upload.* 112 bytes per drawn image in the view's block.
- *Shadows.* Only for a light that casts them, at most `render.light_images.max_shadowed` a
  frame: one depth view when the map is drawn again, over the casters of both rooms inside
  it, after two bounds tests for each caster of the frame. Each fragment in an image's light
  takes the nine samples a spot light's filter takes. While an image holds a tile by
  `OnChange` the frame compares its casters with the last frame's, as for any such light.

The selection keeps a view's work bounded by the cap however many links carry light. The
gather is not bounded: it grows with the lights near the opted-in links.

A game's material shader ([material-shaders.md](material-shaders.md)) draws no images on
its own: its surface is shaded by the shader and not by the engine's light loops. The
SDK installs `mesh_view.glsli`, so the shader can read `frame.LightImageCount`,
`frame.LightImages` and `MAX_LIGHT_IMAGES`. It does not install `lighting.glsli`, which
holds `LightImageReaches` and the shading, so a shader that wants images writes its own
test of the rule above and its own shading, as it must for ordinary lights.

Kyusu's viewports draw no images, as they draw no linked views (`docs/deferred.md`).
