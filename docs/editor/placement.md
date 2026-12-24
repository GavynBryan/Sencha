# Placement

How the Level workspace puts something down: a prefab, an empty entity, a
new entity carrying one placeable component, or a chain of a prefab. The Entity
tool (`PlaceTool`), the Chain tool (`ChainTool`), a file carried in from the
shelf, and a file dropped on the views all go through one pipeline, so what the
views show before the placement is made is exactly what making it writes.

## The pipeline

| Stage | Owner | Where |
| --- | --- | --- |
| What is under the pointer | `PickingService` (brush surface, body, grid point) | `viewport/Picking.h` |
| Where a placement belongs, and on what | `PlacementLandingAt`, `SiteOnBrushOrGrid` | `document/placement/PlacementResolver.h` |
| The frame it turns in | `PlacementSite`, `PlacementTransform` | `document/placement/PlacementSite.h` |
| What the component placed asks for | `PlacementRulesOf` | `document/placement/PlacementRules.h` |
| Aiming a subject where the pointer lands it | `AimPlacementAt` | `document/interactions/PlacementAiming.h` |
| Facing the pointer | `PlacementTurn::FacingToward` | `document/placement/PlacementTurn.h` |
| The one pending placement | `PlacementSession` | `document/placement/PlacementSession.h` |
| Whether the document takes it | `PlacementRefusal` | `document/placement/PlacementCommand.h` |
| Making it, as one step | `MakePlacementCommand`, `PlacePending` | `document/placement/PlacementCommand.h` |
| A chain: its link, its layout, its entities | `ReadChainLink`, `PlanChain`, `BuildChain` | `document/placement/ChainPlan.h`, `ChainBuild.h` |
| Its marks | `AppendPlacementMarks` | `overlay/PlacementMarks.h` |
| Its ghost | `PlacementGhost`, `SceneSourceStage` | `render/` |
| Its picture on the wall, for a decal | `PendingDecal`, through `LiveDecals` | `render/` |

