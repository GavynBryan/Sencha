#pragma once

#include "input/GestureRecognizer.h"
#include "input/InputEvent.h"
#include "map/BoxMapHit.h"
#include "map/MapView.h"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

// What a finished gesture asks its owner to do, as one step to undo. Nothing on the map
// has changed: whoever owns what the boxes stand for does it, or does not.
struct MapSelect
{
    std::vector<std::string> Boxes;
    std::vector<std::string> Arrows;
    // Turns each on or off and leaves the rest.
    bool Toggles = false;
};
// The keys selected after it, boxes and arrows alike, where `selected` were.
[[nodiscard]] std::vector<std::string> SelectedAfter(const MapSelect& select, std::vector<std::string> selected);

struct MapOpen
{
    // Of a box, or of an arrow.
    std::string Key;
    bool IsArrow = false;

    friend bool operator==(const MapOpen&, const MapOpen&) = default;
};
struct MapMove
{
    struct Place
    {
        std::string Box;
        Vec2d At{};
    };
    std::vector<Place> Places;
};
struct MapConnect
{
    std::string From;
    std::optional<std::string> Outlet;
    // None when it was let go on the ground, at `At`.
    std::optional<std::string> To;
    Vec2d At{};
};
struct MapReconnect
{
    std::string Arrow;
    // None when it was let go on the ground.
    std::optional<std::string> To;
};
using MapAsk = std::variant<std::monostate, MapSelect, MapOpen, MapMove, MapConnect, MapReconnect>;

// A press on a map, through to its release or to whatever cuts it short.
// docs/editor/boxes-and-arrows.md says which button does what.
class BoxMapPointer
{
public:
    // A map as it was last shown.
    struct Shown
    {
        const BoxMap& Map;
        const LaidOutBoxMap& Laid;
        MapView& View;
        MapZoomLimits Zoom;
        // Window pixels.
        float Reach = 0.0f;
        bool HasText = true;
    };
    struct Took
    {
        InputConsumed Consumed = InputConsumed::No;
        MapAsk Asked = {};
    };
    // An arrow being drawn, or one whose end is held.
    struct LooseArrow
    {
        Vec2d From{};
        Vec2d To{};
        // The one it stands in for.
        std::optional<std::string> Holds = {};
    };

    [[nodiscard]] Took Take(const InputEvent& event, const Shown& shown);
    void Cancel();
    // The pointer is over something else.
    void Leave() { LastSeen.reset(); }

    [[nodiscard]] bool IsHeld() const { return Is != Phase::Resting; }
    // The map it shows is then not the one it was given.
    [[nodiscard]] bool IsMovingBoxes() const { return Is == Phase::Moving; }
    // Puts the boxes being dragged where they would land.
    void ShowDrag(BoxMap& map) const;
    [[nodiscard]] std::optional<LooseArrow> Loose() const;
    [[nodiscard]] std::optional<Rect2d> Marquee() const;
    // Where the pointer is, in window pixels.
    [[nodiscard]] std::optional<Vec2d> Over() const { return LastSeen; }

private:
    enum class Phase : std::uint8_t
    {
        Resting,
        Pressed,
        Panning,
        Marking,
        Moving,
        Connecting,
        Reconnecting,
    };

    // What was pressed, by key: the map may be another before it is let go.
    struct Grip
    {
        MapPart Part = MapPart::Ground;
        std::string Key;
        std::optional<std::string> Outlet;
        // Where an arrow drawn from it begins.
        Vec2d Start{};
        // Ctrl or Shift was down.
        bool Toggles = false;

        [[nodiscard]] bool IsArrow() const { return Part == MapPart::Arrow || Part == MapPart::ArrowEnd; }
        [[nodiscard]] MapOpen Opens() const { return { .Key = Key, .IsArrow = IsArrow() }; }
    };

    void Press(const PointerDownEvent& down, const Shown& shown);
    void Move(const PointerMoveEvent& move, const Shown& shown);
    void Rest();
    void BeginDrag(const Shown& shown);
    [[nodiscard]] MapAsk Release(const PointerUpEvent& up, const Shown& shown);
    [[nodiscard]] MapAsk FinishDrag(Phase finished, const Shown& shown) const;
    [[nodiscard]] MapAsk Click(GestureRecognizer::Result click) const;
    [[nodiscard]] bool IsWhereItWasTaken(const Shown& shown) const;
    [[nodiscard]] MapAsk Reconnected(const Shown& shown) const;
    [[nodiscard]] MapAsk Marked(const Shown& shown) const;

    Phase Is = Phase::Resting;
    MouseButton Button = MouseButton::Left;
    GestureRecognizer Recognizer;
    Grip Held;
    // What the last click would open if another followed it.
    std::optional<MapOpen> Clicked;
    std::optional<Vec2d> LastSeen;
    // Map units.
    Vec2d From{};
    Vec2d At{};
    std::vector<MapMove::Place> Starts;
};
