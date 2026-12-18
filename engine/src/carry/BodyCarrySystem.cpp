#include <carry/BodyCarrySystem.h>

#include <app/GameContexts.h>
#include <carry/CarryHold.h>
#include <controller/Aim.h>
#include <ecs/World.h>
#include <logic/ResponsesSystem.h>
#include <movement/components/CharacterFacts.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <time/ActorTime.h>
#include <world/RuntimeWorld.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace
{
// Metres between a carrier and what it let go before they meet again.
constexpr float kApart = 0.02f;

// How far the carrier goes from its WorldTransform by the end of this tick. A character moves after the
// step, by what it last moved at; one on its own clock has moved already, and only its WorldTransform lags.
Vec3d TravelThisTick(const World& world, EntityId carrier, float dt)
{
    const KinematicState* moving = world.TryGetIfRegistered<KinematicState>(carrier);
    if (moving == nullptr)
        return Vec3d::Zero();
    if (!world.IsRegistered<ActorTimeDilated>() || !world.HasComponent<ActorTimeDilated>(carrier))
        return moving->Velocity * dt;
    const LocalTransform* now = world.TryGetIfRegistered<LocalTransform>(carrier);
    const WorldTransform* before = world.TryGetIfRegistered<WorldTransform>(carrier);
    return now != nullptr && before != nullptr ? now->Value.Position - before->Value.Position : Vec3d::Zero();
}

Vec3d MiddleOf(const BodyTransform& at, const Aabb3d& bounds)
{
    return at.Position + at.Rotation.RotateVector(bounds.Center());
}
} // namespace

BodyCarrySystem::BodyCarrySystem(const Services& services)
    : Simulation(services.Physics)
    , Movers(services.Movers)
    , Responses(services.Responses)
{
}

BodyCarrySystem::~BodyCarrySystem() = default;

void BodyCarrySystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    if (Holds.empty())
        return;
    World& world = ctx.Entities;
    const auto isLeaving = [&](EntityId entity) {
        return world.IsAlive(entity) && std::ranges::any_of(ctx.Changes, [&](const ZoneResidencyChange& change) {
                   return change.Partition == world.GetEntityPartition(entity)
                       && (change.Kind == ZoneResidencyChangeKind::Detaching
                           || (change.Previous.Physics && !change.Current.Physics));
               });
    };
    std::erase_if(Holds, [&](const Hold& hold) {
        if (!isLeaving(hold.Carrier) && !isLeaving(hold.Body))
            return false;
        End(world, hold, CarryEnd::Parted);
        return true;
    });
}

void BodyCarrySystem::Physics(PhysicsContext& ctx)
{
    World& world = ctx.Entities;
    if (!world.IsRegistered<BodyCarry>())
        return;
    const float dt = static_cast<float>(ctx.Time.DeltaSeconds);
    MeetAgainWhenApart();
    EndHolds(world, dt);
    BeginHolds(world);
    for (Hold& hold : Holds)
        Drive(world, hold, dt);
}

void BodyCarrySystem::EndHolds(World& world, float dt)
{
    std::erase_if(Holds, [&](Hold& hold) {
        if (world.IsAlive(hold.Carrier) && !StillAsked(world, hold))
        {
            Release(world, hold);
            return true;
        }
        const std::optional<CarryEnd> reason = WhyEnded(world, hold, dt);
        if (reason)
            End(world, hold, *reason);
        return reason.has_value();
    });
}

bool BodyCarrySystem::StillAsked(const World& world, const Hold& hold)
{
    const BodyCarry* carry = world.TryGet<BodyCarry>(hold.Carrier);
    if (carry == nullptr || (carry->Body != hold.Seen.Body && ResolvePersistableRef(world, carry->Body) != hold.Body))
        return false;
    BodyCarry seen = *carry;
    seen.Body = hold.Seen.Body;
    return seen == hold.Seen;
}

std::optional<CarryEnd> BodyCarrySystem::WhyEnded(const World& world, Hold& hold, float dt) const
{
    if (!world.IsAlive(hold.Carrier) || !world.IsAlive(hold.Body))
        return CarryEnd::Gone;
    if (RelocationSerialOf(world, hold.Carrier) != hold.CarrierSerial
        || RelocationSerialOf(world, hold.Body) != hold.BodySerial)
        return CarryEnd::Parted;
    const PhysicsBodyLink* link = world.TryGet<PhysicsBodyLink>(hold.Body);
    const RigidBody* body = world.TryGet<RigidBody>(hold.Body);
    if (link == nullptr || link->Body != hold.BodyPhysics || body == nullptr || body->Motion != BodyMotion::Dynamic)
        return CarryEnd::Gone;

    const Vec3d middle = MiddleOf(Simulation->GetBodyTransform(hold.BodyPhysics), hold.Bounds);
    const bool far = (middle - hold.Target.Position).Magnitude() > hold.Seen.BreakDistance;
    hold.Strained = far ? hold.Strained + dt : 0.0f;
    return hold.Strained >= BreakDelay ? std::optional(CarryEnd::TooFar) : std::nullopt;
}

void BodyCarrySystem::BeginHolds(const World& world)
{
    const std::size_t before = Holds.size();
    // Which begins first changes nothing in the step: no two hold one body.
    world.ForEachComponent<BodyCarry>([&](EntityId carrier, const BodyCarry& carry) {
        const EntityId body = ResolvePersistableRef(world, carry.Body);
        if (body.IsValid() && !ConstraintOf(carrier).IsValid())
            Begin(world, carrier, carry, body);
    });
    if (Holds.size() != before)
        std::ranges::sort(Holds, {}, &Hold::Carrier);
}

