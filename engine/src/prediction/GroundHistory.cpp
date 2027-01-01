#include <prediction/GroundHistory.h>

#include <ecs/World.h>
#include <movement/components/CharacterFacts.h>
#include <physics/BodyFollowing.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>

namespace
{
const PhysicsBodyLink* MovedBodyOf(const World& world, EntityId entity)
{
    const RigidBody* body = world.IsAlive(entity) ? world.TryGetIfRegistered<RigidBody>(entity) : nullptr;
    const bool isMoved = body != nullptr && MotionHere(world, entity, *body) == BodyMotion::Kinematic;
    return isMoved ? world.TryGetIfRegistered<PhysicsBodyLink>(entity) : nullptr;
}
} // namespace

void GroundHistory::Record(const World& world, const PhysicsWorld& physics, EntityId character, std::uint64_t tick)
{
    const LocalTransform* pose = world.TryGet<LocalTransform>(character);
    if (pose == nullptr)
        return;
    static const CollisionShape reach = CollisionShape::MakeSphere(kReach);
    PhysicsQueries(physics).OverlapShape(reach, pose->Value.Position, Quatf::Identity(), Near,
                                         PhysicsQueryFilter{ .IncludeCharacters = false, .IncludeStatic = false });
    const SupportState* support = world.TryGetIfRegistered<SupportState>(character);
    const bool stood = support != nullptr && support->Kind != SupportKind::None;
    const EntityId ridden = stood && MovedBodyOf(world, support->Surface) != nullptr ? support->Surface : EntityId{};
    Tick& kept = Ticks[tick % kTicks];
    kept.Character = character;
    kept.Number = tick;
    kept.CharacterSerial = RelocationSerialOf(world, character);
    kept.Stood = stood;
    kept.Ridden = ridden;
    kept.RiddenSerial = ridden.IsValid() ? RelocationSerialOf(world, ridden) : 0;
    kept.RiddenVelocity = stood ? support->SurfaceVelocity : Vec3d::Zero();
    kept.Bodies.clear();
    for (const EntityId entity : Near)
        if (const PhysicsBodyLink* link = MovedBodyOf(world, entity))
            kept.Bodies.push_back({ .Entity = entity, .Motion = physics.GetBodyMotion(link->Body) });
}

const GroundHistory::Tick* GroundHistory::Find(EntityId character, std::uint64_t tick) const
{
    const Tick& kept = Ticks[tick % kTicks];
    return kept.Number == tick && kept.Character.IsValid() && kept.Character == character ? &kept : nullptr;
}

void GroundHistory::KeepLag(const Vec3d& lag, const Tick& stood)
{
    Lag = { .Character = stood.Character, .CharacterSerial = stood.CharacterSerial, .Since = stood.Number, .Offset = lag };
}

Vec3d GroundHistory::LagOn(const Tick& tick) const
{
    const bool isSame = tick.Character == Lag.Character && tick.CharacterSerial == Lag.CharacterSerial;
    return isSame && tick.Number >= Lag.Since && tick.Number - Lag.Since <= kLongJump ? Lag.Offset : Vec3d::Zero();
}
