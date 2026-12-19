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

CameraClearance ClearOf(const Plane& surface, const CameraClearance& before, float distance, const Vec3d& eye,
                        const Vec3d& subject)
{
    const float height = surface.SignedDistanceTo(eye);
    const bool wasAbove = before.Held ? before.Boundary.Normal.Dot(surface.Normal) > 0.0f : height > 0.0f;
    const bool above = IsShownAbove(height, distance, wasAbove)
        || IsShownAbove(surface.SignedDistanceTo(subject), distance, wasAbove);
    return { .Boundary = above ? surface : Plane(-surface.Normal, -surface.D), .Held = true };
}
} // namespace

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
    const float distance = NearPlaneClearance(*component, component->FovYRadians);
    const std::optional<Plane> surface = FluidSurfaceNear(world, queries, eye, kReachMeters);
    if (CameraClearance* clearance = world.TryGet<CameraClearance>(camera))
        *clearance = surface ? ClearOf(*surface, *clearance, distance, eye, subject) : CameraClearance{};
    else if (surface)
        world.AddComponent<CameraClearance>(camera, ClearOf(*surface, {}, distance, eye, subject));
}
