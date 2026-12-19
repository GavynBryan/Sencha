#pragma once

#include <graphics/RenderExtent.h>
#include <input/UiInputCapture.h>
#include <render/ui/UiDrawFrame.h>
#include <ui/UiAction.h>
#include <ui/UiDiagnostic.h>
#include <ui/UiElementInfo.h>
#include <ui/UiScreenDesc.h>
#include <ui/UiScreenHandle.h>
#include <ui/UiSurface.h>

#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

class AssetSystem;
class FontFaceCache;
class LoggingProvider;
class TextureCache;
class UiPackageCache;
class UiRuntime;
class WindowTextInput;
struct SDL_Window;

//=============================================================================
// UiService
//
// The authored UI layer as a game or a Sencha application sees it: surfaces,
// screens, and -- from Stage 4 -- presentation models and semantic actions.
//
// This is the whole public surface. It names no RmlUi type and never will;
// cmake/CheckUiIsolation.cmake is what keeps that true rather than aspirational.
// A host that wanted the DOM would be reaching past the boundary this layer
// exists to draw, and would couple itself to a layout engine that is an
// implementation choice.
//
// Owner-thread only. Documents, layout and the screen stack are all touched
// from the frame loop; nothing here is safe to call from a task thread.
//=============================================================================
class UiService
{
public:
    // `textures` may be null: a process with no texture cache simply cannot
    // resolve content images, and says so when a document asks for one.
    // `window` is what text input is held on, through `textInput`. Both null in
    // a process with no window: documents still load and lay out, and a text
    // field simply never asks the platform for an input method.
    UiService(LoggingProvider& logging,
              AssetSystem& assets,
              UiPackageCache& packages,
              FontFaceCache& fonts,
              TextureCache* textures = nullptr,
              SDL_Window* window = nullptr,
              WindowTextInput* textInput = nullptr);
    ~UiService();

    UiService(const UiService&) = delete;
    UiService& operator=(const UiService&) = delete;
    UiService(UiService&&) = delete;
    UiService& operator=(UiService&&) = delete;

    // Closes every screen and surface, releasing the asset leases they hold.
    //
    // A host MUST call this while the asset caches are still alive -- from
    // Game::OnShutdown, not from wherever its UiService member happens to be
    // destroyed. A lease outliving the cache it references calls Detach on a
    // destroyed owner, which is a pure-virtual call, not a leak: it takes the
    // process down at exit and points nowhere near the cause.
    //
    // Idempotent, and the destructor calls it too, so a host whose ordering is
    // already correct needs nothing extra.
    void Shutdown();

    // False when the document engine could not be brought up. Every call below
    // is a safe no-op in that state rather than a crash: a game whose UI failed
    // to initialise should lose its menus, not its process.
    [[nodiscard]] bool IsReady() const;

    // -- surfaces ------------------------------------------------------------

    [[nodiscard]] UiSurfaceId CreateSurface(std::string_view name, RenderExtent size,
                                            UiStackOrder order = kUiStackOrderDefault);
    void DestroySurface(UiSurfaceId surface);

    [[nodiscard]] UiSurfaceId CreateWindowSurface(std::string_view name, UiStackOrder order = kUiStackOrderDefault,
                                                  std::uint32_t platformWindowId = 0);
    [[nodiscard]] bool FollowsWindow(UiSurfaceId surface) const;

    void SetWindowView(std::uint32_t platformWindowId, UiWindowView view);
    [[nodiscard]] std::optional<UiWindowView> GetWindowView(std::uint32_t platformWindowId = 0) const;

    // Re-lays-out every screen on the surface. Called on window resize and on a
    // UI scale change -- a retained document re-flows where a baked atlas
    // cannot, which is why UI scale is live here and not latched at startup.
    void SetSurfaceSize(UiSurfaceId surface, RenderExtent size);
    [[nodiscard]] RenderExtent GetSurfaceSize(UiSurfaceId surface) const;

    // Display scale, as a ratio against authored lengths: 2.0 makes a 100px
    // panel cover 200 physical pixels. Live, not latched at startup -- a
    // retained document re-flows when it changes, which is exactly what a baked
    // immediate-mode font atlas cannot do. Clamped to a sane range.
    void SetSurfaceScale(UiSurfaceId surface, float scale);
    [[nodiscard]] float GetSurfaceScale(UiSurfaceId surface) const;

    // Where the surface is shown, in window points (UiSurfacePlacement.h names
    // the spaces). Pointer events inside the rect are mapped into surface
    // pixels; events outside never reach the surface -- unless a press inside
    // is still held, in which case the drag follows the pointer out and back,
    // because leaving a slider's track by five pixels is not letting go of it.
    // nullopt, the default, is the whole window at one pixel per point.
    void SetSurfacePlacement(UiSurfaceId surface, std::optional<Rect2d> windowRect);
    [[nodiscard]] std::optional<Rect2d> GetSurfacePlacement(UiSurfaceId surface) const;

