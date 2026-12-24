#pragma once

#include <math/geometry/3d/Aabb3d.h>

#include <memory>

class EditorDocument;
class LoggingProvider;
class SolidViewWithoutGpu;
struct PendingPlacement;
struct RuntimeAssets;

// What a solid view shows of a level's decals. Apart from the tests, because the renderer and the editor each have a
// ViewportProjection, and no file can include both.
class ShownDecals
{
public:
    ShownDecals(RuntimeAssets& assets, LoggingProvider& logging);
    ~ShownDecals();

    // The box about every picture drawn on a brush; empty when none is.
    [[nodiscard]] Aabb3d Bounds(const EditorDocument& document, const PendingPlacement* pending);

private:
    std::unique_ptr<SolidViewWithoutGpu> Solid;
};
