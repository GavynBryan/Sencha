#pragma once

#include "input/InputEvent.h"
#include "input/InputRouter.h"
#include "properties/PropertyEditSession.h"
#include "viewport/ViewportId.h"

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ComponentPropertySource;
struct IComponentSerializer;
struct RuntimeField;
struct EditorViewport;
class EditorWorkspace;

// How a property is changed on the object rather than in a sheet: a size in
// the world as a ring around it with a knob to drag; an angle about the
// object's forward axis as the edges of the cone it opens, with a knob on one
// edge; a limit either side of zero as a knob at the angle it turns to or at
// the distance it slides to; or a number with no place of its own by scrolling
// over it. Angles are in degrees, as the sheet shows them.
enum class PropertyHandleKind : std::uint8_t
{
    Radius,
    // Rim to axis: the cone is drawn in whichever plane through the axis faces
    // the view.
    Cone,
    // Rim to rim, upward: drawn in the plane of the object's forward and up.
    Spread,
    // A turn about the object's up, from its right.
    Turn,
    // Metres along the object's up.
    Slide,
    Scroll,
};

// Which component fields have a handle, by the schema's component and field
// names. A table rather than a branch per component: a new handle is a row.
// An angle's edges reach as far as the `Reach` field of the same component, or
// a fixed size on screen without one. A turn or a slide stays on its own `Side`
// of zero.
struct PropertyHandleRule
{
    std::string_view Component;
    std::string_view Field;
    PropertyHandleKind Kind;
    std::string_view Reach = {};
    float Side = 0.0f;
};

//=============================================================================
// PropertyHandles
// The selected object's handles: a radius ring, an angle knob, a scroll over the
// object. Each previews live and commits as one step when let go or the wheel
// rests; every interruption cancels an unfinished change.
//=============================================================================
class PropertyHandles
{
public:
    PropertyHandles(EditorWorkspace& workspace, ComponentPropertySource& components);

    // Per frame: the marks the handles show now, and a scroll that has rested
    // committed.
    void Publish();
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture);

private:
    enum class Phase : std::uint8_t
    {
        Resting,
        Dragging,
        Scrolling,
    };

    struct Handle
    {
        std::string Key;
        std::string Label;
        PropertyHandleKind Kind = PropertyHandleKind::Radius;
        float Value = 0.0f;
        // How far an angle's edges reach; zero is a fixed size on screen.
        float Reach = 0.0f;
        // Which edge of an angle carries the knob, so two angles of one object
        // keep their knobs apart; which side of zero a limit is.
        float Side = 1.0f;
    };

    // A rule found in the schema: the field it reads and the key it edits.
    struct ResolvedRule
    {
        const IComponentSerializer* Serializer = nullptr;
        const RuntimeField* Field = nullptr;
        const RuntimeField* Reach = nullptr;
        PropertyHandleKind Kind = PropertyHandleKind::Radius;
        float Side = 0.0f;
        std::string Key;
        std::string Label;
    };

    struct Frame
    {
        Vec3d Centre;
        Vec3d Forward;
        Vec3d Up;
        Vec3d Right;
    };

    [[nodiscard]] std::vector<Handle> Handles() const;
    [[nodiscard]] std::optional<Frame> ObjectFrame() const;
    [[nodiscard]] static std::optional<Vec3d> KnobOf(const Handle& handle, const Frame& frame,
                                                     const EditorViewport& viewport);
    // The handle as lines, each passed to `stroke(from, to)`.
    template <typename Stroke>
    static void Draw(const Handle& handle, const Frame& frame, const EditorViewport& viewport, Vec3d knob,
                     Stroke&& stroke);
    // What dragging `handle`'s knob to `pointer` sets it to.
    [[nodiscard]] static std::optional<float> ValueAt(const Handle& handle, const Frame& frame,
                                                      const EditorViewport& viewport, Vec2d pointer);
    // The handle whose knob is under `pointer` in `viewport`, if any.
    [[nodiscard]] std::optional<Handle> KnobAt(Vec2d pointer, ViewportId viewport) const;
    [[nodiscard]] bool OverObject(Vec2d pointer, ViewportId viewport) const;
    void Scroll(float notches, bool fine);
    void Finish();
    void Cancel();
    // Back to resting, letting go of the pointer if a drag held it.
    void Rest();

    EditorWorkspace& Workspace;
    ComponentPropertySource& Components;
    std::vector<ResolvedRule> Rules;
    PropertyEditSession Session;
    Phase Now = Phase::Resting;
    EntityId Editing{};
    // The handle being changed, its value as previewed.
    Handle Active;
    int RestingFrames = 0;
    Vec2d Pointer = {};
    ViewportId PointerView = {};
    // The router's hold on the pointer while a knob is dragged.
    std::optional<PointerCapture> Captured;
    // Last: the workspace stops resolving this edit before anything it touches goes.
    std::shared_ptr<const void> Pending;
};