void BodyCarrySystem::Begin(const World& world, EntityId carrier, const BodyCarry& carry, EntityId body)
{
    const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(body);
    const RigidBody* rigid = world.TryGetIfRegistered<RigidBody>(body);
    // After a load the body's zone, or its body, may come later.
    if (link == nullptr || rigid == nullptr || rigid->Motion != BodyMotion::Dynamic)
        return;

    Hold hold{
        .Carrier = carrier,
        .Body = body,
        .Seen = carry,
        .BodyPhysics = link->Body,
        .CarrierSerial = RelocationSerialOf(world, carrier),
        .BodySerial = RelocationSerialOf(world, body),
        .Bounds = Simulation->GetLocalBounds(link->Body),
        .Yaw = CarrierYaw(world, carrier),
    };
    hold.Target = CarryTarget(carry, AimOf(world, carrier), hold.Yaw, hold.Bounds);
    hold.Constraint = Simulation->AddDrivenPoseConstraint({
        .Follower = hold.BodyPhysics,
        .FollowerLocalFrame = { hold.Bounds.Center(), Quatf::Identity() },
        .LinearDrive = { PoseDriveResponse::Spring, carry.Frequency, carry.Damping, carry.MaxForce },
        .AngularDrive = { PoseDriveResponse::Spring, carry.Frequency, carry.Damping, carry.MaxTorque },
        .UserData = PackEntity(carrier),
    });
    if (!hold.Constraint.IsValid())
        return;
    Simulation->SetMotionQuality(hold.BodyPhysics, BodyMotionQuality::Swept);
    Holds.push_back(hold);
}

void BodyCarrySystem::Drive(const World& world, Hold& hold, float dt)
{
    PassThrough(world, hold);
    Aim aim = AimOf(world, hold.Carrier);
    aim.Origin += TravelThisTick(world, hold.Carrier, dt);
    const float yaw = CarrierYaw(world, hold.Carrier);
    const BodyTransform target = CarryTarget(hold.Seen, aim, yaw, hold.Bounds);
    const float turned = std::remainder(yaw - hold.Yaw, 2.0f * std::numbers::pi_v<float>);
    Simulation->SetDrivenPoseTarget(hold.Constraint,
                                    { .WorldFrame = hold.Target,
                                      .LinearVelocity = (target.Position - hold.Target.Position) / dt,
                                      .AngularVelocity = Vec3d::Up() * (turned / dt) });
    hold.Target = target;
    hold.Yaw = yaw;
}

void BodyCarrySystem::End(World& world, const Hold& hold, CarryEnd reason)
{
    Release(world, hold);
    if (world.IsAlive(hold.Carrier))
        if (BodyCarry* carry = world.TryGet<BodyCarry>(hold.Carrier))
            carry->Body = {};
    if (Responses == nullptr)
        return;
    const CarryEnded ended{ .Carrier = world.IsAlive(hold.Carrier) ? hold.Carrier : EntityId{},
                            .Body = world.IsAlive(hold.Body) ? hold.Body : EntityId{},
                            .Reason = reason };
    for (const EntityId told : { ended.Carrier, ended.Body })
        if (told.IsValid())
            (void)Responses->Deliver(told, ended);
}

void BodyCarrySystem::Release(const World& world, const Hold& hold)
{
    Simulation->RemoveConstraint(hold.Constraint);
    const RigidBody* body = world.TryGetIfRegistered<RigidBody>(hold.Body);
    Simulation->SetMotionQuality(hold.BodyPhysics, body != nullptr ? body->MotionQuality : BodyMotionQuality::Discrete);
    Overlapping.push_back({ hold.CarrierPhysics, hold.BodyPhysics });
}

// The carrier's own body is made again when its shape changes, and the new one meets everything.
void BodyCarrySystem::PassThrough(const World& world, Hold& hold)
{
    const PhysicsBodyId carrier = PhysicsOf(world, hold.Carrier);
    if (carrier == hold.CarrierPhysics)
        return;
    hold.CarrierPhysics = carrier;
    Simulation->ExcludePair(carrier, hold.BodyPhysics, PairExclusion::Carried);
}

void BodyCarrySystem::MeetAgainWhenApart()
{
    std::erase_if(Overlapping, [this](const Passing& pair) {
        if (std::ranges::any_of(Holds, [&](const Hold& hold) {
                return hold.CarrierPhysics == pair.Carrier && hold.BodyPhysics == pair.Body;
            }))
            return true; // Taken up again.
        if (Simulation->AreWithin(pair.Carrier, pair.Body, kApart))
            return false;
        Simulation->IncludePair(pair.Carrier, pair.Body, PairExclusion::Carried);
        return true;
    });
}

PhysicsBodyId BodyCarrySystem::PhysicsOf(const World& world, EntityId carrier) const
{
    if (const PhysicsBodyId mover = Movers != nullptr ? Movers->BodyOf(world, carrier) : PhysicsBodyId{};
        mover.IsValid())
        return mover;
    const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(carrier);
    return link != nullptr ? link->Body : PhysicsBodyId{};
}

PhysicsConstraintId BodyCarrySystem::ConstraintOf(EntityId carrier) const
{
    const auto found = std::ranges::find(Holds, carrier, &Hold::Carrier);
    return found != Holds.end() ? found->Constraint : PhysicsConstraintId{};
}
