#include <controller/Aim.h>

#include <controller/AimOrigin.h>
#include <controller/LookOrientation.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <math/Quat.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformComponents.h>

#include <cmath>
#include <optional>

namespace
{
std::optional<Vec3d> LevelRightOf(const Vec3d& direction, const Vec3d& up)
{
    const Vec3d level = direction.Cross(up);
    return level.SqrMagnitude() < 1.0e-6f ? std::nullopt : std::optional(level.Normalized());
}
} // namespace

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
    const std::optional<Vec3d> right = LevelRightOf(aim.Direction, UpOf(world, entity));
    if (offset == Vec3d::Zero() || !right)
        return aim.Origin;
    return aim.Origin + *right * offset.X + right->Cross(aim.Direction) * offset.Y + aim.Direction * offset.Z;
}

Vec3d TurnedRightAndUp(const World& world, EntityId entity, const Vec3d& direction, float rightDegrees, float upDegrees)
{
    const Vec3d ahead = direction.Normalized();
    const std::optional<Vec3d> right = LevelRightOf(ahead, UpOf(world, entity));
    if (!right)
        return direction;
    const float aside = ToRadians(rightDegrees);
    const float rise = ToRadians(upDegrees);
    const Vec3d turned = ahead * std::cos(aside) + *right * std::sin(aside);
    return turned * std::cos(rise) + right->Cross(ahead) * std::sin(rise);
}

LookOrientation LookOf(const World& world, EntityId entity)
{
    if (const LookOrientation* look = world.TryGetIfRegistered<LookOrientation>(entity))
        return *look;
    const LocalTransform* body = world.TryGetIfRegistered<LocalTransform>(entity);
    return LookOrientation{
        .Yaw = body != nullptr ? StandingYaw(GravityFrameOf(world, entity), body->Value.Rotation) : 0.0f };
}

RelocationOutcome FaceYaw(World& world, EntityId entity, float yaw)
{
    if (!world.IsAlive(entity))
        return RelocationOutcome::Gone;
    const GravityFrame frame = GravityFrameOf(world, entity);
    const Quatf facing = StandingRotation(frame, yaw);
    const auto turnFrom = [&](float from) { return facing * StandingRotation(frame, from).Conjugate(); };
    const Transform3f body = ComposeWorldTransform(world, entity);
    return RelocateEntity(world, entity,
                          { .Mapping = MappingTurnedBy(Transform3f::Identity(), body.Position,
                                                       turnFrom(StandingYaw(frame, body.Rotation))),
                            .AimRotation = turnFrom(LookOf(world, entity).Yaw) })
        .Outcome;
}
