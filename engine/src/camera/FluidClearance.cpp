#include <camera/FluidClearance.h>

#include <camera/CameraClearance.h>
#include <components/CameraComponent.h>
#include <ecs/World.h>
#include <physics/FluidQuery.h>

#include <optional>

namespace
{
// Further than a shake, a bob and a tilt move an eye together, so none brings it to a surface not seen here.
constexpr float kReachMeters = 1.0f;
// How far past the surface a point goes to count as on the other side, so one resting there stays put.
constexpr float kSwitchMeters = 0.03f;

bool IsAbove(const Plane& surface, const Vec3d& point, bool wasAbove)
{
    return surface.SignedDistanceTo(point) > (wasAbove ? -kSwitchMeters : kSwitchMeters);
}

// A held boundary faces the side the eye is kept on.
bool HeldAbove(const CameraClearance& held, const Plane& surface)
{
    return held.Boundary.Normal.Dot(surface.Normal) > 0.0f;
}

CameraClearance ClearOf(const Plane& surface, const CameraClearance& before, const Vec3d& eye, const Vec3d& subject)
{
    const bool wasAbove = before.Held ? HeldAbove(before, surface) : surface.SignedDistanceTo(eye) > 0.0f;
    const bool above = IsAbove(surface, eye, wasAbove) || IsAbove(surface, subject, wasAbove);
    return { .Boundary = above ? surface : Plane(-surface.Normal, -surface.D), .Held = true };
}
} // namespace

void KeepEyeClearOfFluid(World& world, const PhysicsQueries& queries, EntityId camera, const Vec3d& eye,
                         const Vec3d& subject)
{
    if (!world.HasComponent<CameraComponent>(camera) || !world.IsRegistered<CameraClearance>())
        return;
    const std::optional<Plane> surface = FluidSurfaceNear(world, queries, eye, kReachMeters);
    if (CameraClearance* clearance = world.TryGet<CameraClearance>(camera))
        *clearance = surface ? ClearOf(*surface, *clearance, eye, subject) : CameraClearance{};
    else if (surface)
        world.AddComponent<CameraClearance>(camera, ClearOf(*surface, {}, eye, subject));
}
