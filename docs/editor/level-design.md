# Level Design workspace: interaction design

The Level Design workspace on the Kyusu interaction grammar
(`docs/editor/interaction-grammar.md`). The world is the application surface;
a small set of instruments sits around it.

**Status:** design of record for the Shoji migration; the current ImGui
workspace is described in `editor/ARCHITECTURE.md`.

## At rest

The world fills the window below the rail. Persistent chrome is the rail, the
two bottom stations, the view instrument, and the resource cartridge — which
shows only while the active tool consumes a resource. Target: under 8% of a
1920×1080 window at scale 1, measured from the documents' laid-out boxes.

## Instruments

### Operation station (bottom-left)

Shows the active tool's icon, name and variant: `CARVE · Quad`. Clicking opens
the tool wheel in click mode (click a sector to commit); holding Q opens it in
hold mode (release to commit), unchanged from today. Hover shows the tool's
chord.

A tool with parameters raises a **tool card** from the station:

| Tool | Card |
| --- | --- |
| Brush | primitive, sides (cylinder), subdivisions (plane), outer/inner, Apply / Cancel |
| Face carve | mode, shape, turn, rise and segments (arch), pierce, Apply / Cancel |
| Clip | keep front / back / split, cap, Apply / Cancel |
| Edge cut | single / loop |
| Entity | yaw, turn step, align to surface |
| Chain | length, spacing, turn every other link, joint, lean (swing and twist only), grip, tie |
| Spline | smooth, height, closed |

The world-pinned Apply/Cancel buttons, the carve dial and the rise/segment
handles stay in the world; the card mirrors them for typed entry.

### Manipulation readout (beside the station)

`MOVE · WORLD · 16u` with a snap lamp and pivot glyph. Each segment opens a
popover: mode (as the Z wheel), space (World / Local / Grid), pivot and grid
origin, grid size and snap. The Z wheel gains a variant fan per mode for
space, so mode and space are one gesture. Existing chords stay:
Shift+Q/W/E/R, Ctrl+G, `[` / `]`, Shift+G, Alt+G, Ctrl+Shift+G.

### Resource cartridge (bottom-left, beside the station)

The resource the active tool consumes — the active material for brush,
texturing and select-with-faces; the active prefab for Place — as a cartridge
with thumbnail and name, plus three stash cartridges. Clicking the cartridge
opens its explorer; clicking a stash cartridge swaps it in. Shift+RMB samples a
face's material into it; Shift+T applies it to selected faces. The same
materials are the Space wheel's material fan on a face.

### View instrument (content, top-right)

`PERSP · LIT · 1▢`: projection, display mode and arrangement.

- One full-bleed view by default.
- Numpad 7 / 1 / 3 swap the view to top / front / side and numpad 5 back to
  perspective. Each of the four views keeps its own camera; swapping is
  choosing which one shows, so nothing is re-framed.
- Arrangements are one choice (Alt+1 / Alt+2 / Alt+4, kept in
  `editor.view.arrangement`): single, two-way split, quad. Two views are
  perspective beside the active ortho view; four are all of them. A split has
  one divider; nothing docks.
- Also here: lit / baked-lighting preview, debug view modes, zone bounds,
  streaming preview.

### Rail

Cook, Play and Stop sit in the rail's transport with a state lamp (idle,
cooking, playing, failed). Play saves every document, cooks if needed and
launches; a save conflict is a question to settle, and a failed save a
problem, instead of launching.
The transport popover holds the cook profile; hosted play is the `playserver` command.

### Play

Play, and the `play [map]` and `playserver [map]` commands, do three things in
order, each by its owner: save every changed document (`DocumentSourceSet`),
cook what is out of date (`CookSession`), and launch the game (`PieDriver`).
`PlayLoop` decides what each is given, and tests without a window or a game
process. Anything that stops a play is a problem in the problem list and the
lamp's readout, and nothing launches:

- a save that conflicts with its file or fails, naming the document;
- no level or world to launch, a host app or game module not built, or a cook
  already running;
- a cook that fails for the level or world, or for a scene content names (see
  below);
- a cook that is cancelled. That one is a warning, and the lamp stays idle.

While a play waits on its cook, another `play` is refused and leaves the waiting
one as it was. A play that launches clears what the last one reported.

