#include <render/FluidRippleMap.h>

#include <math/geometry/3d/OrthonormalBasis.h>
#include <render/extract/Camera.h>
#include <world/WorldGravity.h>

#include <cmath>

namespace
{
constexpr float kTexelsPerMetre = 1.0f / FluidRippleMap::kTexelMetres;

// The camera looks down its view space's -z.
Vec3d ForwardOf(const CameraRenderData& eye)
{
    return Vec3d(-eye.View.Data[2][0], -eye.View.Data[2][1], -eye.View.Data[2][2]);
}

int CornerAlong(const Vec3d& axis, const Vec3d& middle)
{
    const float half = 0.5f * static_cast<float>(FluidRippleMap::kTexels);
    return static_cast<int>(std::floor(axis.Dot(middle) * kTexelsPerMetre - half));
}

Vec4 PlaceAlong(const Vec3d& axis, int corner)
{
    const Vec3d scaled = axis / FluidRippleMap::kMetres;
    return Vec4(scaled.X, scaled.Y, scaled.Z,
                -static_cast<float>(corner) / static_cast<float>(FluidRippleMap::kTexels));
}
} // namespace

Vec2d FluidRipplePlace::TexelOf(const Vec3d& point) const
{
    return Vec2d(AlongU.Dot(point) * kTexelsPerMetre - static_cast<float>(Corner.X),
                 AlongV.Dot(point) * kTexelsPerMetre - static_cast<float>(Corner.Y));
}

FluidRipplePlace FluidRipplePlaceAround(const CameraRenderData& eye, const Gravity& gravity)
{
    const Vec3d up = gravity.Up;
    const Vec3d forward = ForwardOf(eye);
    const Vec3d middle = eye.Position + (forward - up * forward.Dot(up)) * FluidRippleMap::kAheadMetres;
    const auto [alongU, alongV] = OrthonormalBasisOf(up);
    return { .AlongU = alongU,
             .AlongV = alongV,
             .Corner = Vec2i(CornerAlong(alongU, middle), CornerAlong(alongV, middle)) };
}

void FluidRippleMap::Clear()
{
    Impulses.clear();
    Surfaces.clear();
    IsSeen = false;
    TextureIndex = UINT32_MAX;
}

void FluidRippleMap::ShowAt(const FluidRipplePlace& place)
{
    U = PlaceAlong(place.AlongU, place.Corner.X);
    V = PlaceAlong(place.AlongV, place.Corner.Y);
}
