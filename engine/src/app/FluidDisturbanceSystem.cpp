#include <app/FluidDisturbanceSystem.h>

#include <abilities/CuePresentationLibrary.h>
#include <abilities/CuePresenter.h>
#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsQueries.h>
#include <render/FluidRipples.h>
#include <world/WorldGravity.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
// Nothing authors a character's weight.
constexpr float kCharacterMass = 75.0f;
// How a character at rest keeps stirring the fluid it stands or floats in.
constexpr float kCharacterStir = 0.25f;
// Between the rings of one thing moving about in a surface.
constexpr double kSecondsBetweenRings = 0.2;
// Too weak to see.
constexpr float kWeakest = 0.03f;
// Hard enough to throw fluid up, rather than part it.
constexpr float kSplashes = 0.25f;
// Far enough under a surface to be inside the fluid it is of.
constexpr float kJustUnder = 0.01f;

// Whether an entity moved from its last captured pose to where it is now, rather than jumped.
bool Moved(const WorldTransformHistory& history)
{
    return history.State == HistoryState::Steady;
}

// Whether the surface at `point` is this one: where volumes overlap, one surface counts.
bool IsSurfaceAt(const World& world, const PhysicsQueries& queries, const Plane& surface, const Vec3d& point)
{
    const std::optional<FluidSample> fluid = QueryFluidAt(world, queries, point - surface.Normal * kJustUnder);
    return fluid && std::abs(fluid->Surface.SignedDistanceTo(point)) < kJustUnder;
}
} // namespace

void FluidDisturbanceSystem::PostFixed(PostFixedContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<FluidVolume>() || !world.IsRegistered<WorldTransformHistory>())
        return;
    FindSurfaces(world, ctx.Partitions);
    if (Surfaces.empty())
        return;
    FindMoving(world, ctx.Partitions);
    for (const MovingThing& moving : Moving)
        Disturb(world, moving, ctx.Time.TickIndex, ctx.Time.DeltaSeconds);
}

void FluidDisturbanceSystem::FindSurfaces(World& world, const StoragePartitionSet& partitions)
{
    Surfaces.clear();
    const World& reader = world;
    Volumes.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        for (std::uint32_t index = 0; index < view.Count(); ++index)
            if (const std::optional<Plane> level = FluidSurfaceOf(reader, view.Entity(index)))
                Surfaces.push_back({ view.Entity(index), *level });
    });
}

template <typename Moves, typename MoverOf>
void FluidDisturbanceSystem::FindMovingIn(Moves& query, World& world, const StoragePartitionSet& partitions,
                                          MoverOf&& moverOf)
{
    query.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        const auto histories = view.template Read<WorldTransformHistory>();
        const auto places = view.template Read<WorldTransform>();
        for (std::uint32_t index = 0; index < view.Count(); ++index)
        {
            if (!Moved(histories[index]))
                continue;
            std::optional<FluidMover> mover = moverOf(view, index, places[index].Value);
            if (!mover)
                continue;
            mover->From = histories[index].Current.Position;
            mover->To = places[index].Value.Position;
            Moving.push_back({ view.Entity(index), *mover });
        }
    });
}

void FluidDisturbanceSystem::FindMoving(World& world, const StoragePartitionSet& partitions)
{
    Moving.clear();
    const Vec3d up = GravityOf(world).Up;
    if (world.IsRegistered<CharacterController>())
        FindMovingIn(Characters, world, partitions, [](auto& view, std::uint32_t index, const Transform3f&) {
            const CharacterController& shape = view.template Read<CharacterController>()[index];
            return std::optional(FluidMover{ .HalfHeight = 0.5f * shape.Height,
                                             .Radius = shape.Radius,
                                             .Mass = kCharacterMass,
                                             .Stir = kCharacterStir });
        });
    if (world.IsRegistered<RigidBody>() && world.IsRegistered<Collider>())
        FindMovingIn(Bodies, world, partitions,
                     [up](auto& view, std::uint32_t index, const Transform3f& place) -> std::optional<FluidMover> {
                         const Collider& collider = view.template Read<Collider>()[index];
                         if (collider.IsTrigger)
                             return std::nullopt;
                         const float reach =
                             CollisionShapeReach(ScaledCollisionShape(collider.Shape, place.Scale),
                                                 place.Rotation.Normalized().Inverse().RotateVector(up));
                         const float mass = view.template Read<RigidBody>()[index].Mass;
                         return FluidMover{ .HalfHeight = reach,
                                            .Radius = reach,
                                            .Mass = mass > 0.0f ? mass : FluidMassDisplaced(reach) };
                     });
    if (world.IsRegistered<ProjectileFlight>() && world.IsRegistered<Projectile>())
        FindMovingIn(Projectiles, world, partitions,
                     [](auto& view, std::uint32_t index, const Transform3f&) -> std::optional<FluidMover> {
                         if (!view.template Read<ProjectileFlight>()[index].Shown)
                             return std::nullopt;
                         const float radius = view.template Read<Projectile>()[index].Radius;
                         return FluidMover{ .HalfHeight = radius, .Radius = radius, .Mass = FluidMassDisplaced(radius) };
                     });
}

void FluidDisturbanceSystem::Disturb(World& world, const MovingThing& moving, std::uint64_t tick, double tickSeconds)
{
    const auto ticksBetweenRings =
        std::max<std::uint64_t>(1, static_cast<std::uint64_t>(std::llround(kSecondsBetweenRings / tickSeconds)));
    // Each takes its own turn, so a crowd in one pool does not ring it all at once.
    const bool ringsNow = (tick + moving.Entity.Index) % ticksBetweenRings == 0;
    for (const Surface& surface : Surfaces)
    {
        const std::optional<FluidDisturbance> made =
            DisturbanceOf(surface.Level, moving.Motion, static_cast<float>(tickSeconds));
        if (!made || made->Strength < kWeakest || !(made->Crossed || ringsNow)
            || !IsSurfaceAt(world, PhysicsQueries(*Physics), surface.Level, made->Point))
            continue;
        if (!world.HasResource<FluidRipples>())
            world.AddResource<FluidRipples>();
        const double now = static_cast<double>(tick + 1) * tickSeconds;
        world.GetResource<FluidRipples>().Add(
            { .Centre = made->Point, .Radius = moving.Motion.Radius, .Strength = made->Strength, .StartedAt = now }, now);
        if (made->Crossed && made->Strength >= kSplashes)
            Splash(world, moving, surface, *made, tick);
        return;
    }
}

void FluidDisturbanceSystem::Splash(const World& world, const MovingThing& moving, const Surface& surface,
                                    const FluidDisturbance& made, std::uint64_t tick)
{
    const FluidVolume* fluid = world.TryGet<FluidVolume>(surface.Volume);
    const CuePresentationLibrary* library = world.TryGetResource<CuePresentationLibrary>();
    if (fluid == nullptr || library == nullptr)
        return;
    CuePresenter(*library, *Verbs, tick).Once(fluid->SplashCue, { .Actor = moving.Entity,
                                                                  .Point = made.Point,
                                                                  .Normal = surface.Level.Normal,
                                                                  .Strength = made.Strength });
}