**When a scene fails to cook.** The cook goes on past a scene that fails, so one
run reports every scene that failed, each as its own problem with the cook's
reason: the parse or load error, an instance that did not resolve or has no
recorded id, an abstract scene asked for by name. A failure of the level or
world, or of a scene some content document names, stops the play, since the
game would load what failed. A failure of a scene under `prefabs/` that nothing
names is a warning, and the play still launches: nothing the game is known to
load reads it.

**What it launches.** A level or a world, never a prefab: the level or world
open; with a prefab open, the one open or played most recently this session; or
the level a command names. A scene does not say it is a prefab, so Play goes by
where it lies and what names it: one under `levels/` is a level, whatever names
it; any other that lies under `prefabs/` or that content names (an `asset://`
reference in a scene, data asset, material or world) is a prefab, since the game
loads it through that reference; any other is a level, which is opened rather
than named. A world is always a level.

**What it cooks.** The level or world, and every scene it could load at run
time: every scene under `prefabs/` and every scene any content document names,
found through the project's `ReferenceIndex`. That covers a prefab placed or
nested in the level and one only an ability, effect, presentation or game
settings asset names. A scene a world holds as a zone is cooked by the world;
an abstract one (only extended or included) has nothing to cook. Each runs as a
unit of one cook in the session, collected on the owner thread one at a time
and cooked on a worker; the readout counts the units. Cancel stops between
units, or inside the one running.

A scene cooks after every scene it names, directly or through documents that
are not scenes (an enemy prefab names an ability, which names a projectile's
cooked scene), since its own cook can read what that one cooked; the level or
world cooks last. Scenes that name nothing of each other cook in path order, and
scenes that name each other in a ring cook after the rest, in path order.

**A save during the cook.** A document saved, or changed on disk, while the
cook ran would launch stale. When the cook ends, Play asks the project's files
again; if any was added, changed or removed since the play began, it runs the
cook list once more before it launches. The second run finds every scene the
first one cooked up to date, so it costs one fingerprint check per scene. It
runs once: a save during the second run is cooked by the next play.

**What it costs.** Whether a scene is out of date is the cook's own fingerprint
check: an up-to-date scene is found so and writes nothing. That check still
loads and composes each scene on the owner thread and hashes it on a worker, so
an up-to-date project costs one load and one fingerprint per loadable scene, and
a world rewrites its cooked manifest. The world open in the editor is cooked as
it is held when it has nothing unsaved and its files have not changed under it;
otherwise the cook reads it from disk. Finding the scenes reads each content
document once a session, and after that only documents changed on disk.

**Not covered.** A level the game opens only by a name in code, or a scene that
only game code names outside `prefabs/`, is not found; play it by name, or cook
it with Cook. Content roots other than the project's `assets/` are not cooked,
as with Cook.

**The Cook button** cooks the focused document or world, as before; cooking a
prefab does not change what Play launches.

**A prefab that can never spawn.** The game spawns a prefab carrying
`Projectile` or `ContactLine` whole, as one entity and its children
(`SpawnedPrefabComponents` in `app/SpawnedPrefabComponents.h`). A prefab
carrying one with anything else at its top is reported in the problem list
when it is saved or cooked, naming the prefab and each entity standing beside
the root, with the fix: parent it under the root. A brush whose faces cook
stands at the top whatever its parent, since its cells do, so its fix is to turn
it into a mesh or move it out of the prefab; a sensor volume is an entity and
cooks its faces as well, so its fix is to turn off Visible in game. A save
checks every open document it wrote, not only the one in focus, so fixing a
prefab and saving it clears its problems; a prefab deleted or renamed is let go
at the next save or cook. Scenes under `levels/` are never held to this.

### Cooking from the command line

`kyusu_batch` cooks what Play does, without the editor: it loads the project's game
module for its components and data types, then cooks every scene the game can ask for,
each after what it names, and the levels and worlds named last. With none named, it
cooks every world, and every scene no world holds.

```sh
kyusu_batch --project <project.senchaproj> --cook levels/arena.sscene
kyusu_batch --project <project.senchaproj> --cook
```

On a clean checkout the log names prefabs that abilities spawn and that are not cooked
yet; the lines beginning `failed` are the ones that matter. What is up to date is left alone. Each scene is a line, and one that fails does not
stop the rest: the reason is printed and the exit code is 1. It is 2 when nothing could
start, as when the game module is not built or a scene named is not there. The module
is loaded without an engine, so a data type that calls `GetEngine()` while it registers
cannot be cooked this way. It cooks with the project's default cook profile;
`--profile <id>` names another for one run, and an id the project does not have is
refused before anything is cooked.