Picking only finds hits. Deciding where a placement belongs given those hits
is the resolver's: the nearest surface and otherwise the grid, standing upright
unless the card says to [align to the surface](#aligning-to-the-surface). On a
surface it snaps across the surface at the surface's own height, on the same
lattice as the working grid (`GridThrough`, which the brush tool's surface-rest
creation uses too), so a placement on a raised floor lands on grid lines just as
one on the ground does.

An entity's collider nearer than the surface is landed on instead, by its real
shape and where the pointer meets it. A dynamic body moves, so it is met exactly
and is on no lattice, and so is a ball or a capsule, whether or not it moves. A
box that cannot move is level like a brush, and snaps across the way its surface
faces. Both are seen only as far as a brush is.
A sensor, and anything hidden or locked, is passed through. So is a mesh with no collider: what is placed on it, a decal
too, goes on whatever is behind it.

## One pending value

`PlacementSession` lives in the workspace's per-document interaction state
(`WorkspaceInteractionRuntime`, reached by tools as `ToolContext::Placement`)
and is cleared with it: on a rebuild of the editing stack (document open,
focus change) and by `ClearTransient`. It holds a `PendingPlacement` --
subject, site, what it landed on, yaw, and the `Transform3f` computed from
them once, when the site or yaw changes -- and a phase:

| Phase | Meaning | Left by |
| --- | --- | --- |
| Idle | nothing pending | `Aim` |
| Aiming | the placement follows the pointer | `Withdraw`, `BeginTurn`, `Commit`, `Clear` |
| Turning | its site is held, its yaw follows the pointer | `CancelTurn`, `Commit`, `Clear` |

A transition that does not apply in the current phase does nothing; in
particular nothing re-aims a turn, so a turn keeps the subject and the site it
began with.

The ghost and the marks read the session; they never hold a copy. `Commit`
hands back the pending value exactly as it was shown, and `PlacePending`
builds the command from that value. Nothing re-targets on release: a click
commits what the hover settled at the press, a turn commits its last yaw, and
a carry commits where the pointer last was over a view.

The document judges a subject when it arrives in the session, when it comes
to something else to land on, and again when the command is built. `EditorDocument::CanPlaceSceneSource` is the owner of
the scene rules -- it resolves, and it is not the document's own source -- so
the Entity tool, a carry and a drop are refused alike. A refused placement is
marked in the warning colour and the tool's hint says why.

## What a component asks for

Most components ask only for a spot: they stand there at their defaults. One that asks for more has a row in the
table of `PlacementRules.cpp`, and the tool, the session and the command read it there, so none of them names a
component:

- **How it stands** (`PlacementPose`): its up along the surface's, or lying with its back against the surface.
- **What it is placed with:** an asset held as the tool's own, as a prefab is. Its path goes with the subject.
- **Why that asset will not do,** or will not where it lands, in words for the hint.
- **What it is a child of,** given what it landed on; most hang from nothing. It keeps the place it was shown at.
- **What it starts as,** worked out where it is placed.

A **decal** is the one row today. It lies on the surface and is placed with the material in hand, refusing one that is no
decal's. It starts in its picture's proportions with the longer side a metre, and with an order over every decal it overlaps
(`NewDecalAt`, `document/DecalAuthoring.h`). On something physics moves it becomes that thing's child, since a decal lies on
a moving mesh only by hanging from it (`DecalParentOn`, `document/DecalPlacement.h`). Where neither that thing nor anything
above it has a mesh, it is refused.

## A chain

A chain is one pending placement too: its subject is the link prefab,
`Placement` is the first link's, and `Chain` holds the `ChainPlan` the rest
comes from. The tool judges and poses it, so it goes in through
`Aim(PendingPlacement)`. The marks draw the plan, the ghost shows the first
link, and the commit makes the plan that was shown. `ReadChainLink` places the
prefab alone in a scratch document to read its collider, when the prefab comes
into hand and when aiming starts.

`BuildEntitiesCommand` makes both kinds, a single prefab and a chain: the first
run builds and records a change set, and undo and redo apply it. The links are
placed together (`PlaceSceneInstances`), so a chain of any length projects the
level once.

## Gesture lifecycle

`ViewportToolDispatcher` owns every left-button gesture over the views, from
its press, or its hand-off from the shelf, to its release:

1. A gesture belongs to the tool that took it. Another tool in hand ends it as
   Escape does.
2. While a button is held, nothing hovers: `ITool::OnHover` means no button.
3. Before a press starts a gesture, the tool's hover is brought to the press
   point, so a click or a drag acts on what was shown there.
4. A gesture ends exactly one way: committed by its release, or cancelled by
   Escape, focus loss (which a hidden workspace routes too), a tool switch, or
   a rebuilt editing stack. `WorkspaceInteractionRuntime::Rebuild` cancels the
   live interaction before the old context goes, because an interaction takes
   its context per call and would otherwise commit into the next document.
5. A pressed gesture is pinned: `PointerCapture::Acquire` with its view, so
   every later event is stamped with that view wherever the pointer goes, and
   a release outside it still commits. A handed gesture follows the pointer:
   captured with no view, each event is stamped with the view under the
   pointer, and over none the interaction hears `OnPointerLeftViews`; a
   release there cancels.

A press that was aborted, or a capture inherited from a rebuilt stack, ends
nothing when its release comes. A release the platform loses is recovered by
`PlatformEventRouter::ReleasesMissedBefore` before the router reaches the
workspace; the commit never reads the release's position, so a late release
cannot move what is made.

## Turning

Pressing on the spot and dragging past the deadzone begins a
`PlaceTurnInteraction`: the site holds, and the placement faces the point
where the pointer's ray meets the site's plane (`FacingToward`). Facing is
absolute -- the front looks at the pointer -- so there is no angle to
accumulate and no wrap to correct.

The turn holds the current yaw, rather than guessing, where that point is
ill-posed:

- the ray meets the plane at less than about 3 degrees
  (`PlacementTurn::kMinGrazingSine`): a front or side orthographic view, where
  every ray lies along the floor, or a perspective view near the horizon;
- the plane is behind the ray's origin;
- the point is within 12 pixels of the spot, measured at the spot's depth,
  where the direction is noise.

While the toolbar's snap is on, the yaw snaps to the nearest multiple of the
card's turn step, measured from the site's yaw zero (`GizmoMath::SnapAngle`);
off, it is free. A committed turn's yaw becomes the tool's resting yaw, so the
next placement starts facing the same way; a cancelled one turns back.

`PlacementSite` carries its own up and yaw-zero facing, and the transform is
the frame's rotation turned about up. A site standing out from a surface has
the surface's normal as its up, so the turn is about that normal and in the
surface's plane, by the same code.

## Aligning to the surface

The Entity card's **Align to surface** (`PlacementStance`) stands a placement
out from the surface under the pointer: its local up runs along the normal, so
a lamp hangs from a ceiling or a wall and a prop leans with a slope. It is off
until asked for, and the tool remembers it as it does the yaw and the turn step.
Clicks, turns and carries from the shelf all follow it. The Chain tool has no
such setting: a chain runs from point to point.

- **What counts as a surface:** a brush, or an entity's collider by its real
  shape. The grid is none, so over the grid a placement stands upright.
- **On a slope or a turned wall** it snaps across on the working lattice and is
  then laid back on the surface, aligned or upright. Where that would be past the
  surface's edge it stays where the pointer met it.
- **On a ball or a capsule** it does not snap, aligned or upright: it stays where
  the pointer met it, since a step to the side would leave the surface.
- **Which way it faces** at yaw zero (`SiteOnSurface`) depends on the normal
  alone, never on the camera or on where the pointer came from:

| Surface | Facing at yaw zero |
| --- | --- |
| Floor, ceiling, and slopes up to 45 degrees | world forward, laid onto it |
| Wall, and slopes past 60 degrees | straight up it |
| Between | from one to the other, smoothly |

So a flat surface never turns a placement as the pointer crosses it, and a curved
one turns it gradually. No rule can comb a ball flat, so on a ball two spots
cannot be smooth, both at a slope between 45 and 60 degrees: above, on its side
toward world forward, and below, on the side away from it. Around them a
placement swings round quickly.

A decal always lies on the surface, so the card does not offer the setting for it, and over the bare grid nothing is
pending: the hint asks for a surface. The table above gives where the top of its picture points.

## A decal shows on the wall itself

A pending decal has no ghost, since a scratch document holds no wall. It is shown as one more of the decals that
`LiveDecals` cuts out of the open level, so the picture is on the wall before the click exactly as it will be after,
over those it overlaps. `PendingDecal` makes it from the session's pending placement by the functions that make the
placed one. It is in no document, so it is never picked, saved or cooked, does not mark the compiled view out of date,
and goes when nothing is pending. The compiled view shows the last cook, so there only its marks show.

## The ghost is a placement

The ghost of a prefab is not an approximation of a placement: it is one.
`SceneSourceStage` places the prefab in a scratch document of its own with
`EditorDocument::PlaceSceneInstance`, the same call a level makes, so the same
instance projection expands it (nested prefabs, brushes, meshes, skinned
meshes, lights). Posing it sets the instance root's transform, as editing a
placement does; the scene's own transform propagation and the brush
evaluation policy the views use derive the rest; the same
`SceneRenderQueueBuilder` builds its queues. Its world transforms are equal,
bit for bit, to the placed prefab's (`SceneSourceStageTests`).

`PlacementGhost` keeps a stage per prefab recently in hand
(`editor.placement.prepared_prefabs`, default 4). Hovering and turning only
pose a stage. A prefab coming into hand is prepared again only when a source
it placed changed on disk (`SceneSourceCache::ChangedOnDisk`), or was saved
(`WorldDocument::OnSourcesSaved`, which also re-renders the scene previews).
Preparation is synchronous on the main thread, once per prefab version,
because loading a document leases its assets there. It resolves through the
focus document's content roots, so it places what the document would.

The ghost draws in every view after the placed meshes, through the forward
pass, with real materials under a light tint (`EditorTheme::PlacementGhostTint`),
lit by the focus scene's lights, depth-tested and depth-writing, followed by
its component visuals. It is outside every other system by construction: it
is in no open document, so it is never picked, selected, saved or undone; its
casters and its lights are gathered by its own builder and never merged, so it
casts no shadow and lights nothing. A prefab that does not place draws
nothing; its marks turn the warning colour. Meshes still loading appear as
they become resident, since the queues are built each frame.

A prefab's decals show in its ghost where they lie on the prefab itself. One meant for the wall the prefab will be placed on
appears once it is placed (`docs/renderer/decals.md`, "In Kyusu's viewports").

Dropping a stage releases its meshes through the Vulkan deletion queue, so a
frame in flight keeps drawing them.

### What is shared with the scene previews

`SceneThumbnailCache` frames the same `SceneSourceStage` at the identity, so a
preview is what a placement makes. The stage is the only thing shared: the
previews keep their own framing and release a stage as soon as its passes are
recorded, the ghost keeps its stages while in hand. Imported meshes,
materials and textures are already shared by both through the asset caches.
Brush bakes are not: `BrushBakeCache` keys records per registry and sweeps
every registry that is not an open document, so a scratch stage keeps a
cache of its own. Both are invalidated by the same `OnSourcesSaved`.

## The shelf carry

A tile dragged off the shelf reports where it is (`shelf_carrying`). Once it
is over the content and the active workspace takes carries of its kind
(`IWorkspace::TakesCarry`), the shell takes the carried file off the shelf, so
the shelf's own drag ends without a drop, hands the rest of the gesture to the
application (`HandGestureToApplication`), tucks the tray away, and calls
`TakeCarry`. The Level workspace puts the prefab in hand, takes up the Entity
tool, and routes a `PointerHandedEvent`; the dispatcher takes a following
capture and asks the tool for `ITool::TakeHandedGesture`, which is
`PlaceCarryInteraction`. Its release commits through `PlacePending`.

A file let go above the shelf before the content could take it (a flick
within one frame) arrives as `DropAsset`; for a prefab that is the same carry,
handed over and released at the drop point. Materials do not carry; they drop (`DropMaterial`). A decal
material is placed as a decal on the surface under it, aimed and committed through the same session with no change of
tool; any other covers the brush face there. Either is then the material in hand.
