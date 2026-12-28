# Reflections

A **reflection volume** is a box a designer fits to a room. Every lit mesh and fluid in it reflects a picture of that
room, taken while the game runs and while Kyusu shows it: smooth metal is a mirror, rough metal shows a blur, and a painted or stone surface
shows it the more the flatter it is looked along. Particles reflect nothing. A surface outside every volume looks as it
would without them. In Kyusu it is **Reflection Volume** on the create list, and perspective viewports show what it
does ([below](#in-kyusus-viewports)).

## The volume

`ReflectionVolumeComponent` has three fields.

| Field | Means |
|---|---|
| `half_extents` | metres from the centre to each side. Reflections line up with the box, so fit it to the walls |
| `capture_offset` | where the picture is taken from, in metres from the centre |
| `priority` | which counts where several overlap: `VolumePrecedence`, as for probe volumes |

The entity's rotation and scale are ignored. Kyusu draws the box that counts, and for a selected volume
a cross where the picture is taken from (`StrokesOfLightingVolumes`).

## When a picture is taken

`ReflectionCaptureSchedule` decides, from the frame's volumes and the eye. It touches no device, and the
same calls give the same answers, whatever order the volumes are listed in.

- **Slots.** Eight volumes hold a cube each, those nearest the eye. One that holds a slot counts as a
  quarter nearer than it is, so two as far away do not trade it. The rest are counted
  (`VolumesWithoutSlot`), and look as they would with no volume.
- **One picture at a time**, a few faces a frame, into a working cube that goes into the slot in the frame
  after the last of them. A slot holds a whole picture or none. All six faces are taken from the place the
  volume had at the first. Until that one is drawn, another volume may still go before it.
- **Filling the slot is a job of its own**, `FillsSlot`. Views are built before anything is drawn, and say where each
  picture was taken from. Drawing faces may still be put off after that; filling a slot may not. So the frame that fills
  a slot already shows the new picture from its own place. What is seen through a link is drawn before the slot is filled,
  and shows the old picture from the old place (`ViewDrawn`). A first picture shows from the frame after.
- **Whose turn.** Volumes with no picture yet go first, the nearest before the others. Then those out of
  date, the one with the oldest picture first, so one that never settles cannot keep the rest waiting.
- **Done or not.** The job comes again next frame unless `ConfirmJobDone` is called, so a frame with
  no room for them loses nothing.
- **Fading in.** A volume's first picture fades in over a quarter of a second. A later one replaces it.
  The weight is in the view's block; the debug view leaves it out and shows the picture whole.
- **Leaving.** A volume that is no longer listed gives up its slot, and the picture under way if it is
  its own.

## What a surface shows of it

`reflection_sampling.glsli` holds all of it, for the mesh shader, the fluid's and a game's own.

- **Where to look.** The eye's ray, mirrored by the surface, is followed to the side of the box it meets
  (`PointOnBoxAlong`), and the picture is read towards that point from the place it was taken. So a lamp shows in the floor
  under it, not where a far-off one would. This is exact for the room's sides. What stands in the middle of the
  room is shown as if it were painted on the wall behind it, and so out of place, as is a room that is no box. A fluid
  and a polished surface look in the frame first, which has neither fault.
- **How blurred.** By the surface's roughness, from the slot's levels.
- **How strongly.** `RoomReflectance`: 4% straight on, or a metal's own colour, rising along the surface to all of it. A
  rough surface rises less, to `1 - roughness`, or every painted wall would be a mirror at its far end. A material's
  `specular_factor` scales it as it does the lights' highlights, so a full mirror needs it at 1. At its default of 0.5
  metal shows half of the room. Its occlusion, painted and baked, darkens it.
- **Metal loses its diffuse light** in a volume, ambient and lights' alike, since real metal has none. Outside one it
  keeps it, having nothing to reflect. As the first picture fades in, the one gives way to the other.
- **A fluid** seen from above shows the room where it would show the ambient colour. From below it mirrors its own depths, as before.

### Looking in the frame first

A fluid seen from above and a polished surface mirror what is on screen where their mirrored ray meets something there: in
its place, and moving things included, which no picture holds. Elsewhere they show the room's picture. `ReflectScene` in
`scene_reflection.glsli` follows the ray over the scene's depth in 12 steps, repeats a step that goes
behind something in five finer ones, and takes the colour from the copy of the scene that a fluid has for what lies under it.

- **The picture takes over** towards the edges of the screen, and for a ray that turns back towards the eye, so that nothing
  is cut off sharply as it leaves the view.
- **Behind things.** The depth tells where a thing begins and not how thick it is. A ray that comes out more than
  four finer steps behind one has passed behind it, and goes on.
- **Faint.** Looked down on, water mirrors 2 to 3% of the room, and there it is not searched for (`PlainnessOf`).
- **Not on screen, not mirrored:** the ceiling over a pool comes from the picture, and so does the far side of a thing, as
  does anything blended, which is drawn after. A view without perspective is not searched, nor what is seen through a link,
  nor a Kyusu viewport.
- **Settings.** `render.reflections.on_screen` turns the search off for fluids, and `render.reflections.polished_on_screen` for
  polished surfaces. Both need `render.refraction`, whose copy they read.

### Fluids

- **Half size.** What the fluid mirrors is drawn beforehand, in the `Mirrored` phase, at half the scene's width and height, by
  a stage of the fluid's own shader ([material-shaders.md](material-shaders.md)). Ripples hide the difference, but
  for glints: a lamp caught by one pixel of the small image would show as a square that sparkles as the water moves. So the
  image holds light squeezed to below 1, which is stretched out again after filtering (`MirroredOutput`, `MirroredHere`).
- **Pools behind pools.** The image holds one surface a pixel, the nearest by the order they are drawn in. A pool seen
  through another, or a crest through a crest, shows what that one mirrors.

### Polished surfaces

An opaque surface is drawn before there is a copy to search, so it shows the room's picture. `PolishedMeshRenderFeature`
then draws the smooth ones again over themselves, by a second fragment stage that adds what is on screen less that picture
(`PolishedOutput` in `polished_surface.glsli`). The second draw runs no lights, and a frame in which nothing polished
is in view makes no copy for them.

- **How smooth.** Up to roughness 0.15 a surface shows what is on screen in full, and from 0.45 on nothing of it: the
  screen has no blurred picture to show, and brushed metal keeps the room's, which has.
- **Which meshes.** `MayBePolished`, by the material: its roughness, or any roughness if a texture multiplies it, since the
  texture may be smooth in places. Where it is not, the second draw ends early. A material with a shader of its own is one
  if that brings a polished stage ([material-shaders.md](material-shaders.md#what-a-surface-mirrors-on-screen)).
- **Seen in one another.** The copy is taken before anything is added, so a mirror and water show a polished floor with the
  room's picture in it.
- **Under a decal** as much is added as the decal leaves of the surface to be seen. The scene's alpha says how much: an
  opaque surface writes 1 and a decal lowers it, and the second draw blends by it.
- **Bumps.** Where a normal map turns the mirrored ray into the surface, nothing is looked for.

### Where rooms meet, and lamps

The first volume whose box holds the point counts, and the box ends sharply. Fit it to the walls and let the boxes of two rooms
meet in the doorway: a floor that runs on through shows a line where they do.

A lamp shows twice in a smooth surface: its mesh, if it has one that glows, in the picture, and the light itself as a
highlight. They fall on the same place when the light is at its mesh.

A view with no volume runs shaders that hold none of this, so it pays nothing for it. The mesh pass keeps the others
beside them (`MeshDrawVariant::Reflections`), and draws with those from the first frame a volume stands in the view's
partitions (`RenderLightSet::NeedsReflectionPipelines`), before it is pictured: that frame builds the pipelines, which takes tens of
milliseconds, and the frame that first shows the picture builds none.

## What a picture shows

`ReflectionCapturePlanner` hashes what each listed volume's picture would show, asks the schedule whose turn it is, and
fills a view record like any other view's for each face. What it is given, a `ReflectedScene`, is the host's to find: in the
game `ReflectionCaptureExtraction` does, from the frame's visible partitions. A world without volumes walks nothing. What follows is
the game's; Kyusu differs [in little](#in-kyusus-viewports).

- **Meshes** that stand still (`RenderExtractionSystem::ExtractStill`): static, with no history of poses on them or on
  anything they hang from (`StandsStill`), with `affects_baked_lighting` on, and not drawn as part of a viewer. Opaque ones and
  decals only.
- **The sky**, the lighting settings and the probe volumes of the main view.
- **Lights** that stand still (`StillLights`), chosen for the place the picture is taken from. A capture asks for no
  shadow of its own: a light is drawn with the shadow it holds for the view. One that wants a shadow and holds none is kept if it
  stands in the box, and left out if not, since it would shine in through the wall. The room is
  pictured again when it gets one. A shadow is shown as it is at the time, that of something moving included, and stays
  in the picture after the thing has gone, until the room is pictured again.
- **Not in it:** anything that moves, skinned meshes, blended surfaces such as glass and fluid, particles, outlines, what is
  seen through a link and lights carried through one. A wall is whole where a link's opening is cut out of it. Materials that move
  with time are drawn as at time zero, so that the six faces agree.

A picture reflects nothing itself: metal seen in it is lit but dull.

## The images

`ReflectionCaptureFeature` draws a face with an ordinary camera (`ReflectionFaceCamera`) into a target in the scene's own
formats, so the scene's pipelines serve it. A cube's faces are seen from outside, so `ReflectionCaptureRecorder` copies the
image into the working cube mirrored left to right. The frame after the last, the whole cube is blurred into the slot's
layers of the cube array of the lighting set ([features-and-passes.md](features-and-passes.md#the-lighting-set)). One queue
orders this after the frames that still read the slot, so nothing waits for a frame to retire.

The faces are drawn only in a frame whose scratch holds them beside everything the main view draws, or all of Kyusu's
viewports, and in which no shadow was dropped. Otherwise they wait for the next one, which is logged when it starts and ends.
`render.reflections.faces_per_frame` is how many a frame draws; 0 draws none, though a picture already drawn still goes
into its slot. A frame draws all of its faces or none, so a level that keeps them waiting needs a smaller number or a
larger scratch.

A view's block holds the volumes standing in its partitions that have a picture, in order of precedence. A shader takes the first
whose box a point is in (`HoldsPoint`). The box reaches a centimetre past its sides (`kVolumeEdgeMargin`), so
walls fitted to it are inside.

## The blur

A slot has seven levels, from 128 texels a side to 2. The first is the picture as it was drawn, for a mirror. Each further
one is the picture as a rougher surface shows it, the last at roughness 1; a shader reads between two of them at
`roughness * (REFLECTION_CUBE_LEVELS - 1)` (`SampleReflectionToward`).

`ReflectionBlurPass` writes all seven in one go, in the frame that fills the slot. A texel of a blurred level is a
weighted mean of up to 32 directions, spread as the lights' highlight is at that roughness (`SpecularExponent`), so a lamp's
highlight and the lamp's reflection are as wide as each other. A direction behind the surface is left out, and the others
count by the cosine of their angle to the surface's normal.

So few directions would miss a small lamp between two of them. So the working cube has smaller levels too, each the one above
averaged down to half its size, and a direction is read from the level whose texels cover about the angle between it and
its neighbours.

The blur is that of a surface looked at straight on. Seen at a slant a rough floor would draw reflections out towards the
eye; these stay round.

`render.debug.view reflection_blur` lays the picture back over the room with the roughness going from 0 at the volume's
low x side to 1 at its high one.

## Counters

| Counter | Counts |
|---|---|
| `reflection_volumes_without_cube_count` | volumes past the eight nearest the eye. Logged at each end |
| `reflection_faces_drawn_count` | faces drawn this frame |
| `reflection_faces_put_off_count` | faces that waited for want of scratch, or for a dropped shadow |

## Out of date

A picture is out of date once `HashReflectedContent` gives another number than when its first face was drawn. One that
changes while it is being taken is finished and taken again, even if the change is undone meanwhile, since some of its
faces show it. The number covers the box and the capture point, the still lights whose range reaches the box, whether
each has had its shadow yet, the lighting settings and probe volumes of the main view (`RenderLightSet`), and the
visible zones within 200 m (`kReflectionReach`, `ZonePlacement::ZoneHeldIn`). A light that loses its shadow slot changes
nothing until a picture is taken in which it has none; from then on it counts as never having had one. So does a light
whose shadow was pictured out of date, as one behind the camera is after something near it changed. Which shadow slot a
light holds does not count, nor the order anything is listed in.

It does not cover a light that shines only on what is seen past the room, through a doorway say: the
picture shows that as it was. If it counted, one blinking lamp within 200 m would keep every room being pictured for good.
A lamp of the room that keeps
changing does just that: the room costs a face a frame for as long, and one picture's faces may show it differently.
So, once a picture is under way, does a room whose lamps have more moving things under them than
`render.shadow.max_views_per_frame` can draw shadows of in a frame, until the movement stops.
Nor does it cover meshes, materials or textures. A reload of any asset puts every picture out of date
(`AssetSystem::ReloadCount`), and so does the game's command `render.reflections.invalidate`.

## In Kyusu's viewports

`SceneReflections` pictures the rooms of the open level by the same planner, schedule and feature, and lights the perspective
viewports with them, before the level is ever cooked. An orthographic one shows none, as it shows no sky.

- **An edit shows.** Every brush and mesh counts towards the number of a picture, by blocks of 32 m of which any part is within
  `kReflectionReach` (`StillSurfaces`), where the game counts whole zones. So a brush that is moved, cut or painted, and a mesh or decal that is moved, put the
  room out of date; it is pictured again a face a frame, and shows as it was until all six are done. A material that is edited
  is loaded anew, which puts every room out of date. While something is dragged about, the room follows a few
  frames behind.
- **What is in it** is what the game would show standing still of what the viewport shows
  (`SceneRenderQueueBuilder::StillOnes`): no brush that is not visible in game, nothing the viewport hides,
  and, in the compiled view, the cooked meshes with their baked light. What an animation or a script moves is in it, where it
  stands in the level, and so is a decal about to be placed. A mesh, brush or prefab about to be placed reflects the
  room and is not in its picture until it is placed. Zones shown around the open one are not in it and do not reflect.
- **Mirrors show the picture alone.** The frame is not searched, so what stands in the middle of a room is as far out of
  place in a polished floor as [the picture has it](#what-a-surface-shows-of-it). Press Play to see it in its place.
- **Cost.** A level without a volume gathers nothing, nor does a frame without a perspective viewport. With one, the
  meshes are gathered every frame and the brushes only when they change. In a level of 4,096 brushes and 200 placed meshes,
  milliseconds of CPU a frame in which nothing is edited:

  | Volumes | 1 | 8 | 100 |
  |---|---|---|---|
  | ms | 0.7 | 2.1 | 10.6 |

  With 8 and 100 most of the frames also fill a face of a picture; with 1 the picture is soon done, and most do not. A
  frame that changes a brush takes 8 more. Each is the median of 40 frames of `LiveDecalBench` on a Core i7-13620H in the
  unoptimised `dev` build, on a busy machine; an optimised build has not been measured, nor the GPU's part of it in Kyusu.
