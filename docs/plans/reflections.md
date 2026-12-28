# Reflections

Date: 2026-12-23. Status: approved 2026-12-23.
Scope: metal, polished floors and water that reflect the room they are in.

Written with a second reviewer, whose findings and what became of each are at the end. Code was
read at `de0d746f8`. Every number marked *est.* is an estimate nobody has measured.

## What a player and a designer get

1. A designer puts a **reflection volume** on a room: a box fitted to its walls.
2. Everything lit inside it reflects that room. Smooth metal is a mirror of it, rough metal a blur,
   and a painted or stone floor shows it only when looked along.
3. The reflection lines up with the walls: the lamp over the pool is seen in the water under it.
4. Water in the volume reflects the room instead of one flat colour.
5. A surface in no volume looks exactly as it does today.

**What it cannot do.** Players, enemies, doors and anything else that moves are not in it. A room that
is not a box reflects slightly out of place, and what stands in the middle of a room worst of all. A
point light shows only where a lamp mesh glows: its glint is still worked out from the light itself.

## The decision: the running game takes the pictures

When a zone arrives, the renderer draws its volumes' six directions, a few a frame, and blurs them
into a cube map. Until a volume's cube is ready its surfaces look as they do with no volume.

| Way | Why not |
|---|---|
| The cook traces them on the CPU | The bake's triangles carry no texture, material or glow (`TriangleBvh`), and every surface bounces 0.35. A mirror would show a grey room. Giving the cook materials writes the mesh shader a second time |
| The cook draws them on a GPU | Cooks run without Vulkan, and what they write is hashed and must come out the same on every machine |
| Reflections found in the finished picture (screen space) | A pool mostly reflects its ceiling, which is off the screen. R6 adds it for what is on it |
| The room drawn again, mirrored | Costs the opaque pass once more for each flat surface, and serves no other |

It needs no new file and no cook step, and shows the lightmaps, materials and sky the game shows.
The cost is a few extra views after a zone loads, spread out by a cvar.

## Who owns what

| Thing | Owner |
|---|---|
| The box, its priority and where the picture is taken from | `ReflectionVolumeComponent`, beside `IrradianceVolumeComponent` |
| Which volumes hold a cube, which face is next, what is out of date | `ReflectionCaptureSchedule`, in `render/`. Values in, decisions out, no device |
| The view of one face | `RenderViewExtraction`, as for every other view, into a record of its own |
| Leaving out what moves | the mesh extraction, which already walks still and moving meshes apart |
| Drawing a face, and blurring a finished cube into its slot | `ReflectionCaptureFeature`, in the Offscreen phase after shadows |
| The cube array and its binding | `LightBindings`, beside the shadow cube pool |
| Which of two overlapping volumes wins | the CPU, by the order it uploads them in |
| Reflecting a direction off the box, and how strongly | `reflection_sampling.glsli`, used by the mesh shader and the fluid |

## Settled details

- **Slots are layers of one image**, eight cubes of 128 x 128 with 7 mips. A slot is written between two
  barriers on the graphics queue, as a point shadow's is, so earlier frames have finished reading it. No slot has
  to wait for frames to retire, and no descriptor is swapped.
- **Faces are drawn into one working cube** and blurred into the slot in one go when the sixth is done.
  A slot therefore holds one whole picture, or the last whole picture, and never five sides of one.
- **A new cube fades in** over a quarter of a second, by a weight in the volume's record, so metal does not snap
  when a room's picture is ready.
- **Faces are drawn the right way round.** The point shadow's face matrices mirror what they draw, which its pass
  undoes by turning culling about. The mesh pass does not, and would draw a room with its walls missing. A
  capture uses ordinary views, and the blur turns the picture over.
- **What a capture draws:** the sky and opaque and decal meshes that stand still. Not particles, not
  blended surfaces, not views through links, not outlines. Still means no `WorldTransformHistory`, not
  skinned, and `affects_baked_lighting` on, which a designer already turns off for what moves.
- **Lights in a capture** are those that stand still, chosen for the volume's place as for any view. A carried
  torch is not baked into the wall's reflection.
- **Their shadows** are asked for after every other view has what it wants, so a capture never costs the
  player's view one. A light still without one is kept if it stands in the box and left out if it does not, since
  it would shine in through the wall. The room is taken again when that light gets its shadow.
- **A capture reflects nothing itself.** Metal seen in a mirror is lit but dull.
- **Strength:** `F0 = mix(0.04, base colour, metallic)` with Schlick's rise towards grazing, times the
  material's `specular_intensity` and occlusion. The mip is chosen by roughness. In a volume the metallic part
  of a surface loses its diffuse light, by the same weight, or a mirror would be a mirror painted grey.
- **The view block** gains 48 bytes a volume: box least and slot, box most and weight, capture place. The
  count takes a pad. 7680 bytes become 8064 of the 8192 budgeted. It goes before the light images, whose unused tail
  is not uploaded.
