#include <camera/FluidClearance.h>

#include <camera/CameraClearance.h>
#include <components/CameraComponent.h>
#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsQueries.h>
#include <world/WorldGravity.h>

#include <cmath>
#include <optional>

namespace
{
// Covers a view rolled or widened for a moment.
constexpr float kMarginMeters = 0.02f;

// The surface of the fluid `eye` is in, or of one within `reach` below it.
std::optional<Plane> SurfaceNear(const World& world, const PhysicsQueries& queries, const Vec3d& eye, float reach)
{
    std::optional<FluidSample> fluid = QueryFluidAt(world, queries, eye);
    if (!fluid)
        fluid = QueryFluidAt(world, queries, eye - GravityOf(world).Up * reach);
    return fluid ? std::optional(fluid->Surface) : std::nullopt;
}

bool WasAbove(const CameraClearance& held, const Plane& surface, float height)
{
    return held.Distance > 0.0f ? held.Boundary.Normal.Dot(surface.Normal) > 0.0f : height > 0.0f;
}
} // namespace

float SurfaceClearanceOf(const CameraComponent& camera)
{
    const float halfHeight = camera.Projection == ProjectionKind::Perspective
        ? camera.NearPlane * std::tan(camera.FovYRadians * 0.5f)
        : camera.OrthographicHeight * 0.5f;
    return std::hypot(camera.NearPlane, halfHeight) + kMarginMeters;
}

bool IsShownAbove(float height, float clearance, bool wasAbove)
{
    return height > (wasAbove ? -clearance : clearance);
}

void KeepEyeClearOfFluid(World& world, const PhysicsQueries& queries, EntityId camera, const Vec3d& eye,
                         const Vec3d& subject)
{
    const CameraComponent* component = world.TryGetIfRegistered<CameraComponent>(camera);
    if (component == nullptr || !world.IsRegistered<CameraClearance>())
        return;
    const float distance = SurfaceClearanceOf(*component);
    const std::optional<Plane> surface = SurfaceNear(world, queries, eye, distance);
    CameraClearance* held = world.TryGet<CameraClearance>(camera);
    if (!surface)
    {
        if (held != nullptr)
            *held = {};
        return;
    }
    const float height = surface->SignedDistanceTo(eye);
    const bool wasAbove = WasAbove(held != nullptr ? *held : CameraClearance{}, *surface, height);
    const bool above = IsShownAbove(height, distance, wasAbove)
        || IsShownAbove(surface->SignedDistanceTo(subject), distance, wasAbove);
    const CameraClearance clearance{ .Boundary = above ? *surface : Plane(-surface->Normal, -surface->D),
                                     .Distance = distance };
    if (held != nullptr)
        *held = clearance;
    else
        world.AddComponent<CameraClearance>(camera, clearance);
}