    // Whether the pointer is over the surface -- inside its placement, or held
    // there by a press that has not been released. A host deciding whether a
    // surface should have the keyboard asks this rather than tracking events,
    // because the events a surface consumes never reach the host.
    [[nodiscard]] bool IsPointerOver(UiSurfaceId surface) const;

    // What this surface may receive at all. See UiSurfaceInputPolicy.
    void SetSurfaceInputPolicy(UiSurfaceId surface, UiSurfaceInputPolicy policy);
    [[nodiscard]] UiSurfaceInputPolicy GetSurfaceInputPolicy(UiSurfaceId surface) const;

    // Where the surface's recording goes. See UiSurfaceDestination.
    void SetSurfaceDestination(UiSurfaceId surface, UiSurfaceDestination destination);
    [[nodiscard]] UiSurfaceDestination GetSurfaceDestination(UiSurfaceId surface) const;

    // Sends the surface to the Texture destination, drawn into the target
    // texture `name` that materials sample as `target:NAME`. Its input policy
    // becomes Disabled. Another destination set later clears the name.
    void SetSurfaceTexture(UiSurfaceId surface, std::string_view name);
    [[nodiscard]] std::string_view GetSurfaceTexture(UiSurfaceId surface) const;

    // The platform window a surface lives on (0, the default, is the service's
    // own); it hears only that window's events and its frames name it
    // (docs/ui/architecture.md §13).
    void SetSurfaceWindow(UiSurfaceId surface, std::uint32_t platformWindowId);
    [[nodiscard]] std::uint32_t GetSurfaceWindow(UiSurfaceId surface) const;

    // Which of its window's UI render features draws the surface (0, the one
    // every window has). Layers order drawing only (docs/ui/architecture.md §13).
    void SetSurfaceLayer(UiSurfaceId surface, std::uint8_t layer);
    [[nodiscard]] std::uint8_t GetSurfaceLayer(UiSurfaceId surface) const;

    void SetSurfaceStackOrder(UiSurfaceId surface, UiStackOrder order);
    [[nodiscard]] UiStackOrder GetSurfaceStackOrder(UiSurfaceId surface) const;

    // -- screens -------------------------------------------------------------

    // Opens a screen: the cooked package, what it presents, and what it can ask
    // for, all declared together because the document engine binds a model
    // before it parses the document that reads it.
    //
    // The screen takes its own lease on the package and on every resource the
    // package's table names, and drops them when it closes.
    //
    // Invalid handle if the package is missing, is not a cooked .sui, names a
    // resource that cannot be resolved, or declares a model the document engine
    // refuses. The failure is logged once with the authoring detail; callers
    // check the handle rather than an error code.
    [[nodiscard]] UiScreenHandle OpenScreen(UiSurfaceId surface, const UiScreenDesc& desc);

    // A package with nothing to present and nothing to ask for.
    [[nodiscard]] UiScreenHandle OpenScreen(UiSurfaceId surface, std::string_view packagePath);
    void CloseScreen(UiScreenHandle screen);
    [[nodiscard]] bool IsScreenOpen(UiScreenHandle screen) const;

    // -- frame ---------------------------------------------------------------

    // Applies pending presentation state and lays out. The engine calls this in
    // FramePhase::Update, immediately after dispatching host frame-update work,
    // so a semantic action drained this frame is visible in the same frame. That
    // ordering is the engine's to guarantee and not a matter of who registered
    // a system first.
    void Update();

    // How long the last Update took, in milliseconds.
    //
    // Measured here rather than by whoever calls it because of where the call
    // sits: the frame's profiling counters are reset at the top of the extract
    // phase, so a span timed during Update is wiped before the frame record is
    // taken. The engine reads this during extraction instead, which pairs the
    // layout cost with the draw frame it produced -- the two halves of the same
    // frame's UI work.
    [[nodiscard]] double LastUpdateMilliseconds() const;

    // -- input ---------------------------------------------------------------

    // Offers one platform event to the UI. True when a surface consumed it,
    // which the frame pump uses to stop it reaching consumers below.
    //
    // Raw events on purpose: pointer position, wheel, key editing, text and IME
    // are presentation concerns that need the fidelity the device reported, and
    // an action mapping would have thrown most of it away. What gameplay hears
    // is decided separately, by an InputContextLease the host takes.
    [[nodiscard]] bool ProcessPlatformEvent(const union SDL_Event& event);

