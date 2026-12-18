#include <carry/CarryVerbs.h>

#include <carry/BodyCarry.h>
#include <carry/CarryHold.h>
#include <controller/Aim.h>
#include <ecs/World.h>
#include <math/geometry/3d/AabbDistance.h>
#include <movement/components/CharacterFacts.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>

#include <utility>

CarryRefusal CarryOperations::WhyNot(EntityId carrier, EntityId body, float heaviestMass, float reach) const
{
    const World& world = *Entities;
    const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(body);
    const RigidBody* rigid = world.TryGetIfRegistered<RigidBody>(body);
    if (link == nullptr || rigid == nullptr || rigid->Motion != BodyMotion::Dynamic)
        return CarryRefusal::NotDynamic;
    if (CarriedBy(world, carrier).IsValid())
        return CarryRefusal::AlreadyCarrying;
    if (CarrierOf(world, body).IsValid())
        return CarryRefusal::AlreadyCarried;
    if (CarrierOf(world, carrier).IsValid() || CarriedBy(world, body).IsValid())
        return CarryRefusal::InChain;
    const SupportState* support = world.TryGetIfRegistered<SupportState>(carrier);
    if (support != nullptr && support->Kind != SupportKind::None && support->Surface == body)
        return CarryRefusal::StoodOn;
    if (Physics->GetMassProperties(link->Body).Mass > heaviestMass)
        return CarryRefusal::TooHeavy;
    const BodyTransform at = Physics->GetBodyTransform(link->Body);
    const Vec3d from = at.Rotation.Inverse().RotateVector(AimOf(world, carrier).Origin - at.Position);
    return DistanceToBounds(from, Physics->GetLocalBounds(link->Body)) > reach ? CarryRefusal::OutOfReach
                                                                              : CarryRefusal::None;
}

VerbRefusal<CarryRefusal> CarryOperations::Take(EntityId carrier, EntityId body, float distance, float frequency,
                                                float damping, float maxForce, float maxTorque, float breakDistance,
                                                float heaviestMass, float reach)
{
    World& world = *Entities;
    if (carrier == body || !world.IsAlive(carrier) || !world.IsAlive(body) || !world.IsRegistered<BodyCarry>())
        return VerbAdmission::InvalidArguments;
    if (const CarryRefusal refused = WhyNot(carrier, body, heaviestMass, reach); refused != CarryRefusal::None)
        return refused;

    const Quatf heading = Quatf::FromAxisAngle(Vec3d::Up(), CarrierYaw(world, carrier));
    const PhysicsBodyId id = std::as_const(world).TryGet<PhysicsBodyLink>(body)->Body;
    BodyCarry carry{
        .Turn = (heading.Inverse() * Physics->GetBodyTransform(id).Rotation).Normalized(),
        .Distance = distance,
        .Frequency = frequency,
        .Damping = damping,
        .MaxForce = maxForce,
        .MaxTorque = maxTorque,
        .BreakDistance = breakDistance,
    };
    carry.Body = MakePersistableRef(world, body);
    if (BodyCarry* held = world.TryGet<BodyCarry>(carrier))
        *held = carry;
    else
        world.AddComponent(carrier, carry);
    return CarryRefusal::None;
}

VerbRefusal<CarryRefusal> CarryOperations::Drop(EntityId carrier, float throwSpeed)
{
    World& world = *Entities;
    const EntityId body = CarriedBy(world, carrier);
    if (!body.IsValid())
        return CarryRefusal::NotCarrying;
    const PhysicsBodyLink* link = std::as_const(world).TryGetIfRegistered<PhysicsBodyLink>(body);
    if (link != nullptr && throwSpeed > 0.0f)
        Physics->SetLinearVelocity(link->Body, Physics->GetLinearVelocity(link->Body)
                                                   + AimOf(world, carrier).Direction * throwSpeed);
    world.TryGet<BodyCarry>(carrier)->Body = {};
    return CarryRefusal::None;
}

bool CarryOperations::Carrying(EntityId carrier) const
{
    return CarriedBy(*Entities, carrier).IsValid();
}

std::optional<EntityId> CarryOperations::Body(EntityId carrier) const
{
    const EntityId body = CarriedBy(*Entities, carrier);
    return body.IsValid() ? std::optional(body) : std::nullopt;
}
