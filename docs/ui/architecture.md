# Authored UI

Sencha's retained, authored presentation layer. RML describes structure, RCSS
describes presentation, and native code owns state and behaviour. Games and
Sencha applications host the same substrate: a HUD, a pause menu, Kyusu's
inspector and its asset browser are the same mechanism with different content.

RmlUi implements it. RmlUi is not the architecture, and nothing outside
`engine/src/ui/rml/` may name it.

Status: Stage 1 (boundary and phases) has landed. The runtime itself, the `.sui`
content path, and the render feature are Stages 2 and 3. Sections describing
those are the contract they will be built against, not a description of code that
exists. Where that distinction matters it is called out.

---

## 1. The directional boundary

```
Application / Game state
        |  copied presentation values
        v
  Presentation model
        v
   UI document
        v
   UiDrawFrame
        v
    Renderer

Semantic actions
        ^
   UI document
```

State travels down as **copies**. Intent travels back up as **semantic actions**
carrying owned payloads. No pointer crosses in either direction -- not an element
pointer, not a DOM node, not an entity, not an editor object, not a callback a
module owns.

A UI document's own mutable state is presentation only: focus, text being typed,
a transient field value, selection inside a control, scroll offset, animation,
modal state. Everything authoritative stays with the game or the application, and
a UI control never commits it directly. A number typed into an inspector field
becomes a semantic action; the editor controller validates it, builds the
undoable command, and republishes the resulting model.

## 2. Layout of the code

```
engine/include/ui/        PUBLIC. Sencha concepts. No RmlUi type, ever.
engine/src/ui/            PRIVATE. The document-engine integration, and the
                          only place <RmlUi/...> or Rml:: may appear.
engine/src/ui/rml/        The interface implementations, grouped because they
                          are a family -- not a second firewall.
engine/include/render/ui/ Render-domain UI data. Plain CPU values, no backend.
engine/include/render/feature/UiRenderFeature.h
engine/include/graphics/vulkan/UiDrawPass.h
engine/include/graphics/vulkan/UiTextureResidency.h
```

`cmake/CheckConfinement.cmake` (ctest `ui_isolation`) enforces that boundary
across the engine, the editors, `app/`, `example/`, `templates/` and `test/`.

The line sits at `engine/src/ui/` rather than at `rml/` inside it, deliberately.
The runtime *is* the integration: its contexts and documents are RmlUi objects,
and an adapter hiding them would be an interface around one class with no
boundary behind it. What the guard protects is that nothing else -- above all
the installed public headers -- can name the layout engine.

That guard is load-bearing rather than tidy. `engine/include/` is installed
verbatim into the SDK, so an RmlUi include in one public header would oblige
Sencha to ship RmlUi's headers -- the position `imgui.h` is already in, and the
one this avoids repeating. The guard is also checked in the other direction:
`rmlui_core` is built with hidden visibility so its symbols never reach the
engine's dynamic symbol table, where a game module could bind to them and make
RmlUi part of the published surface by accident.

## 3. Build gating

| Switch | Covers |
|---|---|
| `SENCHA_ENABLE_UI` (ON) | `ui/`, `assets/ui/`, `render/ui/`, `UiRenderFeature`, `UiDrawPass`, `engine/shaders/ui.*`. Depends on RmlUi and FreeType. |

Without a render interface the runtime binds a recording no-op: documents still
load, lay out, and answer geometry queries. The UI tests exercise that path --
constructing the runtime with no graphics services -- which is what keeps the
split honest rather than aspirational.

`SENCHA_ENABLE_UI=OFF` is verified: the engine builds and RmlUi is absent from the link.

RmlUi is pinned at **6.3** via `FetchContent`, built STATIC and linked PRIVATE.
That is the opposite of the `imgui` treatment in the same file, for the reason
recorded there in reverse: imgui is an OBJECT library because a game module
links only `sencha::engine` yet may call ImGui for its own debug panels, so
those symbols must reach the export table. Nothing outside `engine/src/ui/rml/` calls RmlUi, so it must not be
re-exported. `RMLUI_DIR` substitutes a vendored copy.

FreeType is RmlUi's font engine, found with `find_package(Freetype REQUIRED)`.
Implementing `FontEngineInterface` ourselves buys nothing we need.

## 4. Render phases

```cpp
enum class RenderPhase : std::uint8_t
{ Offscreen = 0, MainColor = 1, Blended = 2, Post = 3, Output = 4, ApplicationUi = 5, Screen = 6,
  DevelopmentOverlay = 7, Count };
```

`Renderer::RecordSwapchainPhases` records Output and the two UI phases inside one
`vkCmdBeginRendering` scope, in order, and an empty bucket is skipped entirely.
Capture and the present transition stay after the last one, so a frame capture is
still the finished frame. UI pipelines disable depth test and write; the depth
attachment stays bound, as it already was for ImGui.

**ApplicationUi is authored, user-facing UI. DevelopmentOverlay is diagnostics.**
Kyusu's whole interface is `ApplicationUi`; `ImGuiDebugOverlay` (the console
and timing panels) is `DevelopmentOverlay`, so it stays readable on top of
whatever is underneath, in Kyusu as in any Sencha application.

Order within `ApplicationUi` follows registration, and the engine fixes when
it registers: `UiRenderFeature` is added after `Game::OnStart` returns, so any
application-UI feature a host registers during `OnStart` (Kyusu's content
layer) records under it. It registers under `kUiRenderFeatureId`, so a feature that has
to draw over authored UI declares that id as a dependency.

GPU scopes `Phase/ApplicationUi` and `Phase/DevelopmentOverlay` report each
bucket separately under `render.profile.mode gpu`.

## 5. Frame ordering

No new `FramePhase`. The existing ones cover it.

| Phase | UI work |
|---|---|
| `PumpPlatform` (1) | The device snapshot is folded first; surfaces are then offered the event in z-order (§6). |
| `PreSimulate` | The shell's own actions -- `ui.back`, `ui.accept`, the four directions -- resolve like any other mapped action, so they honour remapping and controller profiles. No document names a gamepad button. The engine declares them and merges them into every profile; see `docs/gameplay/pause.md`. A pause recognised here cancels this frame's remaining fixed ticks. |
| `Simulate` (8) | RmlUi is not involved. Fixed simulation never reads document state. |
| `Update` (10) | Host controllers run first, draining actions and publishing model values; the engine then calls the UI runtime's update **explicitly**, applying dirty values, processing the screen stack and navigation, and laying out. An action taken this frame is visible this frame, by mechanism -- not by having registered a system later than somebody else. |
| `ExtractRender` (11) | The runtime renders against the recording adapter and publishes an immutable `UiDrawFrame`. No GPU work. |
| `Render` (12) | `UiRenderFeature::OnDraw`, in the `ApplicationUi` bucket. |

## 6. Input

**The canonical device snapshot is authoritative and unconditional.**
`PlatformEventRouter::Route` folds every event into the `InputFrame` before
offering it to any consumer. A consumer claiming an event hides it from later
consumers -- never from the snapshot.

This is a correction, not a preference. Routing consumers ahead of capture means
a surface that claims a key-up throws the release edge away and the key reads as
held for as long as that surface is open. The engine used to compensate with a
blanket `ReleaseAllHeld()` every frame the console was open, which cleared
genuinely-held gameplay keys along with the stuck one. `PlatformEventRouterTests`
covers both directions.

