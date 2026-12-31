#include <projectile/ProjectileMuzzle.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attach/Attachment.h>
#include <ecs/World.h>
#include <particles/ParticleSystem.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>
#include <optional>
#include <utility>

namespace
{
// None when the instigator has no such socket, or is drawn too far off for the shot to be seen to leave it,
// as when it has gone through a link since.
std::optional<Vec3d> OffsetToMuzzle(World& world, const Projectile& authored, EntityId instigator,
                                    const Transform3f& drawn, double alpha)
{
    const std::optional<Transform3f> muzzle =
        PresentedSocketPose(world, instigator, authored.MuzzleSocket.View(), alpha);
    if (!muzzle)
        return std::nullopt;
    const Vec3d offset = drawn.Rotation.Inverse().RotateVector(muzzle->Position - drawn.Position);
    return offset.Magnitude() <= authored.JoinsPathWithin ? std::optional(offset) : std::nullopt;
}

// The offset stands in the projectile's own frame, which a front's growth scales.
Transform3f OffsetUnder(const Transform3f& drawn, const Vec3d& metres)
{
    return Transform3f(Vec3d(metres.X / drawn.Scale.X, metres.Y / drawn.Scale.Y, metres.Z / drawn.Scale.Z),
                       Quatf::Identity(), Vec3d::One());
}
} // namespace

float MuzzleOffsetLeft(float metresDrawn, float joinsWithin)
{
    if (joinsWithin <= 0.0f)
        return 0.0f;
    return 1.0f - std::clamp(metresDrawn / joinsWithin, 0.0f, 1.0f);
}

void ProjectileMuzzleSystem::Order(SystemOrder& order)
{
    order.BeforeIfPresent<ParticleSystem>();
}

void ProjectileMuzzleSystem::PresentationUpdate(PresentationUpdateContext& ctx)
{
    Place(ctx.Entities, ctx.Partitions, ctx.Presentation.Alpha);
}

void ProjectileMuzzleSystem::Place(World& world, const StoragePartitionSet& visible, double alpha)
{
    if (!world.IsRegistered<ProjectileFlight>() || !world.IsRegistered<Projectile>()
        || !world.IsRegistered<WorldTransformHistory>() || !world.IsRegistered<ProjectileMuzzle>())
        return;
    Drawn.clear();
    Flights.In(world).ForEachChunkIn(visible, [&](auto& view) {
        const auto flights = view.template Read<ProjectileFlight>();
        const auto authored = view.template Read<Projectile>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (flights[row].Shown && !authored[row].MuzzleSocket.Empty())
                Drawn.push_back(view.Entity(row));
    });
    for (const EntityId projectile : Drawn)
        PlaceOne(world, projectile, alpha);
}

void ProjectileMuzzleSystem::PlaceOne(World& world, EntityId projectile, double alpha)
{
    const World& reader = world;
    const Projectile& authored = *reader.TryGet<Projectile>(projectile);
    const float joinsWithin = authored.JoinsPathWithin;
    const ProjectileMuzzle* const known = reader.TryGet<ProjectileMuzzle>(projectile);
    if (known != nullptr && known->MetresDrawn >= joinsWithin)
        return;
    const PresentationSample sample = PresentationSampleOf(world, projectile, alpha);
    const Transform3f& drawn = sample.Pose;
    if (known == nullptr)
    {
        const EntityId instigator = reader.TryGet<ProjectileFlight>(projectile)->Instigator;
        const std::optional<Vec3d> offset = OffsetToMuzzle(world, authored, instigator, drawn, alpha);
        world.AddComponent<ProjectileMuzzle>(projectile, { .Offset = offset.value_or(Vec3d::Zero()),
                                                           .LastDrawnAt = drawn.Position,
                                                           .LastDrawnSerial = sample.Serial,
                                                           .MetresDrawn = offset ? 0.0f : joinsWithin });
        if (offset)
            SetPresentationOffset(world, projectile, OffsetUnder(drawn, *offset));
        return;
    }
    ProjectileMuzzle* const muzzle = world.TryGet<ProjectileMuzzle>(projectile);
    if (sample.Serial == muzzle->LastDrawnSerial)
        muzzle->MetresDrawn += (drawn.Position - muzzle->LastDrawnAt).Magnitude();
    muzzle->LastDrawnAt = drawn.Position;
    muzzle->LastDrawnSerial = sample.Serial;
    const Vec3d left = muzzle->Offset * MuzzleOffsetLeft(muzzle->MetresDrawn, joinsWithin);
    SetPresentationOffset(world, projectile, OffsetUnder(drawn, left));
}