- **Overlaps** follow the probe volumes' rule: priority, then the smaller, then the lower id. The CPU sorts the
  records, so a shader takes the first box a point is in. Coverage ends at the box, so fit it to walls and let two
  rooms' boxes meet in the doorway.
- **Boxes are not turned.** As with irradiance volumes, the entity's rotation is ignored, and Kyusu draws the
  box that counts.
- **Out of date** means the hash of what the picture depends on has changed: the volume; the still lights that
  reach it, with everything that shapes their light and whether each had its shadow; the lighting settings a view carries
  (`RenderLightSet`); and which zones are resident within its reach. The hash is taken with the first face. A change
  during a capture queues the volume again after it, so a flickering lamp cannot starve the later faces. Volumes are
  retaken in turn. Reloaded materials and textures, and `render.reflections.invalidate`, put every volume out of date.
- **Views through links** list the volumes of the zones they draw, as they list probe volumes.

## Limits

All go in `docs/renderer/constraints.md` with the ticket that adds them.

| Limit | Default | Past it |
|---|---|---|
| Volumes with a cube | 8, fixed: it sizes the image and the view block | those nearest the eye hold them; a holder counts as a quarter nearer, so two do not trade. The rest look as without a volume. Counted, and logged once at each end |
| Faces drawn a frame | 1, `render.reflections.faces_per_frame` | they wait; six frames and one blur a volume |
| Memory | 8 MiB for the slots, 1 MiB for the working cube, its depth *est.* 0.13 MiB; made with the first volume seen | fixed |
| Cost of a covered pixel | *est.* 0.1 to 0.2 ms at 1080p on the Intel GPU for a full view; limit 0.3 | the ticket does not merge |
| Cost of a face | *est.* under 0.5 ms on the Intel GPU; measured 0.42 ms with the blur, 0.08 ms without | the working cube is smaller |

## Tickets

Each is one pull request, passes `docs/code-checks.md` with no complexity entry raised, and lists what it
removes.

### R1. The CPU says which probe volume wins

- **Done.** `AppendActive` sorts a view's probe volumes by the overlap rule, and `SampleProbeAmbient` takes the first that
  covers the point.
- **Removes:** the tie-break loop every lit pixel runs, and the priority, size and id it carries. Every golden exact.
- **Measured:** the opaque pass on the Intel GPU at 1080p, a full view inside every volume: 2.70 to 2.62 ms with two
  overlapping volumes, 3.99 to 3.15 ms with eight.

### R2. A volume, and what decides its captures

- **Done.** `ReflectionVolumeComponent`, its box in Kyusu, and `ReflectionCaptureSchedule` with its tests: nearest eight, the
  quarter's grace, turn-taking, out of date by each cause, a zone that leaves in the middle, the same answers from
  the same inputs.

### R3. The picture, sharp

- **Done.** The cube array in `LightBindings`, `ReflectionCaptureFeature`, still things extracted alone
  (`RenderExtractionSystem::ExtractStill`), and the debug view `reflections` with two goldens that see all six faces.
- **Removes:** the scene scope `LinkedViewRecorder` built for itself, now `SceneViewScope.h`, and the second way
  `LightBindings` cleared and parked an image, now `CreateCleared`.
- **Differs from the plan: a capture asks for no shadows at all.** It draws each light with the slot it already holds.
  Asking last would still have moved slots about, and what a light outside the view would get is a slot the view may want
  the next frame. The room is pictured again when a light gets its shadow, as planned.
- **Measured** on the integrated Intel GPU (RPL-P, 1280 x 720, `golden_reflections`, a room of one lamp and thirteen meshes): a face
  takes 0.06 to 0.17 ms of the frame that draws it, and nothing afterwards.
  Hashing the volumes is work of every frame: 8 us of processor time for 8 visible volumes each reached by 4 lights, 16 us by
  16, and 170 us for 64 volumes and 16 lights (optimised build). Should a level come near the last, hash each light once a frame.

### R4. The picture, blurred by roughness

- **Done.** `ReflectionBlurPass` writes a slot's seven levels from the working cube, and the debug view `reflection_blur` shows
  them all at once, with a golden.
- **The blur is the lights' highlight**, `SpecularExponent`, rather than the usual microfacet curve: a lamp and its reflection
  then look equally wide on the same surface.
- **Removes:** the copy into the slot; the views `LightBindings` kept for the point shadow cubes, now
  `VulkanImageService::GetPartView`; that service's own handle slots, now `HandlePool`; the descriptor setup
  `SkinnedPosePass` had to itself, now `ComputePassLayout`; and the roughness of a highlight written out in four places.
- **Measured** on the integrated Intel GPU (RPL-P, 1280 x 720, `golden_reflections`, a face a frame, eight runs, other work on
  the processor): the frame that finishes a picture takes 0.35 ms more than one that draws a face, 0.42 ms in all. The
  copy took 0.05 ms more. Nothing afterwards.