Routing order mirrors the z-order in §4: diagnostics, then authored UI, then the
application (and an editor's own shell). Consumers register once, at startup, in that order, so
there is no per-event sorting and no priority number to keep in sync; the first
to claim an event ends the offer.

**A pointer gesture has one owner.** From a press in a window to the release of
the last button held there, that window's pointer events -- moves, presses,
releases, the wheel -- go only to whoever claimed the press: a consumer, or the
application when none did. The router owns this between consumers, per window
(`PlatformEventRouter::Gesture`): a drag in the world carried over a menu never
hovers or clicks it, and a menu's drag carried over the world never reaches the
application.

The authored UI is one consumer holding many surfaces, so it keeps the same rule
one level down. `UiRuntime` records, per surface, the buttons of presses its
document took (`Surface::HeldButtons`); while any is held that surface alone
hears its window's pointer (`PointerHolder`). The two layers answer different
questions -- which consumer owns the window's gesture, and which surface inside
the UI holds it -- and neither is derived from the other: the UI also runs
without a router (its tests drive it directly), and only it knows which buttons
its documents took rather than let through. They meet when a gesture ends:
the router's `GestureEnded` reaches the UI as `UiService::EndPointerGesture`,
which releases the holding surface's press.

A gesture whose release its owner will not see is ended, never left open. The
window losing focus, being hidden or minimized ends it, and the owning consumer
is told (`GestureEnded`); the application hears the window event itself. A host
that takes on a gesture a document began -- the editor's number scrub -- calls
`PlatformEventRouter::HandGestureToApplication`, which ends the document's side
and gives the rest, release included, to the application; it returns false when
the release has been heard already. The authored UI ends a press by letting go
with nothing under the pointer: nothing is clicked, and a drag ends where it
last was. A surface that stops taking input, or moves to another window, ends
its press the same way.

The platform frame follows the same rule. A window drawing its own decorations
answers the platform's hit test as client everywhere while a button is held
(`WindowFrameProbe::PointerHeld`): SDL's Wayland backend acts on the last answer
for every left-button event, a release included, and a release over the caption
or an edge was otherwise turned into a window move and never delivered.

A surface that consumed input **publishes** it in `InputFrame::UiCapture` rather
than hiding the events. Two kinds of reader care:

- **Mapped-action readers** ignore it. An `InputContextLease` already decides what
  they hear, and gameplay/editor-command suppression stays entirely that
  mechanism's job. The UI never decides which game controls cease to exist.
- **Raw `InputFrame` readers** gate on it, because the snapshot faithfully
  contains keystrokes typed into a console. The engine's own two (`ExitOnEscape`,
  `TogglePauseOnF1`) do. A game reading raw input should do the same or move to
  actions.

Text entry uses real platform text and IME events. A focused field starts
platform text input and reports its caret box so the IME puts candidates
somewhere other than on top of what is being composed; losing focus, or the
field being destroyed under the caret, stops it. Characters are never
reconstructed from keycodes -- that is wrong in every locale but the author's.

