#pragma once

#include "map/BoxMapPointer.h"
#include "map/MapDrawing.h"

#include <cstdint>
#include <string_view>

// The part of the window a map lies on, and how much of it nothing else lies over.
struct MapGround
{
    Rect2d All;
    Rect2d Clear;
    bool operator==(const MapGround&) const = default;
};

// A box map on a part of the window: where it is seen from, what is under the pointer, and
// what the gesture in hand would do. Its owner shows it the map again after every change.
class BoxMapCanvas
{
public:
    // The first map with any room is framed whole where the ground is clear, and again when that
    // changes, until the view is moved. `pixelScale` is the window's own.
    void Show(BoxMap map, const MapGround& ground, float pixelScale);
    void FrameAll();
    // Moves the view, and no further than it has to be, so that the box or the arrow's label is in the clear.
    void BringIntoView(std::string_view key);
    // Of the owner's own accord: another document, or the canvas hidden.
    void Cancel();
    // A press on it is not over yet, so what follows is its to hear wherever the pointer goes.
    [[nodiscard]] bool IsHeld() const { return Pointer.IsHeld(); }

    [[nodiscard]] BoxMapPointer::Took OnInput(const InputEvent& event);
    [[nodiscard]] MapDrawing Draw() const;

private:
    enum class Framing : std::uint8_t
    {
        NotYet,
        // And not moved since.
        Whole,
        AsMoved,
    };

    [[nodiscard]] MapZoomLimits Zoom() const;
    // What is written is large enough to read, so it is drawn and can be pointed at.
    [[nodiscard]] bool HasText() const { return View.Scale >= MapBoxMetrics::kLeastTextScale * PixelScale; }
    [[nodiscard]] bool IsOnGround(const InputEvent& event) const;
    // As it was given, with whatever is being dragged where it is held.
    void LayOut();

    BoxMap Given;
    BoxMap Map;
    LaidOutBoxMap Laid;
    MapGround Ground;
    float PixelScale = 1.0f;
    MapView View;
    Framing Framed = Framing::NotYet;
    BoxMapPointer Pointer;
};
