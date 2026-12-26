#include <controller/Aim.h>

#include <controller/AimOrigin.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <math/Quat.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>

Aim AimOf(const World& world, EntityId entity)
{
    Aim aim;
    if (!world.IsAlive(entity))
        return aim;
    const WorldTransform* placed = world.IsRegistered<WorldTransform>() ? world.TryGet<WorldTransform>(entity) : nullptr;
    const LocalTransform* local = world.IsRegistered<LocalTransform>() ? world.TryGet<LocalTransform>(entity) : nullptr;
    const Transform3f* transform = placed != nullptr ? &placed->Value : local != nullptr ? &local->Value : nullptr;
    if (transform == nullptr)
        return aim;

    const LookOrientation* look = world.IsRegistered<LookOrientation>() ? world.TryGet<LookOrientation>(entity) : nullptr;
    Quatf facing = transform->Rotation;
    Quatf looking = transform->Rotation;
    if (look != nullptr)
    {
        const GravityFrame frame = GravityFrameOf(world, entity);
        facing = FrameToWorld(frame, Quatf::FromPitchYawRoll(0.0f, look->Yaw, 0.0f));
        looking = FrameToWorld(frame, Quatf::FromPitchYawRoll(look->Pitch, look->Yaw, 0.0f));
    }
    const AimOrigin* origin = world.IsRegistered<AimOrigin>() ? world.TryGet<AimOrigin>(entity) : nullptr;
    aim.Origin = transform->Position + (origin != nullptr ? facing.RotateVector(origin->Offset) : Vec3d::Zero());
    aim.Direction = looking.RotateVector(Vec3d::Forward());
    return aim;
}

Vec3d AimPointOf(const World& world, EntityId entity, const Vec3d& offset)
{
    const Aim aim = AimOf(world, entity);
    const Vec3d level = aim.Direction.Cross(UpOf(world, entity));
    if (offset == Vec3d::Zero() || level.SqrMagnitude() < 1.0e-6f)
        return aim.Origin;
    const Vec3d right = level.Normalized();
    return aim.Origin + right * offset.X + right.Cross(aim.Direction) * offset.Y + aim.Direction * offset.Z;
}

LookOrientation LookOf(const World& world, EntityId entity)
{
    if (const LookOrientation* look = world.TryGetIfRegistered<LookOrientation>(entity))
        return *look;
    const LocalTransform* body = world.TryGetIfRegistered<LocalTransform>(entity);
    return LookOrientation{
        .Yaw = body != nullptr ? StandingYaw(GravityFrameOf(world, entity), body->Value.Rotation) : 0.0f };
}

void FaceYaw(World& world, EntityId entity, float yaw)
{
    if (LookOrientation* look = world.IsRegistered<LookOrientation>() ? world.TryGet<LookOrientation>(entity) : nullptr)
    {
        ApplyLook(*look, yaw, look->Pitch);
        yaw = look->Yaw;
    }
    if (LocalTransform* body = world.IsRegistered<LocalTransform>() ? world.TryGet<LocalTransform>(entity) : nullptr)
        body->Value.Rotation = StandingRotation(GravityFrameOf(world, entity), yaw);
}
