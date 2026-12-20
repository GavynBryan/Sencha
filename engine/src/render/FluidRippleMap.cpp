#include <render/FluidRippleMap.h>

#include <render/extract/Camera.h>
#include <world/WorldGravity.h>

#include <cmath>

namespace
{
// The camera looks down its view space's -z.
Vec3d ForwardOf(const CameraRenderData& eye)
{
    return Vec3d(-eye.View.Data[2][0], -eye.View.Data[2][1], -eye.View.Data[2][2]);
}

// The map's corner along `axis`, on a whole texel: a map that slid by less would make its rings shimmer.
float CornerAlong(const Vec3d& axis, const Vec3d& middle)
{
    constexpr float texel = FluidRippleMap::kMetres / static_cast<float>(FluidRippleMap::kTexels);
    return std::floor((axis.Dot(middle) - 0.5f * FluidRippleMap::kMetres) / texel) * texel;
}

Vec4 PlaceAlong(const Vec3d& axis, float corner)
{
    const Vec3d scaled = axis / FluidRippleMap::kMetres;
    return Vec4(scaled.X, scaled.Y, scaled.Z, -corner / FluidRippleMap::kMetres);
}

bool IsOnMap(const MappedFluidRipple& ring)
{
    const auto reaches = [reach = ring.Shape.Reach()](float centre) {
        return centre > -reach && centre < FluidRippleMap::kMetres + reach;
    };
    return reaches(ring.CentreU) && reaches(ring.CentreV);
}
} // namespace

void FluidRippleMap::Clear()
{
    Rings.clear();
    TextureIndex = UINT32_MAX;
}

void FluidRippleMap::LayOut(std::span<const FluidRipple> ripples, const CameraRenderData& eye,
                            const Gravity& gravity)
{
    Clear();
    const Vec3d up = gravity.Up;
    const Vec3d forward = ForwardOf(eye);
    const Vec3d middle = eye.Position + (forward - up * forward.Dot(up)) * kAheadMetres;
    const Vec3d side = std::abs(up.X) < 0.9f ? Vec3d::Right() : Vec3d::Up();
    const Vec3d alongU = (side - up * side.Dot(up)).Normalized();
    const Vec3d alongV = alongU.Cross(up);
    const float cornerU = CornerAlong(alongU, middle);
    const float cornerV = CornerAlong(alongV, middle);
    U = PlaceAlong(alongU, cornerU);
    V = PlaceAlong(alongV, cornerV);

    for (const FluidRipple& ripple : ripples)
    {
        const MappedFluidRipple ring{ .CentreU = alongU.Dot(ripple.Centre) - cornerU,
                                      .CentreV = alongV.Dot(ripple.Centre) - cornerV,
                                      .Shape = ShapeAt(ripple, eye.TimeSeconds, gravity.Strength) };
        if (ring.Shape.Slope > 0.0f && IsOnMap(ring))
            Rings.push_back(ring);
    }
}
