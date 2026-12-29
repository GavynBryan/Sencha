#include <projectile/ProjectileMuzzle.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attach/Attachment.h>
#include <ecs/World.h>
#include <particles/ParticleSystem.h>
#include <projectile/Projectile.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/PresentationPose.h>

#include <algorithm>
#include <utility>

namespace
{
// None when the instigator has no such socket, or is drawn too far off for the shot to be seen to leave it,
// as when it has gone through a link since.
Vec3d OffsetToMuzzle(World& world, const Projectile& authored, EntityId instigator, const Transform3f& drawn,
                     double alpha)
{
    const std::optional<Transform3f> muzzle =
        PresentedSocketPose(world, instigator, authored.MuzzleSocket.View(), alpha);
    if (!muzzle)
        return Vec3d::Zero();
    const Vec3d offset = drawn.Rotation.Inverse().RotateVector(muzzle->Position - drawn.Position);
    return offset.Magnitude() <= authored.JoinsPathWithin ? offset : Vec3d::Zero();
}
} // namespace

float MuzzleOffsetLeft(float metresDrawn, float joinsWithin)
{
    if (joinsWithin <= 0.0f)
        return 0.0f;
    const float left = 1.0f - std::clamp(metresDrawn / joinsWithin, 0.0f, 1.0f);
    return left * left;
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
    if (!world.IsRegistered<ProjectileFlight>() || !world.IsRegistered<ProjectileMuzzle>())
        return;
    if (!Flights)
        Flights.emplace(world);
    Drawn.clear();
    Flights->ForEachChunkIn(visible, [&](auto& view) {
        const auto flights = view.template Read<ProjectileFlight>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (flights[row].Shown)
                Drawn.push_back(view.Entity(row));
    });
    for (const EntityId projectile : Drawn)
        PlaceOne(world, projectile, alpha);
}

void ProjectileMuzzleSystem::PlaceOne(World& world, EntityId projectile, double alpha)
{
    const Projectile* authored = std::as_const(world).TryGet<Projectile>(projectile);
    if (authored == nullptr || authored->MuzzleSocket.Empty())
        return;
    const float joinsWithin = authored->JoinsPathWithin;
    const Transform3f drawn = PresentationPoseOf(world, projectile, alpha);
    ProjectileMuzzle* muzzle = world.TryGet<ProjectileMuzzle>(projectile);
    if (muzzle == nullptr)
    {
        const EntityId instigator = std::as_const(world).TryGet<ProjectileFlight>(projectile)->Instigator;
        const Vec3d offset = OffsetToMuzzle(world, *authored, instigator, drawn, alpha);
        world.AddComponent<ProjectileMuzzle>(projectile, { .Offset = offset, .LastDrawnAt = drawn.Position });
        world.AddComponent<PresentationOffset>(
            projectile, { Transform3f(offset, Quatf::Identity(), Vec3d::One()) });
        return;
    }
    if (muzzle->MetresDrawn >= joinsWithin)
        return;
    muzzle->MetresDrawn += (drawn.Position - muzzle->LastDrawnAt).Magnitude();
    muzzle->LastDrawnAt = drawn.Position;
    world.TryGet<PresentationOffset>(projectile)->Value.Position =
        muzzle->Offset * MuzzleOffsetLeft(muzzle->MetresDrawn, joinsWithin);
}
