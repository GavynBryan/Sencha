#include <app/FluidDisturbanceSystem.h>

#include <abilities/CuePresentationLibrary.h>
#include <abilities/CuePresenter.h>
#include <app/GameContexts.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <render/FluidImpulses.h>
#include <world/GravityFrame.h>
#include <world/WorldGravity.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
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

// Whether two level planes are one: both face up.
bool AreSameLevel(const Plane& a, const Plane& b)
{
    return a.D == b.D;
}

// The fluid whose surface `level` is at `point`, if one's is: there may be none there, or a higher one over it.
std::optional<FluidSample> FluidAt(const World& world, const PhysicsQueries& queries, const Plane& level,
                                   const Vec3d& point)
{
    const std::optional<FluidSample> fluid = QueryFluidAt(world, queries, point - level.Normal * kJustUnder);
    return fluid && AreSameLevel(fluid->Surface, level) ? fluid : std::nullopt;
}
} // namespace

void FluidDisturbanceSystem::PostFixed(PostFixedContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<FluidVolume>() || !world.IsRegistered<WorldTransformHistory>())
        return;
    FindLevels(world, ctx.Partitions);
    if (Levels.empty())
        return;
    FindMoving(world, ctx.Partitions);
    for (const MovingThing& moving : Moving)
        Disturb(world, moving, ctx.Time.TickIndex, ctx.Time.DeltaSeconds);
}

void FluidDisturbanceSystem::FindLevels(World& world, const StoragePartitionSet& partitions)
{
    Levels.clear();
    const World& reader = world;
    Volumes.In(world).ForEachChunkIn(partitions, [&](auto& view) {
        for (std::uint32_t index = 0; index < view.Count(); ++index)
        {
            const std::optional<Plane> level = FluidSurfaceOf(reader, view.Entity(index));
            if (level && std::ranges::none_of(Levels, [&](const Plane& known) { return AreSameLevel(known, *level); }))
                Levels.push_back(*level);
        }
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
    const World& reader = world;
    const Vec3d up = WorldGravityOf(world).Up;
    if (world.IsRegistered<CharacterController>())
        FindMovingIn(Characters, world, partitions, [](auto& view, std::uint32_t index, const Transform3f&) {
            const CharacterController& shape = view.template Read<CharacterController>()[index];
            return std::optional(FluidMover{ .HalfHeight = CapsuleHalfHeight(shape),
                                             .Radius = shape.Radius,
                                             .Mass = shape.Mass,
                                             .Stir = kCharacterStir });
        });
    if (world.IsRegistered<RigidBody>() && world.IsRegistered<Collider>())
        FindMovingIn(Bodies, world, partitions,
                     [&](auto& view, std::uint32_t index, const Transform3f& place) -> std::optional<FluidMover> {
                         const Collider& collider = view.template Read<Collider>()[index];
                         if (collider.IsTrigger)
                             return std::nullopt;
                         const float reach =
                             CollisionShapeReach(ScaledCollisionShape(collider.Shape, place.Scale),
                                                 place.Rotation.Normalized().Inverse().RotateVector(up));
                         const float authored = view.template Read<RigidBody>()[index].Mass;
                         return FluidMover{ .HalfHeight = reach,
                                            .Radius = reach,
                                            .Mass = MassOf(reader, view.Entity(index), authored, reach) };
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

// All of its group. What the simulation gives a body that authors none, and where it does not simulate it, a guess.
float FluidDisturbanceSystem::MassOf(const World& world, EntityId body, float authored, float reach) const
{
    const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(body);
    const BodyGroup group = link != nullptr ? Physics->GroupOfBody(link->Body) : BodyGroup{};
    float mass = authored > 0.0f ? authored : Physics->GetMassProperties(group.Leader).Mass;
    for (const PhysicsBodyId other : group.Others)
        mass += Physics->GetMassProperties(other).Mass;
    return mass > 0.0f ? mass : FluidMassDisplaced(reach);
}

void FluidDisturbanceSystem::Disturb(World& world, const MovingThing& moving, std::uint64_t tick, double tickSeconds)
{
    const auto ticksBetweenRings =
        std::max<std::uint64_t>(1, static_cast<std::uint64_t>(std::llround(kSecondsBetweenRings / tickSeconds)));
    // Each takes its own turn, so a crowd in one pool does not ring it all at once.
    const bool ringsNow = (tick + EntityIdHash{}(moving.Entity)) % ticksBetweenRings == 0;
    for (const Plane& level : Levels)
    {
        const std::optional<FluidDisturbance> made =
            DisturbanceOf(level, moving.Motion, static_cast<float>(tickSeconds));
        if (!made || made->Strength < kWeakest || !(made->Crossed || ringsNow))
            continue;
        const std::optional<FluidSample> fluid = FluidAt(world, PhysicsQueries(*Physics), level, made->Point);
        if (!fluid)
            continue;
        world.EnsureResource<FluidImpulses>();
        world.GetResource<FluidImpulses>().Add({ .Centre = made->Point,
                                                 .Radius = moving.Motion.Radius,
                                                 .Strength = made->Strength,
                                                 .At = static_cast<double>(tick + 1) * tickSeconds });
        if (made->Crossed && made->Strength >= kSplashes)
            Splash(world, moving, *fluid, *made, tick);
        return;
    }
}

void FluidDisturbanceSystem::Splash(const World& world, const MovingThing& moving, const FluidSample& fluid,
                                    const FluidDisturbance& made, std::uint64_t tick)
{
    const FluidVolume* volume = world.TryGet<FluidVolume>(fluid.Volume);
    const CuePresentationLibrary* library = world.TryGetResource<CuePresentationLibrary>();
    if (volume == nullptr || library == nullptr)
        return;
    const GravityFrame worldFrame;
    CuePresenter(world, *library, *Verbs, tick).Once(volume->SplashCue, { .Actor = moving.Entity,
                                                                   .Point = made.Point,
                                                                   .Normal = fluid.Surface.Normal,
                                                                   .Strength = made.Strength,
                                                                   .GravityFrame = &worldFrame });
}
