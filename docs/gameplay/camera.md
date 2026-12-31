# Cameras

The engine's camera vocabulary is small on purpose: a component that says an
entity is a camera, a service that says which one is active, components that
say what a camera leaves out of its picture and whose view it presents, a
query, and presentation effects that move, roll or widen the view without moving
the camera. How a camera is placed, what it follows, and whose input turns it
are a game's decisions, made in the game's systems.

## Mechanisms

- `CameraComponent` (`components/CameraComponent.h`) -- projection parameters
  on an entity with a transform. Authored in scenes.
- `ActiveCameraService` (`components/ActiveCameraService.h`) -- a world
  resource naming the entity rendered from. The engine never sets it; a game
  does, and clears it in `OnShutdown`. With none active, or with an active
  entity that has died, render extraction draws nothing and does not fail.
- `CameraExclusion` (`camera/CameraExclusion.h`) -- on a camera entity, the one
  entity that camera does not draw. Runtime-only: what a camera excludes
  follows from who is looking through it. Read by `render/extract/Camera.cpp`;
  a dead excluded entity excludes nothing. Where a world link shows the entity a
  second time, only the image the eye stands in is left out: a first-person player
  walking through a link does not see the half of their body around the eye, and
  does see their body through a link that looks at it, or their far half coming out
  of an exit in sight (`docs/renderer/straddling-meshes.md`, "What a camera
  excludes").
- `CameraSubject` (`camera/CameraSubject.h`) -- on a camera entity, whose point
  of view it presents: the pawn a first-person eye sits in, or the body an orbit
  boom follows from outside it. Runtime-only, set with `SetCameraSubject` by the
  camera policy. Presentation effects meant for one viewer reach only the view
  their subject owns (`CameraViewIsOwnedBy`); a camera that names no subject
  presents its own.
- `FirstAuthoredCamera(world, partition)` (`camera/CameraQueries.h`) -- the
  first `CameraComponent` in a storage partition, for a level that authors its
  own view.
- Presented effects -- shake, field-of-view scale, bob and tilt -- below.

There is no rig, no mode, no follow system: those were one game's camera
written into engine vocabulary, and they are gone.

## Camera policy is the game's choice

The engine ships three cameras in the pawn kit (`docs/gameplay/pawn-kit.md`). A game
registers the one it wants, or none and writes its own:

**First person** (`FirstPersonCameraSystem`, `pawn/FirstPersonCameraSystem.h`). The pawn prefab
places a camera as a child of the body. When the local control subject changes,
the system finds that child, makes it active, and gives it
`CameraExclusion{body}` and `CameraSubject{body}`. Each frame it writes the child's local pitch from the
body's `LookOrientation` plus whatever look input has accumulated since the
last tick; yaw and position come through the transform hierarchy from the body,
which `AimFacing` already turns. A crouching body's eye is drawn at its
`CharacterCrouch` height, and a body in a seat leans with what it sits in, from its own up. While
the body is still drawn before a crossing that tilts it, or, seated, before any
crossing of it or its seat, the camera keeps the pose it went in with. The camera is part of the body's authored
content, so it travels with the prefab.

**Orbit** (`OrbitCameraSystem`, `pawn/OrbitCameraSystem.h`). The game makes
its own camera entity in the persistent partition and places it every frame at
a fixed boom behind a pivot above the driven body. The look action (`LookInputBinding`) turns the
orbit and only the orbit; the body does not aim. Its camera's `CameraSubject`
is the body, so effects for that player reach the boom. `OrbitSteeringSystem` reads the orbit's yaw
back out of one resource, so the two agree. The orbit's yaw, its pitch and the pivot's height are measured in the
body's gravity frame, so on a wall it circles the body's own up, and the stick pushes along the wall the way the
picture has it.

The boom is a spring arm (`docs/spatial/spring-arm.md`) with a small ball at its
end. A wall or a crate in the way shortens it at once, and it comes back out
smoothly. Characters do not stop it.

At a world link (`docs/zone/links.md`, "Cameras"), the boom is a line of sight
continued through the first aperture it enters, so just after the body crosses,
the camera stands on the side it came from and looks through the aperture at
it; as the body walks on the boom stops reaching back and the camera follows it
over. After a link that tilts the body the boom eases upright rather than turning at once
(below, "On a boom"). When the body's `RelocationSerial` changes, the orbit's yaw and pitch turn as the
body's own aim would (`FollowRelocations`), read from the body's
`RelocationTurns` when it carries them and otherwise from the frame's
`FrameRelocations`, so a held stick keeps pushing the way it pushed. Steering
takes the turn at the head of its tick, and the camera draws the boom in the
yaw of the serial the body is drawn after (`DrawnOrbitAim`), and in the gravity frame of that serial
(`DrawnOrbitFrame`), so neither waits for the other and a body still drawn before a link that took its gravity
along has its camera about its old up. A boom passing beside an aperture's rectangle stops at the wall
around it. The continuation presumes a view drawn through the aperture (`docs/zone/links.md`,
"Cameras"); without one the camera shows the recess wall for up to a boom's
length after a crossing.

**Authored** (`AuthoredCameraSystem`, `pawn/AuthoredCameraSystem.h`). The level authors the
camera. When the play zone attaches, `FirstAuthoredCamera` on that partition
becomes active; when it detaches, nothing is. Nothing follows anybody. Cutting
between several authored cameras as the player crosses a threshold is the
obvious next step and deliberately absent.

### Whose up

A camera that follows someone goes by that one's up, never the World's:

| What | By which up |
|---|---|
| First person | the body's, which it hangs from; in a seat it leans from there to the up of what the body sits in |
| Orbit, its boom, its steering and its righting | the body's gravity frame, which is the vehicle's while they sit in one |
| Authored, and a camera a game places by hand | the level's or the game's: it follows nobody |
| Shake, bob, tilt | the camera's own axes |
| Righting | from the way a link left the view to the way the camera is placed |
| `KeepEyeClearOfFluid` | the World's: a fluid's surface is level in the World |

## Writing one

A camera system is an ordinary `FrameUpdate` system. It reads the presentation
snapshot (`InputActionState::Frame()`), never the tick record, and declares no
ordering edge against input resolution (see [input.md](input.md), "Reading
actions"). It owns which entity is active and clears it when its subject goes
away. It reads whatever simulation state it presents -- an orientation, a
position -- and writes the camera's transform; it does not write the simulation.

Smoothness is the engine's job, not the camera system's. Simulation runs at a
fixed rate the display does not share, and meshes are drawn between ticks from
`WorldTransformHistory`; a camera drawn from a tick pose would step against
them every frame. Three mechanisms make that hard to do by accident:

- a child of an entity with history is composed, in the presentation domain,
  from the parent's *interpolated* pose (`PropagateTransforms`), so a parented
  camera is drawn where its body is drawn and keeps its frame-fresh local pitch;
- a camera carrying its own history is extracted from that history at the
  frame's alpha (`CameraRenderDataSystem::Build`);
- a system placing a camera relative to an entity reads
  `PresentationPoseOf(world, entity, ctx.Presentation.Alpha)`, never that
  entity's `WorldTransform`. The orbit camera does.

The way to reintroduce the jitter is to read a followed entity's
`WorldTransform` in `FrameUpdate`; `PresentationPoseOf` exists so there is no
reason to.

## Camera shake and field-of-view scale

Five presentation effects change what the active camera shows without moving
the camera. Shake and field-of-view scale are started by content; bob and tilt
follow the camera's subject, and righting a crossing of its rig (below). Shake
and scale are cosmetic verbs a cue presentation, an animation event or a
response names, so a game adds one in data and writes no camera code. Each
machine that presents runs its own: the cue that asked for one replicates as
cues do (`docs/gameplay/abilitykit.md`, "Presentation"), and the effect itself
is local, never replicated and never read by the simulation.

| Verb | Kind | What it does |
| --- | --- | --- |
| `camera.shake` | instant | shakes the view once by a `camera.shake` profile |
| `camera.shake.hold` | lease | shakes it by a profile while held, then releases |
| `camera.fov_scale` | instant | multiplies the field of view for a moment |
| `camera.fov_scale.hold` | lease | multiplies it while held, then eases back |

They are separate on purpose. A shake moves the view's pose; a scale changes
its projection. A player can turn either off without the other
(`camera.shake.scale`, `camera.fov_scale.intensity`, both player settings), so
something a game makes readable through one still reads when the other is off.

**The envelope** (`presentation/EffectTiming.h`) is shared: `attack`, `hold`
and `release` seconds on smoothstep ramps. A held effect rises over `attack`,
stays at full strength for as long as its lease is held (`hold` does not
apply), and on release falls from wherever it had reached.

**Time** is the fixed clock's: the last completed tick plus the frame's alpha.
An effect started by a tick's presentation is zero seconds old once that tick
has run. The same instant is the same shake at any frame rate, and a suspended
simulation (the pause menu) stops tick and alpha together, so effects freeze
and resume where they were.

**Whose view.** Both verbs take an optional `subject`. With one, only the view
whose `CameraSubject` is that entity presents the effect: a pawn's landing
shakes its player's view, not a spectator's or another player's. Without one,
every view does, which is what an earthquake wants.

### Shake profiles

A `camera.shake` data asset (`camera/CameraShakeProfile.h`):

```json
{
  "noise": { "rotation": [1.2, 0.6, 0.8], "translation": [0.02, 0.03, 0.0] },
  "kick":  { "rotation": [-1.5, 0, 0], "translation": [0, -0.06, 0] },
  "frequency": 18,
  "attack": 0.0, "hold": 0.04, "release": 0.3,
  "falloff": { "inner": 2, "outer": 12 }
}
```

Rotation is pitch, yaw and roll in degrees (positive pitch looks up);
translation is metres along the camera's right, up and back. `noise` is how far
each axis oscillates, at `frequency`; `kick` is a fixed displacement in one
direction. Both are scaled by the envelope, so a recoil is a pitch kick with no
attack and a short release, a landing a downward kick with some noise, and an
earthquake noise held by a lease. Noise is one-dimensional gradient noise per
axis, a pure function of elapsed time and the verb's `seed`.

`falloff`, with the verb's `point`, weakens the shake linearly from `inner` to
`outer` metres from the camera. A profile is refused when a value is not finite,
a time is negative, noise has no frequency, the frequency exceeds 120 Hz, or the
falloff is not `0 <= inner < outer`.

Every shake presented this frame is summed, then bounded per axis by
`camera.shake.max_angle` and `camera.shake.max_offset`. At most
`CameraShakeState::kCapacity` run at once; a new one replaces whichever
contributes least.

### Field-of-view scale

`camera.fov_scale` takes `scale`, the multiple of the camera's own field of view
at full strength (below one narrows, above one widens), and the envelope's three
times. A multiple rather than an angle, so a camera whose field of view a game
or a player set keeps it. Several multiply, the product held within
`kCameraFovScaleMin` and `kCameraFovScaleMax`. It applies to perspective cameras.

### Bob and tilt

Two more effects move the view, and no content starts them: a camera carries
them as authored components and they follow its subject. Each has its own player
setting, `camera.bob.scale` and `camera.tilt.scale`, so someone made queasy by
one can turn it down and keep the other.

- `CameraBob` (`camera/CameraBob.h`) drops the view at each footfall of the
  subject's stride and sways it a little to each side over a stride: `drop` and
  `sway` in metres at full strength, `full_speed` the ground speed that reaches
  it, and `response` the seconds the strength takes to follow a change of speed
  or footing. It moves the view and never turns it, so what is centred stays
  centred. The stride is the subject's `StrideCycle` (`components/StrideCycle.h`),
  which movement counts by distance over the ground for a subject that carries
  one and whose movement profile gives it a `stride_length`
  ([movement.md](movement.md)). A subject in
  the air, or counting no strides, does not bob, and a camera that bobs reads the
  same cycle a held model's rig can, so the two keep step.
- `CameraTilt` (`camera/CameraTilt.h`) rolls the view into the subject's
  sideways motion, up to `max_roll` at `full_speed`, following it over
  `response` seconds. The motion is read from where the subject is drawn from
  one frame to the next, so anything that carries it sideways tilts the view:
  running, an air strafe, a push. A frame across which the subject's drawn
  `RelocationSerial` changed (`PresentationSampleOf`) is a jump, a link
  crossing or a teleport, and tilts nothing; motion of any speed otherwise
  tilts.

Both ease on the fixed clock's presentation time (`CameraEffectStep`), so they
follow the same at any frame rate and hold still while the simulation is
suspended. A camera that becomes active starts from where its subject is, with
no ramp from the camera before it.

### Righting

A character that crosses a link that tilts its own up comes out standing
(`docs/zone/links.md`, "Crossing upright"), so the view its camera is placed in turns
over at the plane. `ViewRighting` (`camera/CameraRightingState.h`) draws the view
where the link carried it and eases it to the placed one. No content starts it. What is
left of it at a time is a pure function, `EaseLean`, of the difference at the crossing
(`LeanAfterCrossing`) and the seconds since: the turn by the shortest way and the eye in
a straight line, both on one smoothstep, whole at the plane and zero, with no speed left,
at the end.

Those functions and the queue of crossings (`LeanFollower`) are in `world/transform/PoseLean.h`.
They work on any pose drawn on a body, from plain values: the crossing, its time, its serial and
where the pose was on the body. A frame queues the crossings made since the last one
(`QueueCrossing`) and then asks once for the lean to draw (`Ease`), by the time and the serial the
body is drawn after. A crossing waits until the body is drawn past it, and the lean is eased from
the last one passed. `ViewRighting` is what a camera adds: which camera and rig to follow, when to
start over, where the view was last placed on the rig, and what each crossing was. A queue holds 4
crossings (`LeanFollower::kMostCrossings`), the one eased and those waiting. One the rig is drawn past
takes the place of all before it, so any number made in one frame fits, and at most one tick's is ever
waiting. The exception is a camera under a part with a transform history of its own that joined the
body after it had crossed links: the part's serial is behind, so the crossings wait. A view that runs
out of room stands where it is placed. It is counted (`ViewRighting::Refused`), and for the presented
camera logged once when a run of such frames starts and once when it ends
(`CameraRightingState::ReportRefusals`).

- **Whose view.** A camera that hangs from what crosses is followed by the World resource
  `CameraRightingState`, from where the camera is drawn; its rig is the top of its chain of
  parents. A camera its own system places is followed by a `ViewRighting` that system keeps,
  from a `PlacedView`: the rig and where the view is put on it before any link carries it. The
  system applies the lean itself (below, "On a boom").
- **What starts it.** Each frame it compares the `RelocationSerial` of the camera's rig
  with the last it followed. A crossing recorded in
  `FrameRelocations` is read from its record, and counted from the moment in the tick it
  happened, so the curve is the same at any frame rate. One a client had not predicted has
  no record: the turn comes from the owner's `RelocationTurns` (`TurnRecordAt`), and the count starts
  when the rig is drawn at its new pose, which `PresentationSampleOf` reports by its serial. Until the tick after the
  correction the rig is drawn where it was, however many crossings it was told of, so none of them starts before then.
  For a rig another
  machine moves both come from the frame's `MirroredCrossing`, counted from the tick that first draws it past.
  Of several crossings in one frame, each starts from the rotation the one before left the rig at.
  A crossing told of does not say what that was: an upright link turned the rig as it turned the
  world, and a tilted one makes up the rest of the way to where the rig is found next.
  A link that keeps the rig's own up starts nothing, nor does one that takes its gravity along (`docs/zone/links.md`, "Carrying
  gravity"): the rig turns whole and the view with it. Either crossed while a view is still righting
  carries what is left across, whether it was recorded or told of.
- **Where it ends up** is wherever the game's camera system places the camera, so nothing
  here knows of an aim or its limits. The difference is taken off the first place drawn
  past the plane. A pitch the player makes in that one
  frame is eased in with it; after that their input moves the view as ever.
- **What it looks like** depends on how the link turns the aim (`docs/gameplay/relocation.md`,
  "Aim"). Out of a wall after falling into a floor, the view only rolls about what it looks at, and
  pitches by what the limit took. Into a wall, out of a floor or a ceiling, it turns exactly a quarter
  turn about one level axis, the one the link tilted the world about, whichever way the player looked:
  it goes in level, is drawn looking at the ceiling or the floor as the link carries it, and
  comes down or up to level. It never spins.
- **The eye** starts where the link carried it, behind the exit by up to its height over
  the centre, and is drawn through the opening until it is past the plane
  (`docs/renderer/linked-views.md`, "Choosing views"). What the body was moved by to find
  room is eased with it rather than made within the tick.
- **What drops it.** A serial that went back (a prediction taken back), a jump that is no
  crossing (a teleport), another camera, a rig that is another entity, and more time than
  the righting takes without the view being drawn.
- **A second tilted crossing** starts over from what is drawn. A system that draws the lean its
  own way hands its follower the turn it drew last frame off its placed view
  (`PlacedView::TurnDrawnLastFrame`), and that turn is carried rather than the lean as
  `EaseLean` would draw it.

`camera.righting.seconds` (0.3, from 0 to 2, a player setting, held by `CameraRightingState`)
is how long it takes for every view righted. Zero turns the view at the plane, for someone who
would rather not see it roll.

The eye starts behind the exit by up to its height `h` over the rig's root, and comes past the
plane as the body moves on. Taking `T` for the righting time and `s` for the smoothstep, that
is at the time `t` when `speed * t = h * (1 - s(t / T))`. By then the lean has moved the eye
sideways, towards the edge nearest the body, by `h * s(t / T)`. The eye passes the plane
inside the opening while that is less than the body's radius, so the slowest speed that keeps
it inside grows with `h`: 3 m/s for `h` of 0.7 m, a radius of 0.3 m and the default time.
A body that fell in from standing on the rim is faster than that at any gravity near the
world's. A slower one at the very edge can pass the plane beside the opening for a few frames
(`docs/deferred.md`, "An eye righted through an opening at a crawl").

A world with no link costs one resource lookup a frame for each view followed. Otherwise the
cost is a few pose reads and component lookups for the active camera, and for an orbit's boom.

A camera system that writes its own pitch from a `LookOrientation` should hold it while
`IsDrawnBeforeTiltingCrossing` (`world/transform/PresentationPose.h`) is true: the crossing
turns the look on the tick, and the body is drawn on the near side until the moment in that
tick it crossed. After a correction that made the crossing it is true until the next tick's capture.
The first-person templates do, at the cost of a lookup a frame. A game
camera that leaves the hold out has its pitch pop for a frame or two around the crossing,
and nothing worse: the lean is taken off wherever the camera is placed once the body is
drawn past.

The body rights itself too, for the same time (`docs/gameplay/relocation.md`, "Righting a body"). A
view is put on its body where that is placed (`PlacedPoseOf`), not where it is drawn leaning, so it
leans once, by its own lean. The eye comes upright in a straight line and the drawn head on an arc,
so half way through a quarter turn the eye is about 0.2 m inside the head. A first-person camera
leaves out its own body, so only its shadow and what is seen of it through a link could show that.

A view that follows a character another machine moves rights itself the same way, from the turn that
machine is told of (`docs/gameplay/relocation.md`, "Righting a mirrored body").

#### On a boom

The orbit camera (`OrbitCameraSystem`) keeps a `ViewRighting` for its boom. The
view it puts on the body is the boom before links: placed at the pivot, turned to the drawn
aim. The lean then moves the pivot to where the link carried it and turns the boom, so the
first picture past the plane is the one carried through. It is applied before the boom is
continued through links: once continued, the camera may already be on the near side, and a lean
taken there would be off the wrong side's pose.

- The turn is eased in the orbit's own angles, and the boom stays within its pitch limits.
  When a lean starts being drawn, the boom it carried is read once as pitch, yaw and roll, the
  pitch held within the limits (`BoomLeanOf`), and kept as the difference from the upright aim,
  the yaw the shorter way round. Each frame the boom is the upright aim plus the share of that
  difference still left (`LeanedBoom`, with the share from `ViewRighting::EasingFor`: the same
  smoothstep and time as the eye's). The pitch then always lies between two pitches within the
  limits, so it never steps or wraps, and a picture a floor-to-floor link turned over unwinds its
  roll. Reading once keeps a carried boom near straight up or down from swapping its yaw and roll
  between frames.
- Where the carried picture is past a limit, the first frame is pitched back to it; the boom goes
  nowhere the orbit cannot. A carried boom looking back past straight up or down reads as one
  looking the other way, rolled over, and swings round the body as it unrolls.
- A second tilted crossing mid-ease carries the boom drawn last frame, as its turn off the upright
  boom (`OrbitRighting::TurnDrawn`), so the picture goes on from there; the new lean is then read
  as above. One taken back drops it.
- The arm reaches from the upright pivot, as the orbit's own boom does, to wherever the lean puts
  the camera (`BoomReach`): the pivot the link carried can still be behind the exit's plane. Walls
  shorten a leaned boom as they do any other.
- A lean that is settled places the camera exactly as an orbit with no righting does.

The lean is a fixed set of differences in pitch, yaw and roll, read once, off whatever the aim
becomes during the ease. Neither the orbit's aim nor its steering reads it: input turns the orbit as
ever, the pitch is held within the limits again each frame, and nothing reads the lean again.

### Holding the eye off a surface

`CameraClearance` (`camera/CameraClearance.h`), on a camera entity, is a plane the presented eye
and its near plane stay in front of. `NearPlaneReach` is how far off that is for the way the camera is turned and the
field of view it is drawn with: 7.5 cm over a level surface for the default camera looking level, about twice that at
the most. It is applied after the shake, bob, tilt and righting, so none of them carries
the eye across, and before the eye is carried through a link. Like them it moves the view and not the camera.

`KeepEyeClearOfFluid` (`camera/FluidClearance.h`) writes it for the surface of a
[fluid volume](../physics/fluid-volumes.md) straight over or under the eye, so a picture is never half under. A camera
policy calls it each frame with where it places the eye and the point it watches; a plane it stops writing stays. The
eye changes sides once it is 3 cm past the surface, so one resting there does not flicker between the two, and steps
across the near plane's reach on both sides in that frame. It goes under only when the point it watches has too. In first person that
point is the eye; for a boom it is the pivot, so an orbit camera stays above until the body is under. The
horror template, whose cameras are placed by the level, does not call it.

### Where they apply

Publishing the frame's presented view (below) advances the effects to the
frame's presentation time and sums them for the camera about to be drawn
(`PresentCameraEffects`, `camera/CameraEffects.h`), so nothing runs where no
window presents. `CameraRenderDataSystem::Build` then composes the shake, bob and
tilt into the pose it draws from, in the camera's own space (each is a
`CameraViewOffset`, and they add), on top of what is left of a righting, and
scales the field of view it projects with, then holds the eye off any `CameraClearance`. The camera's transform is never written,
so aiming, traces and anything else that reads it see the camera where the
simulation put it. The frustum is built from the moved view, so culling agrees
with what is drawn.

That view is `PresentCameraView` (`camera/PresentedView.h`): the moved pose, the
offset that moved it, and the scaled, clamped field of view, which `Build` draws
from and anything laid over the frame reads too.

### Holding something in the view

A child of the camera keeps its place in the world while the view moves around
it, unless it carries `InheritsPresentationOffset`
(`world/transform/PresentationOffset.h`). Publishing the frame writes the active
camera's offset into its `PresentationOffset`, and presentation propagation
composes a child that inherits it from the moved view rather than from the
camera: a held weapon or a pair of arms stays where the picture is, through a
recoil, a footfall or a lean, and anything mounted on it follows. The offset
is measured from the camera as it is drawn, leaning with its body. Simulation
propagation never applies it. `PresentationPoseOf` composes the same
offset, the one written when the last frame was published. A camera that stops
being presented carries an identity offset. Because aiming reads the unshaken camera, a reticle at
the centre of the screen misreports the aim during a shake; one that follows it
projects the camera's forward through the presented view with
`ProjectDirectionToViewport` (`render/CameraProjection.h`).

## The presented frame

Once a frame, after its ticks and every FrameUpdate system and before UI layout,
the engine publishes `PresentedFrame` (`camera/PresentedFrame.h`): the active
camera, its pose blended to presentation time (`Placed`), the presented view,
the projection, the extent and the matrices. Render extraction draws the frame
from that snapshot, and `PresentationUpdate` systems -- the schedule phase that
runs right after it is published -- lay overlays out against the same one. So a
marker, a leader line or a reticle placed there lands on the picture of its own
frame, effects and interpolation included. Placed in FrameUpdate it would read
the view of the frame before.

```cpp
void PresentationUpdate(PresentationUpdateContext& ctx)
{
    const ViewportRect window{ .Offset = {}, .Size = { width, height } };
    const ViewportProjection at =
        ProjectWorldPoint(ctx.Frame, window, PresentationPoseOf(ctx.Entities, target, ctx.Frame.Alpha).Position);
    if (at.Placement == ViewportPlacement::Visible)
        Place(marker, at.Position);
}
```

`ProjectWorldPointToViewport` (`render/CameraProjection.h`) is the one
world-to-overlay mapping: perspective and orthographic, a rectangle with an
offset in the caller's own units, and a placement of `Visible`,
`OutsideViewport` (in front of the camera, not drawn) or `BehindCamera`, with an
`EdgeDirection` that points the right way even behind the camera.

The snapshot is a copy, and publishing it writes nothing the simulation's side
of the frame reads. `WorldTransform` is still written by presentation
propagation during extraction, as before, so audio and gameplay see exactly what
they saw before it existed. Where an entity is drawn comes from
`PresentationPoseOf` (`world/transform/PresentationPose.h`), which composes it
from the same inputs propagation will and is right at any point after the ticks.
Joint attachments are the exception: they are placed during extraction, so an
overlay that follows one reads its pose from the frame before. An overlay that
follows a socket reads `PresentedSocketPose` instead, which is this frame's
([attachments.md](attachments.md#placement)).

`PresentationUpdate` systems see the Visible partition set, the one extraction
draws from, and a read-only `Frame`; anything that drives simulation or consumes
input belongs in FrameUpdate. A host that draws nothing (empty extent) publishes
an invalid frame and presents no camera effects. `PresentedFrame::Publication`
counts publications into the World: one per frame unless extraction had to
resolve again after overlays laid out. A viewport rectangle has the aspect of the
view it shows, in the caller's own units (pixels or HUD layout units).

A change after publication -- a UI action that switches the active camera --
shows the next frame. Extraction publishes again only when the camera it would
draw is no longer the one the snapshot holds, so the picture never shows a
camera that is not active.
