#pragma once

#include <math/Quat.h>
#include <math/Smoothing.h>
#include <math/Vec.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/Transform3d.h>
#include <math/geometry/3d/UnitOr.h>

#include <cmath>
#include <cstdint>
#include <numbers>

// How a placement stands on the surface it lands on.
enum class PlacementStance : std::uint8_t
{
    Upright,
    OutFromSurface, // along the surface's normal
};

// Which way the thing placed faces the surface it lands on.
enum class PlacementPose : std::uint8_t
{
    Standing,       // its up along the surface's, its forward along the facing
    LyingOnSurface, // its back against the surface, its up along the facing
};

// Where a placement lands and the frame it turns in. Up and Facing (its
// direction at yaw zero) are unit and perpendicular; a yaw turns it about Up,
// from Facing toward Side.
struct PlacementSite
{
    Vec3d Point = {};
    Vec3d Up = Vec3d::Up();
    Vec3d Facing = Vec3d::Forward();

    [[nodiscard]] Vec3d Side() const { return Up.Cross(Facing); }
    [[nodiscard]] Vec3d FacingAt(float yaw) const { return Quatf::FromAxisAngle(Up, yaw).RotateVector(Facing); }
    bool operator==(const PlacementSite&) const = default;
};

// A site standing on the plane through `point` with `normal`, facing `toward` laid onto it.
// Where `toward` runs along the normal it faces a direction the normal alone picks.
[[nodiscard]] inline PlacementSite SiteOnPlane(Vec3d point, Vec3d normal, Vec3d toward)
{
    const Vec3d up = normal.Normalized();
    return { .Point = point,
             .Up = up,
             .Facing = UnitOr(ProjectOntoPlane(toward, up), OrthonormalBasisOf(up).first) };
}

// A site standing out from a surface. Yaw zero faces world forward along a floor or a ceiling, up a wall, and
// a blend of the two on a steep slope. docs/editor/placement.md says where the blend cannot be smooth.
[[nodiscard]] inline PlacementSite SiteOnSurface(Vec3d point, Vec3d normal)
{
    constexpr float kFloorCosine = 0.70710678f; // a slope of 45 degrees
    constexpr float kWallCosine = 0.5f;         // a slope of 60 degrees
    const float slopeCosine = std::abs(normal.Normalized().Y);
    const float wallBlend = SmoothStep((kFloorCosine - slopeCosine) / (kFloorCosine - kWallCosine));
    return SiteOnPlane(point, normal, Vec3d::Lerp(Vec3d::Forward(), Vec3d::Up(), wallBlend));
}

[[nodiscard]] inline PlacementSite UprightSite(Vec3d point)
{
    return { .Point = point, .Up = Vec3d::Up(), .Facing = Vec3d::Forward() };
}

// Into [0, 2pi), so a yaw reads the same however it was reached.
[[nodiscard]] inline float NormalizedYaw(float radians)
{
    constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
    float yaw = std::fmod(radians, kTurn);
    if (yaw < 0.0f)
        yaw += kTurn;
    return yaw >= kTurn ? 0.0f : yaw;
}

// The transform a placement is written with: its root at the site, unscaled, posed about Facing turned by `yaw`.
[[nodiscard]] inline Transform3f PlacementTransform(const PlacementSite& site, float yaw,
                                                    PlacementPose pose = PlacementPose::Standing)
{
    const Vec3d right = site.Facing.Cross(site.Up);
    const Quatf frame = pose == PlacementPose::Standing ? Quatf::FromBasis(right, site.Up, -site.Facing)
                                                        : Quatf::FromBasis(right, site.Facing, site.Up);
    Transform3f placement = Transform3f::Identity();
    placement.Position = site.Point;
    placement.Rotation = Quatf::FromAxisAngle(site.Up, yaw) * frame;
    return placement;
}