### Cook profiles

A cook profile says what a cook does: the steps it runs, what it publishes, how brushes
are cleaned, and how finely light is baked. Three are built in (Full, Lighting only, No
lighting) and cannot be changed; Duplicate one in Cook Profiles to make the project its
own. **Project default** marks the profile that Cook, Play and `kyusu_batch` use until
another is chosen. All of it is saved in the project file, so every machine cooks alike:

```json
"defaultCookProfile": "draft",
"cookProfiles": [
  {
    "id": "draft", "name": "Draft",
    "steps": ["render_meshes", "collision", "direct_lightmap"],
    "outputs": { "structure": "publish", "collision": "publish", "direct_lightmap": "publish" },
    "bake": { "lightmapTexelSize": 0.5, "skyLight": [0.10, 0.12, 0.15] }
  }
]
```

| Bake setting | Key | Default | From, to |
| --- | --- | --- | --- |
| Cell size | `cellSize` | 16 | 1, 1024 |
| Lightmap texel size | `lightmapTexelSize` | 0.25 | 0.05, 4 |
| Lightmap size limit | `lightmapMaxSize` | 2048 | 128, 4096 |
| Lightmap chart angle | `lightmapConeDegrees` | 45 | 5, 90 |
| Ambient occlusion reach | `occlusionReach` | 1 | 0.1, 8 |
| Ambient occlusion rays | `occlusionRays` | 64 | 8, 512 |
| Probe reach | `probeReach` | 100 | 1, 1000 |
| Bounce brightness | `probeAlbedo` | 0.35 | 0, 1 |
| Diffuse wrap | `diffuseWrap` | 0.25 | 0, 1 |
| Sky light | `skyLight` | 0.10, 0.12, 0.15 | none below 0 |
| Ground light | `groundLight` | 0.04, 0.03, 0.02 | none below 0 |

A setting left out keeps its default, one outside its range stops the project from
loading and says which, and a key this version does not know is kept when the project is
saved. Sky light, Ground light and Diffuse wrap describe the game's lighting: the bake runs
without the game, so where a game changes `render.ambient.sky`, `render.ambient.ground` or
`render.style.diffuse_wrap`, set them here too.

## Selection and context