    // Ends a press whose release will not come: nothing is clicked, and a
    // drag stops where it is.
    void EndPointerGesture(std::uint32_t platformWindowId);

    // Which devices the UI is consuming. Published, never compensated for: the
    // device snapshot still records everything that happened, and this is what
    // tells a reader of raw state which of it was not meant for them.
    [[nodiscard]] UiInputCapture Capture() const;

    // The same, for one window's surfaces: what a host with several windows
    // asks before handing that window's input to its own shortcuts.
    [[nodiscard]] UiInputCapture Capture(std::uint32_t platformWindowId) const;

    // Abstract navigation, from whatever the host mapped it to. A document
    // names no key and no gamepad button, so remapping, controller profiles and
    // accessibility settings keep working without knowing a document exists.
    void Navigate(UiSurfaceId surface, UiNavigation direction);

    // Records every live surface into an immutable draw frame, in
    // ExtractRender. No GPU work happens here; the frames stay valid until the
    // next call, which is what the render feature reads.
    void ExtractRender();

    // This frame's recorded UI, one entry per surface that drew anything.
    //
    // Handed to the render feature by reference, the same way the render
    // pipeline publishes its own extracted state: valid from ExtractRender
    // until the next one, and self-contained, so reading it never reaches back
    // into a document.
    [[nodiscard]] const std::vector<UiDrawFrame>& Frames() const;

    // This frame's recording of an Offscreen surface, for the host feature that
    // draws it into a target of its own. Null when the surface is not
    // Offscreen, drew nothing, or does not exist. Same lifetime as Frames():
    // valid from ExtractRender until the next.
    [[nodiscard]] const UiDrawFrame* OffscreenFrame(UiSurfaceId surface) const;

    // This frame's recordings of Texture-destined surfaces with a name, one per
    // live surface whether or not it drew anything. Same lifetime as Frames().
    [[nodiscard]] const std::vector<UiTextureFrame>& TextureFrames() const;

    // Generated textures this extraction minted and released, across every
    // surface, handed over once: whatever owns the GPU side takes them after
    // ExtractRender and applies them before any surface is drawn.
    [[nodiscard]] UiTextureChanges TakeTextureChanges();

    // -- presentation model --------------------------------------------------

    // Publishes a value. Returns whether it changed: an unchanged set costs a
    // comparison and marks nothing dirty, so a host may publish every frame
    // without re-evaluating every binding that reads the property.
    bool SetValue(UiScreenHandle screen, UiModelPropertyId property, UiValue value);
    [[nodiscard]] UiValue GetValue(UiScreenHandle screen, UiModelPropertyId property) const;

    // Publishes a list the document repeats over. Same compare-then-dirty rule
    // as a value: a list republished unchanged re-runs nothing.
    bool SetArray(UiScreenHandle screen, UiModelArrayId array,
                  std::span<const std::string> items);
    [[nodiscard]] std::size_t ArraySize(UiScreenHandle screen, UiModelArrayId array) const;
    [[nodiscard]] UiModelArrayId FindArray(UiScreenHandle screen, std::string_view path) const;

    // Publishes a list of labelled rows -- an inspector's fields, a property
    // sheet, a result set. Each row's value is bound read-write, so a control
    // inside a repeated row edits the presentation copy and the host reads it
    // back on an explicit action, exactly like an editable property.
    bool SetRows(UiScreenHandle screen, UiModelRowsId rows, std::span<const UiRow> items);
    [[nodiscard]] std::vector<UiRow> GetRows(UiScreenHandle screen, UiModelRowsId rows) const;
    [[nodiscard]] UiModelRowsId FindRows(UiScreenHandle screen, std::string_view path) const;

    // Resolve once and keep the id. Both are linear over a screen's declared
    // list, which is short and walked at setup, never per frame.
    [[nodiscard]] UiModelPropertyId FindProperty(UiScreenHandle screen,
                                                 std::string_view path) const;
    [[nodiscard]] UiActionId FindAction(UiScreenHandle screen, std::string_view name) const;

    // -- semantic actions ----------------------------------------------------

    // Takes everything documents have asked for since the last call.
    //
    // Drained by host controllers at the top of the frame's update, before the
    // engine updates the UI -- so an action, the state change it causes, and
    // the republished value all land in one frame rather than three.
    //
    // The returned actions are owned copies. Nothing in one refers to a
    // document, an element, or anything the application owns.
    [[nodiscard]] std::vector<UiAction> DrainActions();