Text input is started and stopped rather than left on, because a platform with
it always active is one where the IME is always eligible to eat a keystroke
meant for the game. SDL has one switch per window and the debug overlay has
fields of its own, so `RmlTextInputBridge` never calls SDL: it holds and releases
`WindowTextInput` (`platform/WindowTextInput.h`), which keeps text input on while
either of them has a field ([the debug overlay](../debug/overlay.md#text-input)).

**Focus leaves when the person does.** The document engine moves focus only to
something a press lands on, so a press that lands on nothing -- empty space on
a pass-through surface, a point outside its placement, or anywhere on a surface
below one that took the press -- takes focus off whatever held it. So does a
surface losing `Full` input. Otherwise a field typed into and then clicked
away from keeps text input, and the next key meant for the world types into it
(`UiControlTests`).

**The wheel is consumed only where the document uses it.** The document
engine's own rule decides: the wheel is the document's when an element under
the pointer scrolled, when a `mousescroll` listener stopped it, or when an
element declares `overscroll-behavior: contain`, which holds the wheel even
where nothing scrolls. Everywhere else -- a HUD's full-screen container, a
panel with nothing to scroll -- it reaches the application, so a game hears its
wheel under any overlay. A panel that sits over a camera and must keep the
wheel from it declares `overscroll-behavior: contain` (the Shelf does).

Ctrl with the wheel is the engine's ordinary wheel too: it raises `mousescroll`
with `ctrl_key` set and then scrolls. An element that zooms on it opts out of
the scroll with the `wheel-zoom` attribute: Ctrl and the wheel over it, or
inside it, reach the document's listeners and stop there, nothing scrolls, and
the wheel is consumed (`RmlWheelZoom`, `UiInputTests`).

Hosts that keep a chosen row in view use `UiService::ScrollIntoView` (instant,
nearest edge, closest scrolling ancestor) and read the scroll state with
`MeasureScroll`, for example to request pictures only for rows in view.

### Navigation

`UiService::Navigate(surface, UiNavigation::…)` — Up, Down, Left, Right, Next,
Previous, Accept, Cancel. The host maps its own actions onto these; the layer
translates them into the focus and spatial navigation the document engine
already implements. No document names a key or a gamepad button anywhere in that
path, so remapping, controller profiles and accessibility settings keep working
without knowing a document exists.

### Authoring contracts worth knowing before they bite

**`pointer-events: none` on a full-screen root.** A document's `body` is
interactive by default, so a HUD covering the window counts as "the pointer is
over the UI" and quietly takes the mouse from the game. Interactive elements opt
back in with `pointer-events: auto`.

**`tab-index: auto` to be focusable.** An element without it is not in the tab
order, so navigation cannot reach it -- which means a controller and a keyboard
cannot either, however well the rest is wired.

The first two are silent when missed, which is why they are written down here and
exercised in `UiInputTests.cpp`.

**`autofocus` works each time a field appears.** An `<input>` that carries it
takes the keyboard when its document opens and again whenever a `data-if` or a
new row brings it into view, with what it holds selected, so typing replaces it
(`RmlInputElement`, `UiFieldFocusTests`). Any `<input>` gives the keyboard up
when it stops being shown. Show one such field at a time: of several that appear
together, the last has the keyboard. A focused field takes every key, so a
document that closes on Escape has the field report it (`data-event-keydown`).

**Opacity replaces, it does not compound.** The document engine inherits
`opacity` and uses each element's own value, unlike CSS, which multiplies down
the tree. An element that states its own opacity inside a container faded to
0 still draws: a shut card's read-only rows used to show through it. Nothing
inside a container that hides by fading may set `opacity`; dim it with a
colour role instead (`theme-muted` for a value shown but not offered).

**A scrolling region inside a flex column needs a zero basis.** The document
engine gives an auto-based flex item that is not itself a scroll container its
content's size as a minimum, and `min-height: 0` (already the initial value)
cannot lift it. A body between a bar and an edge declared `flex: 1 1 auto` grows
to hold every row, so its scrolling child has nothing to scroll. Declare it
`flex: 1 1 0` (the Shelf's `#shelf_body`), or make the item itself the scroll
container. Items that should keep their size inside a scrolling column say
`flex-shrink: 0`.

## 7. Rendering capability profile

Taken from RmlUi 6.3's `RenderInterface.h` and its render-interface
documentation, not assumed. The distinction matters because the *required* set
alone does not buy the visuals authored chrome wants.

**Tier 1.** The eight required methods (`CompileGeometry`, `RenderGeometry`,
`ReleaseGeometry`, `LoadTexture`, `GenerateTexture`, `ReleaseTexture`,
`EnableScissorRegion`, `SetScissorRegion`), plus `SetTransform`, plus
`EnableClipMask` / `RenderToClipMask`.

The clip mask is Tier 1 rather than Tier 2 deliberately: RmlUi needs it for
`border-radius` combined with `overflow`, and for `transform`/`perspective`, and
a rectangular scissor cannot express any of that -- while rounded panels are
most of what authored chrome is made of.

It is stencil-backed, following the semantics RmlUi's own backends use. `Set`
clears the stencil to zero and stamps one over the mask geometry; `SetInverse`
clears to one and stamps zero, so what passes is the area *outside*; `Intersect`
increments and raises the test reference, so a nested clip passes only where
every enclosing mask also covered. Four pipeline variants cover it, because
whether a draw writes the mask or tests against it is pipeline state: reference,
compare mask and write mask stay dynamic so nesting depth does not multiply
pipelines.

A device with no stencil-bearing depth format skips the mask writes, leaving the
draws it would have clipped unclipped, and says so once.

**Gradients: `CompileShader` and `RenderShader`.** The `linear-gradient`,
`radial-gradient` and `conic-gradient` decorators, plain or `repeating-`, draw.
`horizontal-gradient` and `vertical-gradient` always did: RmlUi draws them as
plain geometry with vertex colours, Tier 1, and never asks for a shader. Any
other shader name, a `shader()` decorator, is outside the profile and reported.

A compiled gradient is a `UiGradient`, which describes its shape, and a colour
ramp: `kUiGradientRampTexels` texels from the first stop to the last, minted as
a generated texture. Reading the shader dictionary and building the ramp is a
pure function (`engine/src/ui/rml/RmlGradient`); the recorder keeps only which
compiled gradient a shader handle names. A gradient's draw command is the
element's background shape, rounded corners included, with its UV the position
in the element's box in pixels; its `Texture` is the ramp, so residency and
recording comparison treat it as any generated texture, and its `Gradient` says
how to read it. The element's opacity rides in the vertex colour.

`UiGradient`'s fields, all in the box's pixels:

| Shape  | `Origin`        | `Axis`                                 | Stops are fractions of |
|--------|-----------------|----------------------------------------|------------------------|
| Linear | the start point | the vector from the start to the end   | its length             |
| Radial | the centre      | one over the radius, on each axis      | its radius             |
| Conic  | the centre      | the cosine and sine of the start angle | a turn                 |

A zero radius stores a very large inverse, which puts every point past the last
stop. `ui.frag.glsl` works out how far along the gradient each fragment is the
way RmlUi's own reference backend does, maps that onto the span between the
first and last stops (wrapping when repeating, clamping otherwise), and samples
the ramp between its end texel centres, so filtering never reaches past either
end whatever the sampler's address mode. The ramp's width comes from the bound
texture, not from a constant mirrored in the shader. The shape travels as a
two-bit field of the push constants' `Flags`, holding the `UiGradientShape`
value, so two shapes at once cannot be expressed. The parameters fit in the push
constants the pass already has (within the 128 bytes every device guarantees, checked at compile time),
so a gradient costs one draw like any box and needs no pipeline of its own. A
gradient whose ramp is not resident is skipped rather than drawn flat white.

Gradients with the same ramp pixels share one texture, so ten bar segments with
one bevel upload it once (`engine/src/ui/GradientRampPool`). RmlUi compiles a
gradient again every time its element resizes, so a ramp whose last gradient is
released stays until the next `TakeTextureChanges` rather than going at once:
one compiled again in between keeps its texture, and an animated width costs no
uploads. The pool has no fixed limit: it holds one ramp per distinct set of
colours that a live gradient uses, plus those let go of since the last
extraction, so it is bounded by what the open documents author.

**Tier 2 -- not implemented.** `PushLayer`/`CompositeLayers`/`PopLayer`,
`SaveLayerAsTexture`, `SaveLayerAsMaskImage`, `CompileFilter`. The RCSS
features that need them are **out of contract**: `box-shadow`,
`filter`/`backdrop-filter` and `mask-image`. A soft shadow or glow is a
gradient band behind the element.

**Vector shapes: `<sector>` and `<line>`.** A box cannot be a ring, a pie slice,
a petal or a line at an angle, and faking one with clip masks fails in two ways. Mask edges are not
antialiased. Cutting holes by painting one shape over another lets every
aliased edge show the colour underneath. So the runtime registers elements
that draw the shape itself, as a mesh with a one-pixel fringe of falling
coverage on every edge. That is how an immediate-mode vector painter
antialiases without multisampling, and it goes through the ordinary geometry
path with nothing new in the renderer (`engine/src/ui/rml/RmlShapeElement`,
`engine/src/ui/CoverageMesh`). A new shape adds its element and its mesh to
those.

```html
<sector start="40" sweep="60" inner="0.35"></sector>
<line points="0,1 0.5,0.2 1,0" unit="box"></line>
<line points="40,60 180,60 180,120" head="5"></line>
```

- **A line:** through `points`, each `x,y` from the element's corner, in pixels
  or, with `unit="box"`, in shares of the box. `stroke-width` of `stroke-color`
  paints it. `head` ends it in an arrow head that many widths long. Corners
  come to a point up to a right angle and are cut off past it, so a plot's
  spikes do not overshoot. A curve is given as enough points.
- **A sector:** an annular sector filling the element's box. The outer radius is
  half the box's smaller side.
  - `start`: degrees clockwise from straight up.
  - `sweep`: degrees, up to a full turn, which makes a ring.
  - `inner`: the inner radius as a fraction of the outer; 0 makes a disc or a
    pie.
- **A sector's paint:** RCSS properties the runtime adds. `fill-color` paints
  the shape. `stroke-width` of `stroke-color` is drawn inside its edge, with the fill
  inset by the same amount and its flanks kept parallel. The element's own
  background and border are a box's, as on any element, and are not used for
  the shape.
- **Data binding:** the attributes take `data-attr-*` like any other.
- **Inside `data-for`:** give the element content (`<sector ...></sector>`)
  or wrap it. A self-closing element has no inner markup for the loop to
  repeat.

The element costs nothing in a document that does not use it. A game's radial
menu, cooldown ring or gauge uses it the same way the editor's wheels do.

**Two guards, not one.** The runtime adapter overrides every optional method with
a diagnostic stub that logs once per site and draws nothing, so an unsupported
operation that actually reaches the renderer fails loudly. The `.sui` cooker
additionally lints for known Tier-2 triggers at cook time. The cooker is a
convenience and not the authority: inferring every renderer requirement
statically would mean reimplementing part of RmlUi's cascade.

### Stencil

Clip masks need a stencil aspect. `VulkanDepthTarget::ChooseDepthFormat` now
prefers `VK_FORMAT_D32_SFLOAT_S8_UINT`, then `D32_SFLOAT`, then
`D24_UNORM_S8_UINT` -- 32-bit float depth stays the first choice either way,
because depth precision is not a thing to trade for a stencil aspect. Verified
against the golden images: the format change moved no pixel.

The whole swapchain scope binds that stencil aspect, so **every pipeline
recording into it declares the format** -- the mesh and sky passes, and the
ImGui overlay. Dynamic rendering matches attachment formats, not intentions: a
pipeline that never touches the stencil still has to say so. Verified against
the golden images, which did not move.

A device offering no stencil-bearing depth format degrades `border-radius`
clipping to a rectangle with a one-time diagnostic rather than failing to
start.

## 8. Colour, alpha, and blend state

RmlUi hands over vertex colours **and** generated textures in **sRGB with
premultiplied alpha**, and expects `(ONE, ONE_MINUS_SRC_ALPHA)` blending. The
swapchain is `VK_FORMAT_B8G8R8A8_SRGB`, so the GPU encodes linear to sRGB on
write. Four rules follow, and they are the Stage 3 golden test's written
contract:

- **Vertex colours convert to linear before interpolation** -- in the vertex
  shader or at record time, never in the fragment shader. Interpolating sRGB
  values is wrong no matter what happens afterwards. Because they are
  premultiplied, the conversion is unpremultiply, convert, repremultiply.
  **Alpha is never converted.**
- **Generated textures are RGBA8 premultiplied sRGB**, not single-channel
  coverage. Sampling them through an `_SRGB` view would decode premultiplied
  values, which is also wrong, so they are converted once on the CPU at upload and
  uploaded as `R8G8B8A8_UNORM` holding linear premultiplied data.
- **Content textures** loaded as ordinary assets are straight-alpha sRGB: they
  sample through an `_SRGB` view and are premultiplied in the shader.
- **A gradient's ramp is the exception to linear upload.** Its texels are
  interpolated between the stops in premultiplied sRGB, which is what CSS
  specifies, so a gradient matches what its author sees in a browser. It is
  uploaded still in sRGB, because 8-bit linear has too few dark levels: a
  gradient between two near-blacks bands into visible steps. The gradient path
  decodes each sample (unpremultiply, convert, repremultiply).
- **Blend state:** `srcColor = ONE`, `dstColor = ONE_MINUS_SRC_ALPHA`,
  `srcAlpha = ONE`, `dstAlpha = ONE_MINUS_SRC_ALPHA`.

The editor already carries the sRGB half of this lesson: `EditorUiStyle` stores
its whole palette in linear for the same reason.

## 9. Resources and ownership

**RmlUi creates presentation-domain resources; the renderer creates GPU
resources.** The runtime links no backend header and owns no GPU object.

- `GenerateTexture` mints a `UiGeneratedTextureId` and stores CPU pixels. The
  upload, and later its release, travel in the extraction's
  `UiService::TakeTextureChanges()`, handed over once and moved rather than
  copied -- one list for every surface, never a
  surface's frame, because a glyph atlas belongs to a font and every pass that
  draws any surface names the same id. The host queues the list into the
  renderer's one `UiTextureResidency`; the first pass to draw authored UI in a
  frame materialises the uploads and stamps the releases against that frame's
  retirement clock. A release that happens between frames, a screen closing,
  waits in the same list instead of being lost with a frame record.
- `LoadTexture` resolves against the loaded package's **resource table** to an
  asset the open screen already holds a lease on. It performs no ad-hoc asset
  discovery: a source the table does not name is an authoring error, diagnosed as
  one, not fetched at render time.
- A source written `host:NAME` is a **host image**: pixels the host supplies at
  draw time -- a viewport's render, a thumbnail chosen at runtime, a preview.
  The host registers the name with `UiService::SetHostImage` (its natural size
  for layout) before a document naming it opens, and its render feature
  publishes what stands behind the id each frame through
  `UiTextureResidency::PublishHostImage`. The cook skips `host:` sources, the
  document never learns what the pixels are, and an image nothing is published
  under draws untextured. It samples as straight alpha, like content.

A submitted `UiDrawFrame` is self-contained. It holds **references to immutable
CPU geometry blobs**, not handles into a mutable store, so the render feature
never reaches back into runtime state. CPU geometry lifetime follows reference
lifetime; `GpuFrameRetirement` is used only for GPU resources still named by
submitted command buffers, which is what it is for.

Dependency lifetime has one owner per layer: the package cache owns cooked
package data, the preloader warms declared dependencies, and an **open screen
instance** owns the asset leases its document needs. Document lifetime and
resource lifetime then line up exactly.

That makes shutdown order a real contract rather than a detail. A host must call
`UiService::Shutdown()` while the asset caches are still alive -- from
`Game::OnShutdown`, not from wherever its `UiService` member happens to be
destroyed. A lease outliving the cache it references calls `Detach` on a
destroyed owner, which is a pure-virtual call at exit that points nowhere near
its cause.

## 10. Presentation models and semantic actions

A screen declares both when it opens, because the document engine binds a model
before it parses the document that reads it -- and an action the host never
declared is one it has no code to handle, better refused at open than dispatched
at runtime.

```cpp
UiScreenDesc desc;
desc.PackagePath = "asset://ui/hud.rml";
desc.ModelName   = "hud";
desc.Properties  = { { "health", UiValue(100.0) }, { "weapon", UiValue("none") } };
desc.Actions     = { "pause_quit" };
```

Ids are positional (`UiPropertyIdAt(0)`), so a host names them as constants
beside the description that declares them and never parses a path per frame.
`FindProperty`/`FindAction` resolve by name once for a host that would rather.

**Setting compares before it dirties.** A value equal to the one already there
marks nothing, so a HUD may publish every frame without re-evaluating every
binding that reads the property. `SetValue` returns whether anything changed.

**Actions carry copies and nothing else.** No element pointer, no DOM node, no
entity, no editor object, no callback the document registered. An action says
what was asked; turning `inspector.set_position` into a validated, undoable
command is the controller's job, which is what keeps undo, transactions and
scripting outside the presentation layer.

**Names must be identifiers.** A data expression reads `.` as member access, so
`pause.quit` is not a callback of that name -- it is the member `quit` of
something called `pause`, and binding it silently does nothing. The runtime
refuses a name it cannot bind, with the reason, at open. Use `pause_quit`.

**One model per name per surface.** A context holds a single data model under a
given name, so two screens on one surface declaring the same `ModelName` means
the second simply does not open. A stack of pages names them apart.

Geometry bound from a model goes through `data-style-width` and friends, not an
interpolated `style=""`: the engine substitutes data expressions in text and in
`data-*` attributes only.

**Every screen's expressions can bound a number.** Beside the document engine's
own transforms (`format`, `round`, `to_upper`, `to_lower`), the runtime
registers three on every surface's context: `value | min(a, ...)` and
`value | max(a, ...)` take the least or greatest of the piped value and their
arguments, and `value | clamp(low, high)` keeps it between the two -- so a bar
bound as `data-style-width="(fill | clamp(0, 100)) + '%'"` never overruns its
track whatever the host publishes. Values are read as numbers the way the
document engine's own `format` reads them, so text that is not a number reads as
0; a transform given too few values binds nothing and reports a warning naming
it.

**Two-way editing, without a control ever becoming authoritative.** A property
declared `Editable` gets a setter, so a bound control -- a text field, a slider,
a checkbox -- can write it. That write changes the *presentation copy* and
nothing else. It does not reach the application and it is not a commit: a value
someone is part-way through typing is presentation state, exactly like a scroll
offset.

The host learns what was typed by reading it back when the document raises the
action that says to -- an apply, a preview, a confirm -- and stays free to
validate it, transform it, or refuse it. That is what keeps undo, transactions,
validation and scripting on the far side of an explicit action. It is also why
cancelling and interruption are free: closing a screen mid-edit, or destroying
its surface, commits nothing, because the edit never went anywhere.

A property without `Editable` has no setter bound at all, so the engine refuses
the write rather than accepting it into a value nothing reads back.

**Lists** are declared separately (`UiScreenDesc::Arrays`) because the engine
binds an array by address rather than through the value getter. They are lists
of strings, deliberately: a presentation list is labels -- profile names, asset
paths, search results -- and a row needing more structure than that is a design
question rather than a missing overload. Same compare-then-dirty rule, so a
panel republishing its list every frame re-runs nothing.

**Rows** (`UiScreenDesc::RowLists`) are the shape most editor surfaces actually
present: an inspector's fields, a property sheet, a result set. A `UiRow` is a
label, a value and an optional detail -- strings, like a list, because
presentation is text and a number being edited is the text somebody is typing.
The host parses it when it reads the row back, which is also where it gets to
refuse "1.2.3" without the document ever having had an opinion.

A row's members are bound by pointer-to-member, so each is read-write: a control
inside a repeated row edits the presentation copy directly, with no setter per
row, and the value still goes no further than that copy until an action says to
read it. `UiRow::Editable` says whether the document should *offer* a control at
all -- an identity, an asset handle, a leaf the schema cannot express. It is
presentation metadata rather than a gate, because a struct member binds once for
the whole array and not once per element; a document that offers a control
anyway still only writes the copy, and the host is still what decides whether a
value read back becomes a change.

`UiRow::Key` is the host's name for a row, for an action to say which one it means, and
`UiRow::Group` the key of the row in another list it belongs under. A document shows one group of a
list with `data-if="row.group == ..."`; the host publishes them all.

A row also names the control a document should offer for it. `UiRow::Control`
is a name: the runtime's own pages use `text` (the default), `range`,
`choice` and `toggle` (`UiRowControls`), with `Min`/`Max`/`Step` for a range and
`Choices` for a drop-down or a toggle's two labels, and a host's documents agree on any others with the host (the
editor's are in `presenters/RowControls.h`); a document branches with
`data-if="row.editable && row.control == 'range'"`. `Editable`
still says whether a control is offered at all; `Control` says which. The value
stays text either way -- a slider bound to `row.value` writes its number back as
text, which is the same rule met from the other side. Two things about the
document engine shape how a host consumes these, and the shell's options page
is the worked example (`docs/gameplay/options.md`): a change event reaches the
`data-value` controller and a `data-event-change` controller in no defined
order, so an action should carry the value (`ev.value`) rather than have the
host reread the model; and a `<select>` whose value matches no option selects
its first and reports that as a change, so a host presenting a value it has no
label for appends it to the choices. A range is applied bounds first, from a value of 0, so one
whose `Min` is above 0 reports its `Min` as a change as it is filled in: count from 0 instead.

**A host publishes exactly the rows it means, and a list may shrink.** The
document engine updates a shrinking list's departing elements in the same pass
that removes them, and its own array binding refuses those reads with a warning
per binding. The runtime binds row lists through its own definition
(`UiRuntime::RowListDefinition`), which keeps the departing rows readable past
the list's end until the update that removes their elements has run, so no
host pads a list to the longest it has been (`UiDiagnosticsTests`).

The runtime declares the row and list types once per context
(`UiRuntime::DeclareModelTypes`), not per model: the type register is the
context's, a second declaration is a silent refusal that leaves a member
unbound, and an enum binds as an integer unless a string getter is registered
for it before any member of that type -- which is why `control` compares as a
name at all.

Rows also describe structure, because a tree and a grouped property sheet are
lists too. `Key` is the host's stable name for the row (a property path, an
entity id) and is what an action about a row should carry, never its position;
`Depth` nests it under the rows before it; `Icon` names an icon; `Selected`,
`Expanded`, `Mixed` and `Disabled` are its standing; `Parts` holds a vector's
components as text, edited side by side. `Control` adds `toggle`, `asset`,
`color` and `section`, the last being a heading rather than a value, and
`number` and `vector`: a number typed or dragged, with `Number`/`Min`/`Max`
when it is bounded, and numbers side by side in `Parts`, each named by the
`Choices` at its index and empty where it stands for several values. `Verbs`
are things to do about the row, offered beside it rather than as rows of their
own -- a section's commands, the cross that takes it away (`Removes`) -- each a
key the document raises back. All of it stays presentation: the host still
decides what a value read back means.

Arbitrary value structs are still not here. Rows cover what surfaces have asked
for; a shape rows cannot express is a design question when it turns up.

**Actions drain per screen.** `DrainActions(screen)` is what a controller that
owns a screen calls. The no-argument overload takes every screen's, which is
right for a host that owns them all and wrong the moment a second controller
exists: whichever ran first would swallow the other's actions, and the other
would simply never hear what its document asked for.

**Actions can reach authored verbs.** `UiVerbBindings` (`engine/include/ui/`)
turns one screen's drained actions into invocations of compiled bindings from
an `authored.bindings` asset: a mapping names a declared action, a binding key,
and how each presentation argument becomes one of the binding's declared inputs
(kind in, kind out, both explicit -- an `Id` payload is never inferred into an
entity). It compiles the mapping against the exact opening of the screen, so a
reopen or a reordered declaration recompiles the screen-local ids; it consumes
a batch the host already drained, never draining itself. The stock shell's
entries take the other route -- a binding key per entry, resolved by
`PauseMenu` -- see `docs/gameplay/pause.md`.

### The engine drives it

`Engine::Ui()` from `Game::OnStart` onward. The engine calls the runtime's update
inside `FramePhase::Update` **immediately after** dispatching the game's
frame-update systems -- explicitly, not by registering a system that happens to
sort later. Host controllers drain actions, change state and republish values in
their own systems; the engine then applies what they published and lays out. That
is what makes an action taken this frame visible in this frame, and it is a
guarantee the engine owes rather than one a module could arrange for itself.

Extraction follows in `ExtractRender`, and the engine stages the render feature
for every host, so a game gets authored UI drawing without assembling anything.

## 11. The content path

```
.rml + the .rcss files it imports
        |  UiPackageImporter (sencha_cook)
        v
     .sui  ---- declares ---->  Font / Texture assets
        |                        (referenced, never inlined)
        v
   AssetSystem  ->  UiPackageCache
        |
        v
   an open screen, which holds the leases
```

`.sui` carries the root markup, every stylesheet blob, the resource table, and
the constructs the cooker noticed are outside the profile. A package opens with
no filesystem beneath it -- which is why stylesheets are copied in, while fonts
and textures, being real assets with their own identity, are referenced.

Only the root `.rml` is a cooked asset. A `.rcss` has no runtime identity of its
own; a document that imports it carries a copy.

**Stylesheets are inputs to freshness, not just to the cook.** The importer reads
them through `ImportInput::Sources` and lists them in
`ImportResult::AdditionalSources`; the driver records them in the cooked index
and folds them into the fingerprint, so editing a shared theme recooks every
document that imports it. That is what `kCookedCacheIndexVersion` 8 is for.
Reading a sibling any other way would leave it outside the hash, and a stale
build cache is a worse failure than a missing feature because nothing about it
looks wrong.

**A document can include a part.** `<include src="parts/row.rmlpart" sheet="tool"/>`
is replaced at cook time by the part's text, every `${sheet}` in it standing for
`tool`, so one piece of markup serves several places that differ only by name
(the editor's tool and selection sheets share `parts/sheet_rows.rmlpart`). A part
resolves against the file that names it, may include others, and is recorded
like a stylesheet, so editing it recooks every document that includes it; a part
is not a document of its own (`.rmlpart` is not cooked) and the document engine
never sees an `<include>`. A name a part uses that its include does not give, a
missing part and a cycle are cook errors.

Images a document names are ordinary textures, and that includes vector art:
an `.svg` cooks to a texture like a `.png` does, so a document writes
`icons/move.svg` and tints the white art with `image-color`.

The system bridge answers the document engine's ambient requests with the
platform's: the desktop clipboard for a field's copy and paste, and the
platform's own pointer shapes for a document's `cursor` property.

Fonts cook `.ttf`/`.otf` to `.sfont`: the face bytes unchanged, plus the family,
style and weight, taken from the filename convention (`Inter-BoldItalic.ttf`)
and overridable in a `.meta` sidecar. No glyphs are baked. An atlas depends on
the size a document asks for and on the renderer that samples it, so it belongs
to the runtime that draws the text.

A document declares the faces it uses in RCSS, with `@font-face`, and the
document engine loads them through the file interface like any other resource --
the runtime answers that request with the cooked bytes the open screen leases.
Registering them a second time from the cooked metadata would be a competing
source of truth for what a face is called, so the runtime does not; the `.sfont`
metadata is the default for registering a face programmatically instead.

**The base stylesheet.** The document engine supplies no default styles: every
element is inline and the body takes no size of its own. `engine/assets/ui/base.rcss`
holds the defaults a document would otherwise repeat -- block display for
`body`, `div`, `p` and the headings, and a body that fills its surface with no
margin -- and nothing visual, no colour, font or spacing. A document links it
by its content path, `<link type="text/rcss" href="/ui/base.rcss"/>`, from
whichever content root it lives in, as the engine's `pause.rml` and
`options.rml` do. The cook resolves a stylesheet, an include or any other input
in the root being cooked first and in the engine's content root after it
(`EngineContentSources`), the order the runtime reads them in, so a game's own
`ui/base.rcss` replaces the engine's and a document in a game root reaches the
engine's without a copy. Either way the sheet is recorded as the document's
input: editing it recooks every document that links it, in every root, at the
next cook, and a watched root's dependents are recooked when the engine's file
changes (`SourceReloadRoots`). The engine's sources lie beside its package
(`docs/building.md`, "Sencha's own content"); when `SENCHA_ENGINE_CONTENT` names a
folder, that folder is where they are looked for.

## 12. The authoring loop

```
edit .rml / .rcss
        |  source watcher
        v
  is it an asset?  ── no ──>  which cooks recorded it as an input?
        | yes                          |  (CookedSourceEntry::AdditionalSources)
        v                              v
   re-cook it  <───────────────  re-cook each of those
        v
   .sui reload  ->  UiPackageCache::ReloadInPlace  (slot, handle, refcount kept)
        v
   open screens rebuild
```

A `.rcss` is not an asset -- it has no runtime identity, and a document that
imports it carries a copy. So editing one reaches the runtime the same way it
reaches the cook: by asking which cooks recorded it as an input. The index
already knows, because the cook had to record it to get freshness right (§11),
so this is a lookup rather than a guess. Without it, editing a shared stylesheet
would watch the file, notice the change, and do nothing.

**What survives a rebuild** is the point, not the rebuild itself:

- the presentation model -- every value and list the host published, so a HUD
  does not forget the health it was showing because somebody moved a margin;
- the screen handle and every id resolved from it, so a host that resolved its
  properties once at open does not start addressing the wrong ones;
- the screen's place in its surface, its modal flag, and the leases it holds.

Focus and scroll are **not** carried yet. They are cheap to add and were left
until a surface complains, which is the same rule the rest of this followed.

The document engine caches parsed stylesheets, templates and font faces by name,
so all three are dropped before a rebuild -- otherwise it answers from what it
parsed the first time and the edit never appears. Font faces are keyed by family
rather than by the asset they came from, so there is no way to drop one without
dropping the set; a rebuild immediately re-requests each through the file
interface, which answers from the leases the screens hold.

**The previous-valid-document guarantee comes from the cook, not from here.** A
source that fails to cook produces no artifact, so the package in the cache is
untouched and no reload is triggered: the document already open keeps running
and the author sees the cook error. What this layer handles is the rarer case of
a package that cooked but could not construct, which leaves the screen open and
empty with the reason logged, once -- the version is stamped before the attempt
so a broken document is not retried at frame rate.

Kyusu watches its own UI root, so editing the editor's interface while the editor
is running is a save-and-look loop rather than a restart. The watcher, reloader
and importer assembly is the cook library's `SourceReloadRoots`
(`cook/include/assets/hotreload/`), owned by Kyusu's `ProjectSession` over the
project's roots, the engine's and the editor's own; the UI previewer
(`editor/ui_preview/`) shows the open document rebuilt on every save, with the
diagnostics above among the editor's problems.

### Testing a layout

`sencha::testing` is the engine's header-only test support for a game's own
tests; a game links it beside `sencha::engine` and the GoogleTest it finds
itself, and it brings `sencha::cook` with it. `UiLayout`
(`sencha/testing/UiLayoutTest.h`) lays out a document from its sources with no
window and no device: it holds a temporary content root (`Content()`, which
copies a game's `assets/ui` in or writes files), cooks and mounts it as a game's
root is cooked (`Mount`), and opens a `UiScreenDesc` on a surface at a size and
scale (`Open`). After `Refresh` -- update and record, as a frame does -- it
answers `BoxOf(id)`, `BoxesWithClass(name)` (the laid-out elements carrying a
class, in document order), `Drew()` and `NoErrors()`, an assertion naming every
error the layer reported. `UiLayoutTest` is the same as a fixture for a test
with none of its own, and `OpenMarkup` writes a one-off document over the base
stylesheet; the engine's own layout tests are written against it.

### The preview model

The previewer opens a document against a preview model: what a host would
declare for it (its `UiScreenDesc`, minus the package path) and the values that
host would publish, kept beside the document as `<name>.preview.json`
(`UiPreviewModel`). The sidecar is the authoritative preview schema. It travels
with the document, so a second author sees it rendered rather than blank; a
test opens the document with it, so preview and test cannot drift; a template
ships its UI with one, which a new author reads by opening it. The bindings a
document asks for and the model misses (`BindingMisses`) help write it
incrementally; they never replace it.

Values are written with an explicit kind. "1", 1 and 1.0 are three different
presentation values, and a document that compares one of them to a literal
cares which.

In Kyusu the sidecar is a document of the editor's journal like any other
(`SnapshotDocument`): a model edit is an undoable step, Save and Save All write
it, and closing UI Preview or the editor with an unsaved model asks first.

## 13. Rendering destinations

**One surface per host surface, not per controller.** Focus and modality are
arbitrated within a surface, so a dialog opened on a surface of its own would
take focus from nothing while the screens it meant to block kept taking clicks.
Kyusu creates one surface for its window and hands it to every authored
controller; the surface follows the window, because a retained document
re-flows on a resize where a baked font atlas cannot.

**A surface lives on one platform window.** `SetSurfaceWindow(surface, id)`
names it (0, the default, is the primary). The surface hears only that window's
events -- routed by the id the platform stamped on each event, so a click in one
window never presses a button that sits at the same point in another -- its
frames carry the window (`UiDrawFrame::WindowId`), a `UiRenderFeature` draws only
its own window's frames, and a field focused there takes text input on that
window. `Capture(windowId)` answers for one window, which is what a host routing
each window's input to its own shortcuts asks; `Capture()` still answers for all.
A host presenting authored UI in a second window adds a `UiRenderFeature` for
that window, scoped to its presentation.

**A surface draws in a layer.** `SetSurfaceLayer(surface, layer)` (0 by
default) says which of its window's `UiRenderFeature`s draws it, and its frames
carry the layer (`UiDrawFrame::Layer`). A window has the layer-0 feature; a host
that draws UI of its own between two authored layers -- an editor whose
display-only view surface sits under its legacy panels and whose shell sits
over them -- stages one more `UiRenderFeature` for the lower layer and orders
its own feature after it with `DependsOn`. Layers order drawing and nothing
else: input reaches surfaces by their input policy whatever their layer, which
is why a lower layer's surface is normally `Disabled`.

**A surface can follow its window.** Whoever owns a window publishes what it
measures, `SetWindowView(windowId, { extent, scale })`, and every surface made
with `CreateWindowSurface(name, order, windowId)` takes each view as it arrives: created
at the last one, resized and rescaled with every one after, and moved onto the
new window's view by `SetSurfaceWindow`. A view with no area -- a minimised
window -- is ignored, so a following surface keeps laying out against the last
real one rather than collapsing. The engine publishes the primary window's view
every frame (`Engine::PublishWindowView`, window 0), which is what the
application shell's surface follows, and Kyusu's shell windows publish theirs
with the editor's chosen UI scale. Following is not optional for a window's UI:
a surface still holding the extent it was created with lays out for a window
that is no longer there, and one whose scale was never set treats `dp` as `px`
and renders half-size on a HiDPI display. A host that sizes a following surface
by hand is overruled by the next view. The service keeps one view per window
that has published, for its own lifetime: a handful of records, bounded by the
windows a process opens.

**One authored screen on a surface of its own** is `UiStandaloneScreen`
(`ui/UiStandaloneScreen.h`): a HUD, an overlay, a screen on a prop. It opens the
first time it is asked to once the UI service is ready -- over the window, as a
following surface with the input policy given, once the window has published a
view; or into a named target texture at a fixed extent -- and a screen that
fails to open is not tried again until `Close`, which destroys its surface. It
holds the service it opened on, so it must be closed before that service shuts
down; a game closes it from its shutdown hook, as it would any lease. Calling
its open every frame is the intended use: it costs a flag test once open, and a
game never reads the window or includes a platform header to draw a HUD.

**Where a surface's recording goes is the surface's `UiSurfaceDestination`.**
`Window` (the default) is drawn by the engine's own `UiRenderFeature` into the
swapchain in the `ApplicationUi` phase. `Offscreen` is published through
`UiService::OffscreenFrame(surface)` and never drawn to the window; whichever
host feature asked for it draws it into a target of its own with a `UiDrawPass`
instance of its own. For it the engine learns only the split -- `ExtractRender`
sorts recordings into a list per destination. The target, its format and its
presentation stay the host's, which is what `RenderTargetStore` and the host
images already said about editor viewports.

`Texture` is drawn by the engine, not a host: `UiService::SetSurfaceTexture(surface,
name)` sends the surface there, and `UiTextureRenderFeature`, which the engine stages
for every host with a device, draws it into the target texture `name` that materials
sample as `target:NAME` (`docs/renderer/resources.md`, "Target textures"). A game puts
a document on a screen in the world with a surface, a name and a material, and writes
no render code. The texture surface hears no input, having no place in any window.
Its recording is published every frame it lives, empty or not
(`UiService::TextureFrames`), so the feature can tell a surface that drew nothing
(clear the texture) from one that is gone (withdraw it). The feature redraws only on
a frame the recording changed (`SameUiRecording`), and a surface is drawn at its own
size, one pixel to a texel, so a screen's document is laid out for its texture.

Both offscreen consumers open their target with `UiTargetScope`, so a document clips
through the stencil identically on the window, in a preview and on a screen.

The editor family's consumer is `UiSurfaceTargetRenderFeature`
(`editor/common/src/render/`): one `Offscreen`-phase feature, N surface-to-target
bindings, each target sized from `GetSurfaceSize` every frame so the pass's
projection (taken from the surface) and its viewport (taken from the target)
agree. A binding is the host's declaration, not device state: it is made while
the workspace is wiring itself -- before any feature has been set up -- and the
target behind it is created on the first frame it is shown and remade after a
teardown. Each frame the workspace names the host image to show it in
(`Show(binding, image)`), and the feature publishes the target's bindless slot
to that image once the frame's recording ends. Three facts fix the details:

- the target is `B8G8R8A8_SRGB` like the swapchain: the shaders output linear and
  rely on encode-on-write, and sampled back through a host image into an sRGB
  swapchain the round trip is exact;
- it is cleared opaque with the host's ground colour, so the document composites
  the same whatever shows it;
- it carries a stencil aspect when the device has one (`FormatHasStencil`), so a
  clip mask renders the same as on the swapchain instead of falling back to the
  rectangular clip the pass warns about.

**Placement is the surface's too.** `SetSurfacePlacement(surface, windowRect)`
says where a surface sits in the window, in window points; the runtime maps
pointer events through it (`MapWindowPointToSurface`, pure and tested) and
delivers surface pixels to the document. The mapping is
`(point - rect.origin) * surface / rect.size` and never consults display density
-- density enters only through which surface size the host chose. Without a
placement the surface is the window, which is what every host had before. A
`UiSurfaceInputPolicy` says what is delivered at all: `Disabled` nothing (a host
may still ask `ElementAt` with a point it mapped itself), `Pointer` pointer and
wheel, `Full` keys and text as well. A drag that started inside a placement keeps
the pointer until the button comes up, wherever it comes up, so a slider survives
an overshoot; leaving the placement sends the document one mouse-leave.

**A surface has a stack order.** `UiStackOrder` wraps an integer and is given
at creation (`CreateSurface`, `CreateWindowSurface`, `UiStandaloneScreen::OpenOverWindow`)
or later with `SetSurfaceStackOrder`; `kUiStackOrderDefault` (0) is what a host
that never states one gets. It follows the name or size in every creation call,
before a window id, because an order is stated far more often than a second
window; being its own type, a window id left in its old place does not compile
as an order. A higher order is drawn later and offered input
first. Equal orders stack in creation order, the later surface on top. Creation
is counted by the runtime, not read from the surface's slot, so a surface that
closes and reopens lands above its equals rather than wherever a freed slot
happens to sit, and a reused slot starts with nothing of the surface before
it. `UiRuntime::RebuildStackOrder` is the one place the order is computed: the
draw order (`ExtractRender` publishes frames in it) and the input order are both
built there, whenever a surface is created, changes destination or changes
order. This is not the layer above, which picks a render feature; within a
layer's feature, frames are drawn in stack order.

The application shell's surface (the pause and options menus, created by
`Engine`) has `kUiStackOrderShell` (1,000,000). Games use orders below it, and
should keep to a range they name once, such as -1000 to 1000, so a HUD's place is
read from one table rather than from who registered first. Orders at or above
`kUiStackOrderShell` are the engine's.

**A window's own surfaces are above its offscreen ones.** Events are offered
topmost first and stop at the first surface that consumes them. A window
surface is drawn over everything its host composites, an offscreen surface's
picture included, so window surfaces are asked first, whatever their stack
order; within each kind, stack order decides. A previewed document placed under
an editor's panels therefore never takes a click aimed at a panel, however late
it was created. A surface under a consumed move is sent a mouse-leave, so
nothing on it stays hovered.

### Inspection

An inspector asks the layer, never the document engine. `ElementAt(surface,
point)`, `DescribeElement`, `ElementChildren`, `ElementTree` and
`ComputedProperty` answer in plain data (`UiElementInfo`: tag, id, classes,
attributes, the four boxes in surface pixels, parent, depth). A `UiElementRef` is
an opaque ticket -- a slot in the owning screen's table plus a serial, backed by
a weak observer on the element -- that stops resolving when its element is gone:
removed by a model-driven update, replaced by a rebuild after an edit, its screen
closed. It is never a position in the tree, because positions move when the tree
does.

### Diagnostics

Everything the layer notices goes through one `UiDiagnosticLog`, which forwards
to the logger and keeps a ring of 256 for `DrainDiagnostics()`. An entry carries
two orthogonal facts -- `Source` (cook, runtime, document engine) and `Kind`
(unsupported style, package unavailable, resource unresolved, model refused,
document invalid, rebuild failed, binding missing, member missing, event
callback missing, other) -- and attribution filled only when the layer knows it.
The rules are worth stating because they decide what a tool can promise:

- a cook note knows its `Path` and `Line`, and the screen it was surfaced for;
- a runtime refusal knows the `Path` it refused;
- the document engine's parse-time evaluations (`{{title}}` in body text) happen
  while a screen is being opened or rebuilt, so they know the `Screen`;
- its update-time evaluations (a member inside a `data-for` row) happen during a
  surface's update, which the engine does not attribute to a document, so they
  know the `Surface` and the `Screen` only when that surface has exactly one;
- an undeclared event callback is reported when the event fires, not before;
- nothing knows an element. The field does not exist rather than being empty.

The bridge that owns the document engine's log wording extracts the `Variable`
from its three binding messages, under a test pinned to the vendored version, so
an engine upgrade fails there rather than in a tool. `DrainDiagnostics` is
destructive and meant for one consumer per service; a host with several
interested parties drains once and fans out.

Per-panel parity is separate work and belongs to each panel. Kyusu's
inspector is now its selection drawer: every component the schema describes,
the components whose `EditorComponentAdapter` authors its own properties (brush
modifiers, the gameplay vocabularies, world docks), adding and removing
components and resetting a scene instance's overrides -- all as property nodes
and verbs the shell presents as rows, with the ImGui inspector gone.

**A scrollbar needs a size.** A container with `overflow: auto` whose content
overflows builds a scrollbar from `scrollbarvertical` and its parts; with no
width given, the scrollbar takes the container's whole width and what it
scrolls is laid out at none. Kyusu's `controls.rcss` sizes them, and scopes the
range input's own `slidertrack`/`sliderbar` rules under `input` so they do not
reach a scrollbar's parts of the same names.

**Authored lengths are `dp`, not `px`.** A surface carries the display scale its
host resolved, and the document engine applies that to the `dp` unit alone. A
stylesheet written in `px` ignores the setting and renders half-size beside
chrome that did not -- which is what Kyusu's authored surfaces did until it was
measured. At scale 1 the two units are the same number, which is exactly why the
mistake is invisible until somebody has a HiDPI display.

## 14. Themes

An application's theme is presentation policy the host owns. Authored documents
do not carry it, and it does not travel through a presentation model -- a model
is what a surface presents, and a colour is not that.

So the host writes a stylesheet, and the runtime answers a name the packages
already reference from the host's copy rather than the one cooked into each:

```cpp
ui.SetHostStyleSheet("theme.rcss", BuildAuthoredThemeStyleSheet());
```

Concrete RCSS text. There is no variable system and no styling engine here:
whoever owns a theme already holds concrete colours and already knows how to
write a rule. RCSS has no variables, and acquiring opinions about colour names
to work around that would put a second theme system inside the UI layer.

**Structure and appearance are split by file, and the split is load-bearing.**
A document's own stylesheet owns every size, position, width and font size; the
theme owns colours and nothing else. That is what lets the same document lay out
identically under any theme, and identically in a headless process that supplies
none -- and it is what makes a theme change a restyle instead of a relayout. A
fitness test asserts the generated sheet sets no geometric property, and another
asserts every `theme-*` role a shipped document names is one the generator
defines, because an undefined class is not an error in RCSS: the element simply
goes unpainted.

**A package still carries its own copy.** The cook has to resolve every import,
and a process that supplies nothing should still show a readable document rather
than an unpainted one on an unpainted ground. `editor/ui/theme.rcss` is that
fallback, and deliberately does not try to match any theme -- parity is the
generator's job and a second set of colours would only drift from it.

**Changing it restyles rather than rebuilds.** A theme change reaches open
documents through `ElementDocument::ReloadStyleSheet`, so the tree, the focus,
the caret and the scroll offsets all survive: somebody mid-edit when a theme
changes does not lose the field they were in. A rebuild is what a *source* edit
gets (§12), because there the markup itself may have changed.

One version counter covers the whole host sheet set rather than one per sheet. A
theme change is rare and a document does not report which sheets it read, so
working out who was affected would cost more bookkeeping than restyling
everything.

Kyusu refreshes it at the same frame boundary that commits a theme, loads the
chrome textures it names, and rebuilds the shell atlas -- one frame, one theme.

## 15. What it costs

Measured, because the plan's own rule is evidence before any caching, batching
or persistent geometry work.

Kyusu, `build-profile` (`-O3`), a 1280x720 window, the authored inspector open
over a pawn prefab (about 45 rows across seven components), medians over 130
frames past warm-up:

| | 1x display scale | 2x |
|---|---|---|
| `Ui/Update` (apply + layout) | 0.030 ms | 0.032 ms |
| `Ui/Extract` (record the draw frame) | 0.050 ms | 0.049 ms |
| `Phase_ApplicationUi` GPU | 0.078 ms | 0.078 ms |
| draw calls | 140 | 95 |
| triangles | 2762 | 1932 |
| generated-texture uploads, steady state | 0 | 0 |

About 0.16 ms of a 6.8 ms frame, roughly 2%, and flat in display scale: at 2x
the document re-flows and fewer rows fit, so the work goes down rather than up.
Texture uploads settle at zero, which is the number that says the font atlas is
not being re-minted.

**So no caching and no batching.** 140 draw calls for one panel is one per
element and looks alarming until it is measured; the pass that submits them
costs 0.078 ms. Retained layout is doing its job -- an update that applies what
a host published and re-lays-out costs 0.03 ms, which is why publishing every
frame is a reasonable thing for a host to do.

**`<sector>` vector shapes.** The editor's tool wheel with a fan up (22 sectors
and 9 glyph wells, at 1920x1080) was compared with the same document drawn as
rounded boxes. It ran in `build-profile`, publishing through the wheel's row
path, averaged over 2000 frames:

| | sectors | boxes |
|---|---|---|
| held still: `Update` + `Extract` | 0.5 + 3.8 us | 0.5 + 2.8 us |
| the hot petal changing every frame | 79.5 + 20.8 us | 85.7 + 36.4 us |
| vertices / triangles | 4104 / 5990 | 1916 / 1862 |

A sector rebuilds its mesh only when its attributes, paint or size change. So
a held wheel costs a microsecond more than boxes would, and a changing one
costs less, since it rebuilds only the sectors that changed. The price is
about three times the triangles, which is nothing to a GPU at this count.

**Take these from a Release build or not at all.** The same run under the `dev`
preset reports `Ui/Extract` at 0.76 ms -- sixteen times higher, and enough to
justify optimisation work that the shipping binary does not need. The `profile`
preset exists for this and says so in its own description.

The counters are `RenderStats::Ui*` (draws, triangles, texture uploads and
bytes), in the capture record and in the debug stats panel. `CpuScope::UiUpdate`
and `UiExtract` are the two spans. `Ui/Update` is measured by `UiService` and
reported during extraction rather than timed in place: the scope set is reset at
the top of the extract phase, so a span timed during `Update` would be wiped
before the frame record is taken.

## 16. What does not belong here

Kyusu's spatial interaction stays purpose-built: transform gizmos, resize
handles, carve, clip planes and pins, face highlights, vertex/edge/face selection,
measurement, snapping feedback, viewport annotations, the tool wheel. These
operate on geometry and need viewport-aware hit testing, projection and
manipulation. Expressing their *interaction* as documents would weaken them.

Their *presentation* is a document where it can be: a pure face model computed
from the same layout the hit test uses, published as rows to a display-only
surface. The radial wheels draw that way (`RadialMenuFace`,
`editor/ui/wheel.rml`). Every plate, rim, petal and mark is one `<sector>`
(§7), exactly its own shape, listed back to front.

Dear ImGui keeps the work it is good at: the profiler, render statistics, ECS
inspection, memory and networking diagnostics, experimental controls, and any
surface an engineer wants to exist ten minutes from now. It is never the
substrate for Kyusu's designed experience: no file under `editor/` names ImGui
(rule F of `scripts/check_editor_layering.sh`), and the overlay is the only
ImGui in a Kyusu window.

## 17. Related documents

| Doc | Relationship |
|---|---|
| `docs/plans/engine-roadmap.md` | Owns versions and sequencing. Track A item 9 is this work. |
| `docs/renderer/features-and-passes.md` | The phase and feature contract this plugs into. |
| `docs/assets/architecture.md` | The asset kind, staging, and lease machinery `.sui` and fonts use unchanged. |
| `docs/renderer/frame.md` | Where extraction and recording sit in the frame. |