Every entity without a shape to click stands in the views as a marker at its
origin, so every selectable thing can be selected where it is. A component's
marker is the icon it is placed by (`SENCHA_PLACE_ICON`): a light, a camera, the
template's Player Start. An entity with no brush body, no such component and
nothing an adapter draws (an empty, a prefab's root, a placed mesh) wears the
empty mark. Who wears what is worked out again only when the scene's structure
changes (`EntityMarkers`).

Nothing about the selection sits on the view by default. **Hold Space** over
it — or over anything, which selects it first — for its wheel: the hub reads out
what it is and its values; the petals are its choices (a face's material, a
light's shadow settings), its actions that can be done now, and More… for the
full sheet.

| Selection | The Space wheel offers |
| --- | --- |
| Entity | its components' choices and toggles; duplicate, delete, hide, lock, move to a zone, and the rest |
| Faces | material (what is to hand, then Browse…), texture alignment; inset, extrude, flip, separate, delete, fit and center texture; mark for a link, link to the marked face |
| Edges | bevel, bridge, soften / harden, dissolve |
| Vertices | weld, snap to grid |

**Delete** removes the whole selection as one step: the objects selected, and
the faces (or, with no faces, the edges, which dissolve) of brushes that are not
themselves going. Whatever cannot go says why in a notice — edges whose faces
cannot merge, vertices (weld them, or delete the faces they bound) — rather than
the key seeming to do nothing. After Face Carve or Edge Cut the Select tool is
left in Edge mode with the new edges selected, so a click picks edges until
Object mode (1) is chosen again.

**Values with a place in the world are handles on the object.** A selected
light's range is a ring with a knob to drag; a spot light's inner and outer
cone, and a camera's field of view, are edges with a knob at the end of one;
a light's intensity changes by scrolling over it. The value shows beside the
handle while it changes.

**Parametric verbs** (inset, bevel) stage a preview that applies or cancels;
while one is staged the selection's sheet shows to apply it.

The **full sheet** (the selection's part of the breadcrumb, More…, or "All
Properties" in the palette) shows every component and field, adding and
removing components, instance overrides with reset, and the components derived
from them; several selected objects share one sheet
(`docs/editor/interaction-grammar.md` §7). A brush's modifiers are added from a
menu of every kind there is, each saying what it does.

Every edit from the wheel, a handle or the sheet runs begin / preview / commit / cancel inside
the document's transaction, so undo, Esc and interruptions behave like a
viewport drag.

### Pointing at an entity

A field that names another entity can be filled from a view: **Click It in a
View** on its row. The next click on an entity the field admits fills it. What
the pointer is over glows when it will do. A click on a part of something fills
the field with the nearest entity above it that will, so a prefab is picked by
any of its parts. A click on one that will not do says which it was, and the pick
goes on.

Asking for a click settles what the tool in hand was in the middle of, as taking up
another tool does. Escape, another tool, or a change of what is selected ends it
with the field as it was, and the tool that was in hand before comes back either way
(`ToolRegistry::Borrow`). Looking away to another window or workspace does not end
it: it waits like any tool in hand. A view shows the open level, so an entity of another
zone is picked from the row's list.

A component's field is pointed this way when it is a `PersistableRef`. One that is a
bare `EntityId` is not shown for editing: it has no form that survives a save.

## Explorers

**Materials** (M, or the cartridge): a tray across the bottom of the world —
thumbnail grid, search, filters. Hovering a tile previews it on the selected
faces; leaving cancels the preview. Clicking loads the cartridge. With faces
selected, Enter or double-click applies to them.

**Prefabs** (P for the Entity tool, or the cartridge): a tray of scene
thumbnails. Picking one loads the cartridge and arms the Entity tool: a ghost of
the prefab, as it will be placed and lit as the scene is, follows the surface
under the cursor, or the grid where there is none, snapped to the grid lines
either way; a click places it as shown.
Pressing on the spot and dragging away turns it to face the pointer, by the
card's turn step while snapping is on, and lets go to place it; the next
placement starts facing the same way, and Esc during the turn puts it back.
With the card's **Align to surface** on, it stands out from the wall, ceiling or
slope under the cursor instead of upright, and turns about the surface.
Pressing a tile and dragging into the world is the same gesture — once the
tile leaves the tray, the tray tucks away, the Entity tool takes the prefab
and its ghost follows the pointer from view to view; letting go places it as
shown, and letting go off the views places nothing. An Empty or a component
shows, where it will stand, the marker it will be seen by, and turns the same
way. How it works: `docs/editor/placement.md`.

The Entity tool's fan on the tool wheel holds **Prefab**, **Empty** (a bare
entity named Entity: a transform, an identity and a name), and every component that
declares itself placeable (`SENCHA_PLACEABLE`, pictured by `SENCHA_PLACE_ICON`):
the engine's **Camera**, **Point Light**, **Spot Light** and **Reflection Volume**, and whatever a game adds, such
as the template's **Player Start**, and the editor's own **Decal**. Those place a new entity carrying just that
component at its defaults, named after it and selected, as one step; no prefab
is in hand for them. A Decal is placed with the decal material in hand.
Placement is tooling metadata the runtime ignores. `ComponentPlacement<T>`
carries it from the generated component definition through
`IComponentSerializer::Placement`, so the editor names no component type and a
game module's components offer themselves exactly as the engine's do. The icon
is the name of one of the tool's icons; the component code generator refuses
`SENCHA_PLACE_ICON` on a component that is not `SENCHA_PLACEABLE`.

**Hierarchy** (Tab, or a part of the breadcrumb): a sheet on the left edge,
opened where there is room. The world, its graphs and zones, and the edited
zone's entities as one tree,
with visibility and lock, rename, reparent by dragging within the tree, move to
zone, zone manifest edits, streaming preview policy, and a map view of the zone
graph. Selecting a row selects the entity; F frames it.

## Cleanup and collision

Every solid brush has three cook settings, on its Brush rows. Several brushes
selected show their shared value, or Mixed, and change together in one step.

**Cleanup** says which brushes it cleans with: hidden faces removed, seams
fitted (`docs/plans/brush-subtract-and-cook-cleanup.md` §7).

- **Main**, the default: every Main brush cleans with every other.
- **Detail**: Detail brushes clean with each other and lose what Main covers;
  Main is never cut by them. Before groups, Detail brushes did not clean with
  each other; they now do.
- **A named group**: its brushes clean only with each other. A group that trims
  against Main also loses what Main covers, as Detail does. Two groups never
  touch, and neither does a group and Detail. Groups belong to the level; one in
  use cannot be removed, and a group cannot be named Main, Detail, None or
  Missing group. Moving a brush to another zone takes its group along by name,
  listing it there if that zone has none of the name. A placed scene's brushes
  keep cleaning in the groups their own scene lists, apart from the level's
  groups, and an older scene's Detail tag counts as Detail there too. A copy
  of a placed brush, and a brush of an instance that is broken, take the level
  group of their group's name, listed when the level has none; undo takes the
  listing back. A level group chosen for a placed brush is saved as an
  override and read back as the level's group, even when its number is the
  scene's group's.
- **None**: cooked exactly as drawn. It cuts nothing and nothing cuts it.

**Collision** says what it collides as: **As drawn** (the default), **Box** (its
box in its own frame), **Hull** (the convex hull of every vertex its modifiers
make) or **None**. A brush that does not collide as drawn cuts nothing from the
collision of the brushes around it, so a floor under a walk-through rug still
collides whole. Box and Hull need a closed outward brush; on a room or an open
brush they collide as drawn and the cook warns `brush.collision.not_solid`.
Boxes and hulls lose the faces between them where they meet, and cut nothing from
anything else; one whose Cleanup is None keeps every face.

A floor that bodies slide or roll over belongs in one cleanup group. Brushes that
do not clean with each other keep the buried faces between them, and what crosses
the seam can catch on it (`docs/physics/rigid-bodies.md`, "Crossing the level's
seams").

**Visible in game**, on by default: off, the brush collides and steers
navigation but draws nothing, bakes no light and hides nothing. A brush neither
visible nor colliding cooks to nothing, and the cook warns
`brush.cook.does_nothing`.

Rendering, lightmaps and occlusion read what is drawn; collision and navigation
read what collides. When every brush keeps the defaults and no material is seen
through or drawn from both sides, these are one cook. To collision every material
is solid, so glass hides what lies flush against it there. The
cook's warnings about drawn faces (drawn twice, buried, uncleaned) describe what
is drawn: a brush that is not visible is reported only for hidden faces the
cook could not work out, since nobody sees it.

A decal material (`docs/renderer/decals.md`) is for a decal, or a mesh, that lies on a wall. A brush face painted with
one has no wall behind it and is seen through, and the cook warns `brush.material.decal`.

A picture pressed onto surfaces is an entity with a Decal component. Choose **Decal** among the Entity tool's kinds with a
decal material in hand and point at a wall: the picture is on it as it will be. A click places it, a drag turns it, and it
lies over those it overlaps. A decal material dropped from the shelf on a surface places one there too. It starts in its
picture's proportions, the longer side a metre. On a crate or anything else that physics moves it is placed as that thing's
child, and so moves with it; a moving thing with no mesh takes none, and the hint says so. On a selected decal,
a handle on an edge moves that edge and leaves the opposite one; the two along its depth reach further both into and out of the wall.

It shows in every view that draws brushes solid, on the brushes and placed meshes inside its box, and follows when it or
they are moved, reshaped, hidden or deleted. One that is dragged onto a moving thing later, or that lies on something physics
moves only from now on, has to be made its child in the Hierarchy to lie on it. What it lies on, and when it lies on
nothing, is in `docs/renderer/decals.md`, "Placed decals". A decal that lies over more than three others at one place is a warning in
the problem list: each layer is drawn again.

## Joints

A joint is placed from the create list like a light, and stands where it holds: move it onto
the hinge edge of a door, and turn it so that its arrow (its up) is the axis. The component is
`PhysicsJoint`; `docs/physics/rigid-bodies.md`, "Authored joints", says what it does in a game.

- **Ends.** Each is picked from what has a collider; empty is **The world**. A brush cannot be
  picked, since it becomes part of the level: use the world.
- **Rows** are those its kind uses, angles in degrees.
- **Grip** is how hard a ball, a hinge, a slider or a swing and twist joint resists moving. At zero what
  hangs from it swings for a minute. Start with half its kilograms times the metres it hangs below the joint: a 5 kg
  lamp half a metre down takes 1.25 and is still in about 4 seconds. Too much holds it off straight.
- **Drawn**: a cross where it stands, the axis, a line to each end, a hinge's limits as an arc
  from where zero is, a slider's as a track, a swing and twist joint's lean as two flat fans crossing at it, one
  for each width of the cone, and a distance joint's or a pulley's rope.
- **Handles**: a hinge's two limits turn and a slider's two slide, each on its own side of zero. A
  swing and twist joint's cone has a knob on each fan: the one to the joint's right sets **Leans side to
  side**, the one ahead of it **Leans forward and back**, in the joint's own directions. The fans are edges until a
  knob is pointed at: its fan is filled. Turn the joint to turn the cone. Its twist limits are rows.
- **Validation** warns when no joint would be made: both ends the same thing, neither able to
  move, an end that is a brush or has no collider, or limits no joint can have. It also warns when
  a portal stands between the joint and an end of the same document, and when an end names something
  that is gone from every zone. An end in a zone that is not open is not judged.

| To make | Place |
| --- | --- |
| A door | a Dynamic collider for the leaf; a Hinge on its edge, End B the leaf, End A the world or the frame; Highest angle 90 |
| A lever | the same with both limits set, and Motor on Position to return it |
| A pendulum | a Dynamic weight; a Ball where it hangs from, End B the weight. It swings on: that is a Grip of 0 |
| A hanging lamp or sign that comes to rest | the same with some Grip |
| A pulley | two weights, one Dynamic; a Pulley at the first wheel, Second wheel where the other is |

## Chains and ropes

The Chain tool (H) makes a chain of the link prefab in hand. What it leaves are ordinary entities:
one named Chain where it was anchored, and under it a placement of the prefab for each link, a
joint before each link, and the tie. Select any of them and edit it. Select **Chain** to move, copy
or delete all of it.

**The link** is a prefab with one thing at its top: a mesh, a collider, and a Rigid Body whose
motion is Dynamic. The collider's longest side runs along the chain. Change the prefab and every
link follows. A chain that was **copied** is the exception: its links are plain entities, as the
copy of any placed prefab is, and no longer follow it.

**The gesture.** A click hangs the chain straight down from the pointer, as long as Length says. A
drag runs it straight from where it was pressed to where it is let go.

- An end on something with a collider is held by that thing. An end on a brush is held by the
  world. A drag that ends on neither leaves the end loose.
- A drag that ends on a Dynamic body hangs the body on the chain.
- Where nothing at either end can move, the chain is made taut and has no tie. The hint says so.

**The rows.**

- **Length** is in metres.
- **Spacing** is from one link to the next. Zero takes it from the link: round ends overlap until
  they share a centre, and flat ends touch. Links are drawn together a little where the spacing does
  not go into the length, never so far that links two apart touch.
- **Turn every other link** gives the quarter turn of a real chain.
- **Joint** is Ball, or Swing and twist, which leans only as far as **Lean** and never spins. The
  lean counts from how the chain is placed, so place it hanging.
- **Grip** is each joint's, as above, and does less for a chain than for one thing on one joint. At 1 a chain of 5 kg and
  2 m stops in about 16 seconds, where at 0 it swings for a minute and a half
  (`docs/physics/rigid-bodies.md`, "Chains and ropes").
- **Tie** is a distance joint from the anchor to the far end. Leave it on: without it a weight
  stretches the chain (`docs/physics/rigid-bodies.md`, "Chains and ropes").

The views show the line, a cross at each joint and the number of links. The ghost shows the first
link. The hint warns past 20 links, where joints start to open up under a heavy weight that swings.

**A rope** is a chain of capsules. Their round ends overlap, so it reads as one line that bends at
each link. A smooth one is in `docs/deferred.md`.

**A chain does not pass through a portal.** Validation warns at the joint a portal cuts, as it does
for any joint.

## Splines

The Spline tool (L) draws a curve through points: a track for a platform, or a line to lay things along. What a spline is at run
time is in `docs/gameplay/splines.md`.

- **A click** begins one where nothing with a spline is selected, and then adds a point to it. Every click is one undo step.
  **Smooth** bends the curve through each point as it is drawn. **Height** puts points that far above what is clicked.
- **A click on its line**, clear of its points and handles, puts a point there and leaves the curve where it was.
- **Enter** ends it, and the next click begins another. **Backspace** takes the last point away.

Its points and handles are dragged with this tool or in Select's Resize mode. Each drag snaps as the grid does, is one undo step,
and Escape puts it back.

- A point moves over the view's grid at the height it has. **Shift** moves it off the grid: up and down in the perspective view.
- A handle brings the one across from it along, so the curve has no corner. **Alt** moves it alone and makes one. A handle dropped
  on its point is gone, and that side runs straight.
- **Ctrl and a click** removes a point.
- The knob standing on a point rolls the curve there, on past a whole turn. It shows
  in a view that looks along the curve, while the points can be dragged. On one stretched more one way than
  another it stands at the number of degrees, and the curve leans by more or less.

The arrow halfway along says which way it goes. Click its line with Select to pick it; one with a single point shows an icon instead. A locked one is not drawn on or dragged. The sheet has the same values as numbers.
A spline that passes through a portal is warned of, as what follows it does not.

**To make something travel one**, give it a Spline Follower and pick the spline; only things with a spline are offered. A platform
to ride needs a Collider and a Kinematic Rigid Body too. While it is selected a line shows where on the spline it starts. Its
settings are in `docs/gameplay/splines.md`, "Following one".

**To give a spline stops**, add Spline Stops to the spline's entity. "Add stop" puts one in the middle of the longest way without
one. While the spline is selected each stop shows as a short pole with its name, and dragging the top of the pole slides it along the
spline; a click on it with Ctrl takes it away. Stops on an entity without a spline are warned of. What sends a platform to one is in
`docs/gameplay/splines.md`, "Stops".

## Workflows

| Task | Pointer | Keys |
| --- | --- | --- |
| Switch tool | click station → wheel | Q (hold, release), V B C X K P H L |
| Element mode | tool variant fan | 1–4, Shift+V |
| Transform mode and space | readout popovers | Z (+ space fan), Shift+Q/W/E/R, Ctrl+G |
| Grid | readout popover | `[` `]`, Shift+G, Alt+G |
| Choose material | cartridge → tray | M, Shift+RMB sample |
| Apply material | tray (Enter / double-click) | Shift+T |
| Place prefab | cartridge → tray → click world, or drag a tile into the world | P |
| Hang a weight on a chain | make the weight a Dynamic collider and place it; put a link prefab in hand, take the Chain tool, press on the ceiling, drag onto the weight, release | H |
| Make a rope | save a prefab of one thin mesh with a Capsule collider as long as it and a Dynamic Rigid Body; put it in hand, take the Chain tool, click to hang it or drag it between two points | H |
| Make a trigger volume | select a brush → Space → Make Trigger Volume; its responses in the Trigger group (`docs/gameplay/responses.md`) | palette: "Make Trigger Volume" |
| Make a pool | draw a box brush where the fluid is → Space → Make Fluid Volume. Its top must be level, and is the only face the game draws, in the material painted on it; turn off "Visible in game" to draw none (`docs/physics/fluid-volumes.md`) | palette: "Make Fluid Volume" |
| Say how a place rings, or how little gets in or out of it | draw a box brush round it → Space → Make Acoustic Room or Make Acoustic Edge (`docs/audio/acoustic-volumes.md`) | palette: "Make Acoustic Room", "Make Acoustic Edge" |
| Hear what a placed sound is like from the camera | select objects with an `AudioSource` (`docs/audio/acoustic-query.md`) | palette: "Hear Selected" |
| Join rooms (doorway, passage, alcove) | draw the passage as an Inner brush flush against (or into) the rooms it joins → Space → More… → Modifiers → Add Modifier → Subtract. It opens every room (Inner brush) it touches, and its own faces outside them draw the passage in its own materials. Where a passage pushed into a room lies level with its floor, wall or ceiling, the room's face is the one drawn. Rooms drawn flush without one stay separate. A wall separated from a room (Separate) still opens where the passage meets it. Its row says how many brushes it opens | — |
| Cut a hole in a solid (window, doorway) | make an outward brush the hole's shape, place it through the solid → Add Modifier → Subtract. It turns violet and cuts every closed outward solid brush it overlaps but its own children; it never touches rooms, or open brushes (a lone face, or a brush with a face separated). Move, resize or hide it and the cut follows. Its row says how many brushes it cuts and why any is left uncut | — |
| Link two faces (a portal, in one zone or two) | select a face, at any angle → Space → Mark Face for Link; select the other end's face (in another zone, focus it first) → Space → Link to Marked Face. An aperture lies on each face, as large as the smaller face, looking into the air the face borders. On a wall or slope it stands on the face's bottom edge; on a floor or ceiling it lies in the middle, its top pointing away from the view you marked or linked from: into a room from its wall, out of a solid brush's face, into a cutter or a volume. One undo step, and the focus stays where it is. The same face twice is refused with a warning in the log | palette: "Mark Face for Link", "Link to Marked Face" |
| Make a cut permanent | select the cutter → Space → Apply Cut. Each brush it cuts keeps its cut in its own record, with its modifiers baked (the row says which); an outward cutter is then deleted and its children stay where they stand; a passage stays as an ordinary brush. One undo step | palette: "Apply Cut" |
| Hide cutters without stopping their cuts | View → Cutters | palette: "Cutters" |
| Draw a floor outline (L-shaped room, odd plot) | Brush tool → Outline variant → click each corner → click the first corner again, or Enter. It becomes a pending brush one cell tall; drag its height with the handles, then Enter. Backspace takes a corner back, Esc starts over | B, then the variant fan |
| See what the cook made of the level | View → Compiled, once the level has been cooked (in any session). The views show that cook instead of the live brushes, with buried faces gone, coplanar faces of one brush joined and seams split; every view draws its triangles' edges in amber. View → Baked Lighting turns its lightmaps on and off. A notice says when the level has changed since | palette: "Compiled", "Baked Lighting" |
| Put a room inside a solid block | cut the block with a Subtract brush. A solid is filled: a room brush left inside one cooks whole and the cook warns that it is buried | — |
| Cook brushes exactly as drawn | duplicate a cook profile, then turn off Remove hidden faces, Merge redundant faces and Resolve T-junctions under Brush cleanup. A warning names two brushes that draw faces over each other in different materials | Cook Profiles |
| Keep a pillar or trim from cutting up the floor and walls it touches | select it → Cleanup → Detail. Cooked, Detail brushes clean against each other and lose what Main covers; Main stays whole. Leave it off for dividing walls, where light could leak beneath | — |
| Keep a set of brushes cleaning only among themselves | select them → Cleanup → New group…, or a group already made. Groups are renamed, removed and set to trim against Main or not in Scene settings (nothing selected), or under the zone in a world | — |
| Cook a brush exactly as drawn | select it → Cleanup → None | — |
| Collide as something simpler than the brush (stairs as a ramp, a detailed prop as a box) | select it → Collision → Box or Hull. Collision → None makes it walk-through. Both leave the brushes around it colliding whole | — |
| Make an invisible wall or clip brush | select it → turn off Visible in game. It still collides and steers navigation | — |
| Make a mesh solid | select it → Add Component → Collider: a box around the mesh, drawn green (a sensor's cyan) where its body will be; Shape → Fit to Mesh refits it; a selected box resizes by its faces, a sphere by its ring, and a capsule by its ends and its side. Sizes are in the entity's frame and scale with it, as the mesh does | — |
| Put a sign, stain or poster on a wall | hold a decal material → Entity tool → Decal → point at the wall and click, or drop the material from the shelf on it. Drag the handles of the selected decal to size it | — |
| Make a collider slippery, grippy or bouncy (not a brush) | select it → the collider's Friction and Bounce rows (`docs/physics/rigid-bodies.md`, "Surfaces") | — |
| Say what something is made of, for footsteps and impacts | brushes: Material workspace → the material's Surface row, a gameplay tag such as `surface.metal`, then cook the level. A collider: its own Surface row (`docs/physics/rigid-bodies.md`, "What it is made of") | — |
| Turn a placement | press on the spot, drag away, release | Esc cancels |
| A choice or action on it | — | Space (hold over it, release on a petal) |
| A value in the world | drag its handle, scroll over it | — |
| Every property | Space → More… | palette: "All Properties" |
| Hierarchy | breadcrumb part | Tab |
| World map, travel | MAP in the breadcrumb → click a zone | — |
| Frame selection | hierarchy row | F |
| Play | rail transport | palette: "Play" |
| Switch asset | its tab | — |
| Anything | hatch | Ctrl+K palette |

New chords are defaults in the action catalog and rebindable through
`keybinds.json`; the existing keymap keeps every row it has today.