    // One screen's, leaving every other screen's where they are.
    //
    // This is what a controller that owns a screen calls. The overload above
    // takes everything, which is right for a host that owns every screen there
    // is and wrong the moment a second controller exists: whichever ran first
    // would swallow the other's actions and the other would simply never hear
    // what its document asked for.
    [[nodiscard]] std::vector<UiAction> DrainActions(UiScreenHandle screen);

    // -- host images ---------------------------------------------------------

    // Registers `host:NAME` before a document naming it opens, at its natural
    // size for layout; the host publishes its pixels under the returned id each
    // frame through UiTextureResidency (docs/ui/architecture.md §9).
    UiHostImageId SetHostImage(std::string_view name, RenderExtent size);
    void RemoveHostImage(std::string_view name);

    // -- presentation policy -------------------------------------------------

    // A stylesheet the host supplies under a name packages already reference.
    //
    // This is how an application's theme reaches authored surfaces. A package
    // is cooked carrying its own copy of the sheet, which is what it uses in a
    // process that supplies nothing; setting this replaces those bytes for
    // every screen, and restyles the ones already open rather than rebuilding
    // them -- so a theme change keeps focus, caret and scroll where they were.
    //
    // Concrete stylesheet text, not a table of named values. Whoever owns a
    // theme already knows how to write one, and this layer does not become a
    // styling engine by acquiring opinions about colour names. It is also not a
    // model: theme data is the host's presentation policy, not anything a
    // document should be publishing through its presentation copy.
    //
    // Returns whether anything changed, so a host may hand its theme over on
    // every frame without restyling on every frame. Empty text puts packages
    // back on their own copies.
    bool SetHostStyleSheet(std::string_view name, std::string_view text);

    // -- inspection ----------------------------------------------------------

    // The measured box of an element after layout, before any transform; nullopt
    // when the screen is closed or no element has that id. Also how a test checks
    // layout without a window or a device.
    [[nodiscard]] std::optional<UiElementBox> MeasureElement(UiScreenHandle screen, std::string_view elementId,
                                                            UiBoxArea area = UiBoxArea::Content) const;

    // How far an element is scrolled, as laid out at the last update: what a
    // host showing a long list asks for what is in view. Nullopt when the
    // screen is closed or no element carries that id.
    [[nodiscard]] std::optional<UiScrollBox> MeasureScroll(UiScreenHandle screen, std::string_view elementId) const;

    // Scrolls the containers around an element as little as brings it into
    // view, as laid out at the last update. False when the screen is closed or
    // no element carries that id.
    bool ScrollIntoView(UiScreenHandle screen, std::string_view elementId);

    // The element under a point, in surface pixels; invalid when nothing is
    // there. A host presenting the surface somewhere other than the window
    // maps its pointer into surface pixels first (UiSurfacePlacement.h).
    //
    // Minting a reference is what makes these non-const: the runtime records
    // which element a ticket stands for, so it can say "gone" later instead
    // of handing back whatever took its place.
    [[nodiscard]] UiElementRef ElementAt(UiSurfaceId surface, Vec2d surfacePoint);

    // Everything about one element, or nullopt once it no longer exists.
    [[nodiscard]] std::optional<UiElementInfo> DescribeElement(UiElementRef ref);

    // The element's DOM children, in order. Empty for a leaf or a stale ref.
    [[nodiscard]] std::vector<UiElementRef> ElementChildren(UiElementRef ref);

    // The whole document, preorder, root first. A snapshot: it is what the
    // tree was when asked, and every entry carries a ref that keeps answering
    // for as long as its element lives.
    [[nodiscard]] std::vector<UiElementInfo> ElementTree(UiScreenHandle screen);

    // One computed style property as the document engine would print it --
    // "display", "font-size", "pointer-events" -- or nullopt for a name it
    // does not know or a ref that no longer resolves.
    [[nodiscard]] std::optional<std::string> ComputedProperty(UiElementRef ref,
                                                              std::string_view property) const;

    // -- diagnostics ---------------------------------------------------------

    // Everything the layer reported since the last call, oldest first: the
    // cooker's notes about a package that opened, this layer's refusals, and
    // the document engine's own log with the binding it named where it named
    // one. Each entry says where it came from and what happened, and carries
    // only the attribution the layer genuinely had (UiDiagnostic).
    //
    // Destructive, and meant for ONE consumer per service: a second drainer
    // sees only what the first left. A host with several parties interested
    // drains once and fans out. Bounded to 256; a sequence gap says the ring
    // overflowed. Everything here is also written to the ordinary log, so a
    // host that never drains loses nothing.
    [[nodiscard]] std::vector<UiDiagnostic> DrainDiagnostics();

private:
    // The document engine, and the only thing that knows what implements it.
    std::unique_ptr<UiRuntime> Runtime;
    double LastUpdateMs = 0.0;
};
