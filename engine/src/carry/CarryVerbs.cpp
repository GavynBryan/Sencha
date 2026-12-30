#include <carry/CarryVerbs.h>

#include <carry/BodyCarry.h>
#include <carry/BodyCarrySystem.h>
#include <carry/CarryHold.h>
#include <ecs/World.h>
#include <movement/components/CharacterFacts.h>
#include <physics/BodyFollowing.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/GravityFrame.h>

#include <utility>

CarryRefusal CarryOperations::WhyNot(EntityId carrier, EntityId body, float heaviestMass) const
{
    const World& world = *Entities;
    const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(body);
    const RigidBody* rigid = world.TryGetIfRegistered<RigidBody>(body);
    if (link == nullptr || rigid == nullptr || rigid->Motion != BodyMotion::Dynamic)
        return CarryRefusal::NotDynamic;
    if (IsDebris(*rigid))
        return CarryRefusal::IsDebris;
    if (CarriedBy(world, carrier).IsValid())
        return CarryRefusal::AlreadyCarrying;
    if (CarrierOf(world, body).IsValid())
        return CarryRefusal::AlreadyCarried;
    if (CarrierOf(world, carrier).IsValid() || CarriedBy(world, body).IsValid())
        return CarryRefusal::InChain;
    const SupportState* support = world.TryGetIfRegistered<SupportState>(carrier);
    if (support != nullptr && support->Kind != SupportKind::None && support->Surface == body)
        return CarryRefusal::StoodOn;
    return Physics->GetMassProperties(link->Body).Mass > heaviestMass ? CarryRefusal::TooHeavy : CarryRefusal::None;
}

VerbRefusal<CarryRefusal> CarryOperations::Take(EntityId carrier, EntityId body, float distance, float frequency,
                                                float damping, float maxForce, float maxTorque, float breakDistance,
                                                float heaviestMass, float reach)
{
    World& world = *Entities;
    if (carrier == body || !world.IsAlive(carrier) || !world.IsAlive(body) || !world.IsRegistered<BodyCarry>())
        return VerbAdmission::InvalidArguments;
    if (const CarryRefusal refused = WhyNot(carrier, body, heaviestMass); refused != CarryRefusal::None)
        return refused;
    const CarryReach reached = Carries->ReachOf(world, carrier, body);
    if (reached.Distance > reach)
        return CarryRefusal::OutOfReach;

    const GravityFrame frame = GravityFrameOf(world, carrier);
    const Quatf heading = StandingRotation(frame, CarrierYaw(world, carrier, frame));
    const PhysicsBodyId id = std::as_const(world).TryGet<PhysicsBodyLink>(body)->Body;
    const Quatf rotationAsSeen = reached.BodyToCarrier * Physics->GetBodyTransform(id).Rotation;
    BodyCarry carry{
        .Turn = (heading.Inverse() * rotationAsSeen).Normalized(),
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
                                                   + Carries->AimInBodySpace(world, carrier, body) * throwSpeed);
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
