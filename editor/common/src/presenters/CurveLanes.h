#pragma once

#include "curves/KeyedCurve.h"
#include "ui/UiScreenSlot.h"

#include <ui/UiSurface.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

class UiService;

// One curve as CurveLanes draws it: a scalar lane's values from its start to its end, or the colours of as many
// equal stretches of it, and its keys in window pixels.
struct CurveLaneView
{
    std::string Caption;
    CurveFrame Frame;
    std::vector<float> Values = {};
    std::vector<Vec3d> Colors = {};
    std::vector<Vec2d> Keys = {};
    std::optional<std::size_t> Selected = {};
};

// Curves over a unit span stacked on a content surface, each with its keys.
// Display only: the workspace takes the pointer and edits through KeyedCurve.
class CurveLanes
{
public:
    explicit CurveLanes(UiService& ui);

    void MoveTo(UiSurfaceId content) { Screen.MoveTo(content); }
    void Show(std::span<const CurveLaneView> lanes);
    void Hide();

    [[nodiscard]] bool IsShowing() const { return Showing; }

private:
    UiService& Ui;
    UiScreenSlot Screen;
    bool Showing = false;
};
