#pragma once

#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>
#include <math/geometry/3d/Ray3d.h>

#include <optional>

struct CameraRenderData;

struct ProjectedPoint
{
    Vec2d Pixel = {};
    // Clip w: metres in front of the eye in a perspective view, constant in an orthographic one.
    float Depth = 0.0f;
};

// World points to pixels and back, for one camera seen through one rectangle of the window.
class PixelProjection
{
public:
    PixelProjection(const CameraRenderData& camera, const Rect2d& region);

    [[nodiscard]] Ray3d RayThroughPixel(Vec2d pixel) const;
    // Empty for a point behind the eye.
    [[nodiscard]] std::optional<ProjectedPoint> WorldToPixel(const Vec3d& world) const;
    // How long, at `at`, a line across the screen has to be to cover `pixels`.
    [[nodiscard]] float WorldSizeForPixels(const Vec3d& at, float pixels) const;

    [[nodiscard]] const Rect2d& Region() const { return PixelRegion; }
    // The screen's own directions in the world; Forward is into it.
    [[nodiscard]] const Vec3d& Right() const { return ScreenRight; }
    [[nodiscard]] const Vec3d& Up() const { return ScreenUp; }
    [[nodiscard]] const Vec3d& Forward() const { return ScreenForward; }

private:
    Rect2d PixelRegion;
    Mat4 ViewProjection;
    Mat4 InverseViewProjection;
    Vec3d ScreenRight;
    Vec3d ScreenUp;
    Vec3d ScreenForward;
};
