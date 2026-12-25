#pragma once

#include "map/BoxMapPointer.h"
#include "map/MapDrawing.h"

#include <string_view>

// A box map on a part of the window: where it is seen from, what is under the pointer, and
// what the gesture in hand would do. Its owner shows it the map again after every change.
class BoxMapCanvas
{
public:
    // The first map shown on a ground with any room is framed whole. `pixelScale` is the window's own.
    void Show(BoxMap map, const Rect2d& ground, float pixelScale);
    void FrameAll();
    // Moves the view, and no further than it has to be, so that the box or the arrow's label is seen.
    void BringIntoView(std::string_view key);
    // Of the owner's own accord: another document, or the canvas hidden.
    void Cancel();
    // A press on it is not over yet, so what follows is its to hear wherever the pointer goes.
    [[nodiscard]] bool IsHeld() const { return Pointer.IsHeld(); }

    [[nodiscard]] BoxMapPointer::Took OnInput(const InputEvent& event);
    [[nodiscard]] MapDrawing Draw() const;

private:
    [[nodiscard]] MapZoomLimits Zoom() const;
    [[nodiscard]] bool IsOnGround(const InputEvent& event) const;
    // As it was given, with whatever is being dragged where it is held.
    void LayOut();

    BoxMap Given;
    BoxMap Map;
    LaidOutBoxMap Laid;
    Rect2d Ground;
    float PixelScale = 1.0f;
    MapView View;
    bool WasFramed = false;
    BoxMapPointer Pointer;
};