### R5. Surfaces that reflect

- **Done.** The mesh shader and the fluid reflect the room by `reflection_sampling.glsli`, which a game's own shaders may
  include too, with goldens of a mirror, brushed metal, a floor and water. The volume is on Kyusu's create list.
- **From the review of R3.** A picture goes into its slot in a frame of its own, so that the views of that frame already say
  where it was taken from.
- **Removes:** the fluid's own rise of reflectance towards grazing, now `SchlickRise`. And a material without an ORM texture
  was never metal, whatever its `metallic_factor`; it is now as metallic as that says.
- **Differs from the plan:** a rough surface's reflectance rises to `1 - roughness` and not to 1, or a painted wall would be a
  mirror at its far end.
- **Measured** on the Intel GPU at 1080p, against the shaders before it at the same clock: the lit surfaces of a view that is
  all inside a volume take 17% more, 0.27 ms of 1.6 ms at full clock, and a fluid's surface 7% more. A level with no
  volume takes nothing more, having shaders without the reflecting, and looks the same to the last bit.

### R6. Water looks in the frame first (built)

Asked for by the owner on seeing R5, 2026-12-25: what stands in the middle of a room is reflected out of place, and what moves
is not reflected at all.

- The fluid follows its mirrored ray through the scene's depth, and takes the scene's colour where the ray meets something
  on screen. It already reads copies of both for what lies under it. Elsewhere, and towards the edges of the screen, it
  shows the room's picture.
- In a view with no copies, a linked view or an editor one, it shows the room's picture alone.
- Goldens of a post and a moving thing standing at a pool. Measured on the Intel GPU before it merges, and its limit set
  with the design.
- **Differs from the plan:** the search is a pass of its own at half the size. In the water's own shader it made the whole
  shader run on 8 pixels at once instead of 16, which doubled the water's cost whatever the number of steps.
- **Cost**, Intel integrated, 1920x1080, a view half full of water: the water takes 41% more seen low along it and 31% more
  looked down on, about 0.5 and 0.3 ms at full clock. Of the pass 70% is the search, a fifth the room's picture, and the
  rest fixed. With it off, or in a view that has none, the water costs 1 to 2.5% less than before.
- **Then decided from what it costs:** the same for floors and metal, which is R7.

### R7. Polished surfaces look in the frame too (built)

Asked for by the owner on seeing what a rough version showed and cost, 2026-12-26, with a setting of its own so that a slower
machine can do without.

- Smooth opaque surfaces are drawn again once the copy of the scene is made, and only what the search changes is added.
  Brushed metal keeps the room's picture: the screen has no blurred one.
- The search looks twice, 12 coarse steps and then the one that met something in five finer ones. It places a crossing as
  finely as 60 steps would, and only a ray that meets something pays for the five. The water gains it too.
- **Removes:** the mirrored stage's own pipeline builder and draw, now shared by both second stages, and the reading of a
  material's roughness and metal in the mesh shader, now `SurfaceOfMaterial`.
- **Measured** on the Intel GPU at 1080p: 0.58 and 0.49 ms in the views of `polished_floor_on_screen` and
  `polished_metal_on_screen`, against opaque passes of 1.96 and 2.00 ms; 1.19 ms of 3.86 with nothing but polished
  surfaces in view, the copy of the scene included. Recording it takes the processor about 0.01 ms.

### R8. In Kyusu's viewports (built)

- The same feature over the editor's own scene, so the designer sees it without pressing Play. An edit to a brush
  or a material in reach puts a volume out of date.
- What decides and fills the faces is now `ReflectionCapturePlanner`, which knows no ECS; the game and Kyusu each list what
  it needs. The picture's hash takes parts with bounds, zones for the one and blocks of surfaces for the other.
- **Removes:** the walk of a world inside `StillLights`, the main view inside `ReflectionCaptureFeature` and
  `FitsBesideMainView`, the pipeline's own log of volumes without a cube, and the copy of a placed mesh's draw that `LiveDecals` was handed field by field.

## Review

Two rounds with Gemini, 2026-12-23. The first chose between the ways before seeing this plan and also came to
capturing in the game. The second read the plan.

| Finding | What became of it |
|---|---|
| Slots need the probe volumes' retiring table | withdrawn in round two: one fixed image and a barrier are enough |
| Point shadow face matrices would cull the walls | taken: ordinary views |
| Leaving out lights with no shadow leaves a new room black for good | taken: ask last, keep those in the box, retake later |
| The hash misses ranges, cones and settings; carried lights and restarts thrash it | taken |
| The record cannot break ties by id | taken: sorted on the CPU, and the probe volumes with it |
| Three of the first draft's removals removed nothing | taken: replaced or dropped |
| Shared helpers before there is a second user; the picture ticket too big | taken: R1 is now one that stands alone, and R3 is split |
| Metal snaps when a cube is ready | taken: it fades in |
