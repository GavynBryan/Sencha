#pragma once

#include "map/BoxMapPointer.h"
#include "map/MapDrawing.h"

#include <optional>

struct BoxMapDrawingRequest
{
    const BoxMap& Map;
    const LaidOutBoxMap& Laid;
    const MapView& View;
    Rect2d Ground;
    // The window's own.
    float PixelScale = 1.0f;
    bool HasText = true;
    std::optional<BoxMapPointer::LooseArrow> Loose = {};
    std::optional<Rect2d> Marquee = {};
    // The box under the pointer.
    std::optional<std::size_t> Hot = {};
};

[[nodiscard]] MapDrawing DrawBoxMap(const BoxMapDrawingRequest& request);
