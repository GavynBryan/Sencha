#pragma once

#include "map/MapDrawing.h"
#include "ui/UiScreenSlot.h"

class UiService;

// A drawn map over the workspace's content. Display only: its owner hit-tests what it
// laid out, and no screen is open while there is no map.
class MapSurface
{
public:
    explicit MapSurface(UiService& ui);

    void MoveTo(UiSurfaceId content) { Screen.MoveTo(content); }
    // Null closes it.
    void Present(const MapDrawing* drawing);

private:
    UiService& Ui;
    UiScreenSlot Screen;
};
