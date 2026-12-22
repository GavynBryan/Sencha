#include <carry/BodyCarrySystem.h>

#include <app/GameContexts.h>
#include <carry/CarryHold.h>
#include <controller/Aim.h>
#include <ecs/World.h>
#include <logic/ResponsesSystem.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MotionChannels.h>
#include <physics/BodiesAtApertures.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <time/ActorTime.h>
#include <world/RuntimeWorld.h>
#include <world/WorldGravity.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace
{
// Metres between a carrier and what it let go before they meet again.
constexpr float kApart = 0.02f;
// Metres per second toward where it is held at which a body that is far from it is still on its way.
constexpr float kComing = 0.3f;

Vec3d AskedOf(const World& world, EntityId carrier)
{
    const MotionRequest* request = world.TryGetIfRegistered<MotionRequest>(carrier);
    return request != nullptr ? request->Velocity : Vec3d::Zero();
}

Vec3d PlaceOf(const World& world, EntityId carrier)
{
    const WorldTransform* placed = world.TryGetIfRegistered<WorldTransform>(carrier);
    return placed != nullptr ? placed->Value.Position : Vec3d::Zero();
}

// What a character goes at that asks for `asked`, and went at `went` when it asked for `before`: whatever
// stopped it then stops as much of the same again.
Vec3d GoesAt(const Vec3d& asked, const Vec3d& before, const Vec3d& went)
{
    const Vec3d stopped = before - went;
    const float share = before.Dot(stopped);
    return asked - stopped * (share > 0.0f ? std::clamp(asked.Dot(stopped) / share, 0.0f, 1.0f) : 1.0f);
}

// What the carrier goes at over this tick. A character moves after the step; one on its own clock has moved
// already, and only its WorldTransform lags. Anything else is taken to go on as it did.
Vec3d CarrierVelocity(const World& world, EntityId carrier, const Vec3d& askedBefore, const Vec3d& placeBefore,
                      float dt)
{
    const KinematicState* moving = world.TryGetIfRegistered<KinematicState>(carrier);
    if (moving == nullptr)
        return (PlaceOf(world, carrier) - placeBefore) / dt;
    if (!world.IsRegistered<ActorTimeDilated>() || !world.HasComponent<ActorTimeDilated>(carrier))
        return GoesAt(AskedOf(world, carrier), askedBefore, moving->Velocity);
    const LocalTransform* now = world.TryGetIfRegistered<LocalTransform>(carrier);
    return now != nullptr ? (now->Value.Position - PlaceOf(world, carrier)) / dt : Vec3d::Zero();
}

Vec3d MiddleOf(const BodyTransform& at, const Aabb3d& bounds)
{
    return at.Position + at.Rotation.RotateVector(bounds.Center());
}

// How the carrier's space and its body's are joined: through the aperture its way goes in by, or not at all.
struct Between
{
    Transform3f ToBody = Transform3f::Identity();
    Transform3f ToCarrier = Transform3f::Identity();
    const ApertureFrame* Entry = nullptr;
    bool Gone = false; // the link is no longer active
};

Between BetweenOf(const World& world, const WayThroughLinks& way)
{
    if (way.Entered().empty())
        return {};
    const LocalCollisionKey& entered = way.Entered().front();
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    const ResolvedLink* link = links != nullptr ? links->Find(entered.Link) : nullptr;
    if (link == nullptr)
        return { .Gone = true };
    return { .ToBody = MappingFrom(*link, entered.Side),
             .ToCarrier = MappingFrom(*link, OtherSide(entered.Side)),
             .Entry = EndOf(*link, entered.Side).Frame };
}

BodyTransform Mapped(const Transform3f& mapping, const BodyTransform& pose)
{
    return { mapping.TransformPoint(pose.Position), (mapping.Rotation * pose.Rotation).Normalized() };
}

// Whether the line from where it is held from to the body's middle still passes the aperture its way goes in by, near
// enough for some of the body to: one dragged round a corner past the far side is not held.
bool KeepsItsWay(const Between& between, const Vec3d& origin, const Vec3d& middle, float radius)
{
    return between.Entry == nullptr || CrossApertureFromFront(*between.Entry, origin, middle, radius).has_value();
}

// The aperture the body went in by in the last step.
std::optional<LocalCollisionKey> EnteredBy(std::span<const BodySweep> bodies, EntityId entity)
{
    const auto sweep = std::ranges::find(bodies, entity, &BodySweep::Entity);
    return sweep != bodies.end() ? OtherEnd(sweep->CameOut) : std::nullopt;
}

void AddEnteredBy(std::span<const LinkCrossingEvent> crossings, std::span<const BodySweep> bodies, EntityId entity,
                  std::vector<LocalCollisionKey>& entered)
{
    entered.clear();
    for (const LinkCrossingEvent& crossing : crossings)
        if (crossing.Entity == entity && crossing.Kind == LinkCrossingEventKind::Committed
            && crossing.Origin == LinkCrossingOrigin::Live)
            entered.push_back({ crossing.Link, crossing.Entered });
    if (const std::optional<LocalCollisionKey> body = EnteredBy(bodies, entity))
        entered.push_back(*body);
}

// The way from where the carrier is now to where the body is now; none when that passes more than one link.
std::optional<WayThroughLinks> WayAfter(std::span<const LocalCollisionKey> carrierWent, const WayThroughLinks& before,
                                        const std::optional<LocalCollisionKey>& bodyWent)
{
    WayThroughLinks way;
    bool fits = true;
    for (auto went = carrierWent.rbegin(); went != carrierWent.rend(); ++went)
        fits = fits && way.Enter(OtherEnd(*went));
    for (const LocalCollisionKey& entered : before.Entered())
        fits = fits && way.Enter(entered);
    fits = fits && way.Enter(bodyWent) && way.Entered().size() <= 1;
    return fits ? std::optional(way) : std::nullopt;
}

// Where the carrier is taken by going in by each of `went` in turn; none when a link it went through is gone.
std::optional<Transform3f> MappingAlong(const World& world, std::span<const LocalCollisionKey> went)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    Transform3f mapping = Transform3f::Identity();
    for (const LocalCollisionKey& entered : went)
    {
        const ResolvedLink* link = links != nullptr ? links->Find(entered.Link) : nullptr;
        if (link == nullptr)
            return std::nullopt;
        mapping = MappingFrom(*link, entered.Side) * mapping;
    }
    return mapping;
}

// Takes all that a hold keeps in its carrier's space into the space past `mapping`. The heading turns as an aim does,
// so the body is asked for the place it was.
template <typename Hold>
void CarryInto(Hold& hold, const Transform3f& mapping)
{
    const auto turned = [&](const Vec3d& vector) { return mapping.Rotation.RotateVector(vector); };
    hold.Target = Mapped(mapping, hold.Target);
    hold.Asked = mapping.TransformPoint(hold.Asked);
    hold.Origin.Place = mapping.TransformPoint(hold.Origin.Place);
    hold.Origin.Catching = turned(hold.Origin.Catching);
    hold.CarrierPlace = mapping.TransformPoint(hold.CarrierPlace);
    hold.CarrierAsked = turned(hold.CarrierAsked);
    hold.Velocity = turned(hold.Velocity);
    const AimAngles heading = TurnAim({ hold.Swing.Heading.Yaw, hold.Swing.Heading.Pitch }, mapping.Rotation).Aim;
    hold.Swing.Heading = { heading.Yaw, heading.Pitch };
}

bool IsFinite(const Quatf& turn)
{
    return std::isfinite(turn.X) && std::isfinite(turn.Y) && std::isfinite(turn.Z) && std::isfinite(turn.W)
        && turn.Length() > 0.0f;
}

// Whether no waiting will let this carry begin: the body can never be carried, or the spring can never be made.
// A body not here yet, or one with no collider yet, is not that.
bool CanNeverBegin(const World& world, EntityId body, const BodyCarry& carry)
{
    const RigidBody* rigid = world.TryGetIfRegistered<RigidBody>(body);
    if (rigid != nullptr && rigid->Motion != BodyMotion::Dynamic)
        return true;
    const bool springs = std::isfinite(carry.Frequency) && carry.Frequency > 0.0f && std::isfinite(carry.Damping)
        && carry.Damping >= 0.0f;
    const bool limits = carry.MaxForce >= 0.0f && carry.MaxTorque >= 0.0f;
    const bool places = std::isfinite(carry.Distance) && std::isfinite(carry.BreakDistance) && IsFinite(carry.Turn);
    return !(springs && limits && places);
}

// Whether `claim` cannot stand beside the claims kept before it: one body held twice, a carrier that
// is carried, or a body that carries.
template <typename Claim>
bool Conflicts(std::span<const Claim> kept, const Claim& claim)
{
    return claim.Carrier == claim.Body || std::ranges::any_of(kept, [&](const Claim& other) {
               return other.Body == claim.Body || other.Body == claim.Carrier || other.Carrier == claim.Body;
           });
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
    // Nothing moves in no time, and a target's speed is its travel over the step.
    if (!(dt > 0.0f))
        return;
    FollowMovers(ctx);
    MeetAgainWhenApart(world);
    SettleClaims(world);
    EndHolds(world, dt);
    BeginHolds(world, dt);
    for (Hold& hold : Holds)
        Drive(world, hold, dt);
}

// A mover made since the last tick is excluded before anything sweeps it, which the movement after
// this tick's step would otherwise do first.
void BodyCarrySystem::FollowMovers(PhysicsContext& ctx)
{
    if (Holds.empty() && Overlapping.empty())
        return;
    if (Movers != nullptr && ctx.Entities.IsRegistered<CharacterController>())
        Movers->Reconcile(ctx.Entities, ctx.Partitions);
    for (Hold& hold : Holds)
        PassThrough(ctx.Entities, hold);
}

// What every component names, with the ones that cannot stand ended: carries that can never begin, a
// body named twice, a carrier that is carried and a body that carries. Of two in the way of each other the
// later carrier, in id order, is the one that ends.
void BodyCarrySystem::SettleClaims(World& world)
{
    Claims.clear();
    const World& readable = world;
    readable.ForEachComponent<BodyCarry>([&](EntityId carrier, const BodyCarry& carry) {
        const EntityId body = ResolvePersistableRef(readable, carry.Body);
        if (!body.IsValid())
            return;
        const bool holding = std::ranges::find(Holds, carrier, &Hold::Carrier) != Holds.end();
        Claims.push_back({ carrier, body, !holding && CanNeverBegin(readable, body, carry) });
    });
    if (Claims.empty())
        return;
    std::ranges::sort(Claims, {}, &Claim::Carrier);
    Kept.clear();
    Refused.clear();
    for (const Claim& claim : Claims)
        (claim.Impossible || Conflicts<Claim>(Kept, claim) ? Refused : Kept).push_back(claim);
    for (const Claim& claim : Refused)
        Refuse(world, claim);
}

void BodyCarrySystem::Refuse(World& world, const Claim& claim)
{
    const auto held = std::ranges::find(Holds, claim.Carrier, &Hold::Carrier);
    if (held == Holds.end())
    {
        Tell(world, claim.Carrier, claim.Body, CarryEnd::Gone);
        return;
    }
    End(world, *held, CarryEnd::Gone);
    Holds.erase(held);
}

void BodyCarrySystem::EndHolds(World& world, float dt)
{
    std::erase_if(Holds, [&](Hold& hold) {
        if (world.IsAlive(hold.Carrier) && !StillAsked(world, hold))
        {
            Release(hold);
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
    const Between between = BetweenOf(world, hold.Way);
    if (between.Gone || RelocationSerialOf(world, hold.Carrier) != hold.CarrierSerial
        || RelocationSerialOf(world, hold.Body) != hold.BodySerial)
        return CarryEnd::Parted;
    const PhysicsBodyLink* link = world.TryGet<PhysicsBodyLink>(hold.Body);
    const RigidBody* body = world.TryGet<RigidBody>(hold.Body);
    if (link == nullptr || link->Body != hold.BodyPhysics || body == nullptr || body->Motion != BodyMotion::Dynamic)
        return CarryEnd::Gone;

    const Vec3d middle =
        between.ToCarrier.TransformPoint(MiddleOf(Simulation->GetBodyTransform(hold.BodyPhysics), hold.Bounds));
    const float off = (middle - hold.Asked).Magnitude();
    const bool coming = off < hold.Off - kComing * dt;
    hold.Off = off;
    if (off <= hold.Seen.BreakDistance
        && KeepsItsWay(between, AimOf(world, hold.Carrier).Origin, middle, hold.Bounds.HalfExtent().Magnitude()))
    {
        hold.Strained = 0.0f;
        hold.Arrived = true;
    }
    // What was just taken may be far off and heavy, and has until it stops coming.
    else if (hold.Arrived || !coming)
        hold.Strained += dt;
    return hold.Strained >= BreakDelay ? std::optional(CarryEnd::TooFar) : std::nullopt;
}

void BodyCarrySystem::BeginHolds(const World& world, float dt)
{
    const std::size_t before = Holds.size();
    // Which begins first changes nothing in the step: SettleClaims left no two with one body.
    world.ForEachComponent<BodyCarry>([&](EntityId carrier, const BodyCarry& carry) {
        const EntityId body = ResolvePersistableRef(world, carry.Body);
        if (body.IsValid() && !ConstraintOf(carrier).IsValid())
            Begin(world, carrier, carry, body, dt);
    });
    if (Holds.size() != before)
        std::ranges::sort(Holds, {}, &Hold::Carrier);
}

void BodyCarrySystem::Begin(const World& world, EntityId carrier, const BodyCarry& carry, EntityId body, float dt)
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
        .Mass = Simulation->GetMassProperties(link->Body).Mass,
    };
    const Aim aim = AimOf(world, carrier);
    (void)hold.Way.Enter(ReachOf(world, carrier, body).Through);
    hold.Swing.Heading = CarryHeadingOf(world, carrier, aim);
    hold.Target = CarryTarget(carry, aim.Origin, hold.Swing.Heading, hold.Bounds);
    hold.Asked = hold.Target.Position;
    hold.Origin.Place = aim.Origin;
    hold.CarrierAsked = AskedOf(world, carrier);
    hold.CarrierPlace = PlaceOf(world, carrier);
    hold.Velocity = CarrierVelocity(world, carrier, hold.CarrierAsked, hold.CarrierPlace, dt);
    hold.Constraint = Simulation->AddDrivenPoseConstraint({
        .Follower = hold.BodyPhysics,
        .FollowerLocalFrame = { hold.Bounds.Center(), Quatf::Identity() },
        .LinearDrive = { PoseDriveResponse::Spring, carry.Frequency, carry.Damping, carry.MaxForce },
        .AngularDrive = { PoseDriveResponse::Spring, carry.Frequency, carry.Damping, carry.MaxTorque },
        .UserData = PackEntity(carrier),
        .TargetFollowsThroughLinks = true,
    });
    if (!hold.Constraint.IsValid())
        return;
    Holds.push_back(hold);
}

void BodyCarrySystem::Drive(const World& world, Hold& hold, float dt)
{
    PassThrough(world, hold);
    const Aim aim = AimOf(world, hold.Carrier);
    const float arm = (hold.Target.Position - aim.Origin).Magnitude();
    const float weight =
        hold.Mass * std::abs(Simulation->GetGravityScale(hold.BodyPhysics)) * GravityOf(world).Strength;
    const float lift = std::max(hold.Seen.MaxForce - weight, 0.0f);
    const CarryHeading asked = CarryHeadingOf(world, hold.Carrier, aim);
    hold.Swing.Follow(asked, SwingLimitsOf(hold.Seen.MaxForce, hold.Mass, arm), SwingLimitsOf(lift, hold.Mass, arm), dt);

    const Vec3d velocity = CarrierVelocity(world, hold.Carrier, hold.CarrierAsked, hold.CarrierPlace, dt);
    const Vec3d origin = aim.Origin + velocity * dt;
    // At one metre a radian is a metre.
    hold.Origin.Follow(origin, velocity, SwingLimitsOf(hold.Seen.MaxForce, hold.Mass, 1.0f).Acceleration,
                       SwingLimitsOf(lift, hold.Mass, 1.0f).Acceleration, dt);
    const BodyTransform target = CarryTarget(hold.Seen, hold.Origin.Place, hold.Swing.Heading, hold.Bounds);
    hold.Asked = CarryTarget(hold.Seen, origin, asked, hold.Bounds).Position;
    const Vec3d toGoAt = (target.Position - hold.Target.Position) / dt;
    const Transform3f toBody = BetweenOf(world, hold.Way).ToBody;
    const auto turned = [&](const Vec3d& vector) { return toBody.Rotation.RotateVector(vector); };
    TakeAlong(hold.BodyPhysics, turned(hold.Velocity), turned(toGoAt));
    Simulation->SetDrivenPoseTarget(hold.Constraint,
                                    { .WorldFrame = Mapped(toBody, hold.Target),
                                      .LinearVelocity = turned(toGoAt),
                                      .AngularVelocity = turned(Vec3d::Up() * hold.Swing.Rate.Yaw) });
    hold.Target = target;
    hold.CarrierAsked = AskedOf(world, hold.Carrier);
    hold.CarrierPlace = PlaceOf(world, hold.Carrier);
    hold.Velocity = toGoAt;
}

void BodyCarrySystem::TakeAlong(PhysicsBodyId body, const Vec3d& before, const Vec3d& toGoAt)
{
    const Vec3d change = toGoAt - before;
    const float size = change.Dot(change);
    if (!(size > 0.0f))
        return;
    const Vec3d goes = Simulation->GetLinearVelocity(body);
    // One that a wall holds still has nothing to lose when its carrier stops.
    const float share = std::clamp((toGoAt - goes).Dot(change) / size, 0.0f, 1.0f);
    if (share > 0.0f)
        Simulation->SetLinearVelocity(body, goes + change * share);
}

void BodyCarrySystem::FollowThroughLinks(const World& world, std::span<const BodySweep> bodies)
{
    const LinkCrossings* crossings = world.TryGetResource<LinkCrossings>();
    for (Hold& hold : Holds)
        Follow(world, hold, crossings != nullptr ? std::span(crossings->Events) : std::span<const LinkCrossingEvent>{},
               bodies);
}

// A crossing that is not followed leaves its serial behind, and WhyEnded parts the two.
void BodyCarrySystem::Follow(const World& world, Hold& hold, std::span<const LinkCrossingEvent> crossings,
                             std::span<const BodySweep> bodies)
{
    AddEnteredBy(crossings, bodies, hold.Carrier, CarrierWentIn);
    const std::optional<LocalCollisionKey> bodyWent = EnteredBy(bodies, hold.Body);
    if (CarrierWentIn.empty() && !bodyWent)
        return;
    const std::optional<WayThroughLinks> way = WayAfter(CarrierWentIn, hold.Way, bodyWent);
    const std::optional<Transform3f> carried = MappingAlong(world, CarrierWentIn);
    if (!way || !carried)
        return;
    CarryInto(hold, *carried);
    hold.Way = *way;
    const auto followed = [&](std::uint32_t& serial, EntityId entity, std::size_t crossed) {
        if (RelocationSerialOf(world, entity) == serial + crossed)
            serial = RelocationSerialOf(world, entity);
    };
    followed(hold.CarrierSerial, hold.Carrier, CarrierWentIn.size());
    followed(hold.BodySerial, hold.Body, bodyWent ? 1u : 0u);
}

void BodyCarrySystem::End(World& world, const Hold& hold, CarryEnd reason)
{
    Release(hold);
    Tell(world, hold.Carrier, hold.Body, reason);
}

void BodyCarrySystem::Tell(World& world, EntityId carrier, EntityId body, CarryEnd reason)
{
    if (world.IsAlive(carrier))
        if (BodyCarry* carry = world.TryGet<BodyCarry>(carrier))
            carry->Body = {};
    if (Responses == nullptr)
        return;
    const CarryEnded ended{ .Carrier = world.IsAlive(carrier) ? carrier : EntityId{},
                            .Body = world.IsAlive(body) ? body : EntityId{},
                            .Reason = reason };
    for (const EntityId told : { ended.Carrier, ended.Body })
        if (told.IsValid())
            (void)Responses->Deliver(told, ended);
}

void BodyCarrySystem::Release(const Hold& hold)
{
    Simulation->RemoveConstraint(hold.Constraint);
    Overlapping.push_back({ hold.Carrier, hold.CarrierPhysics, hold.BodyPhysics });
}

// The carrier's own body is made again when its shape changes, and the new one meets everything.
void BodyCarrySystem::PassThrough(const World& world, Hold& hold)
{
    const PhysicsBodyId carrier = PhysicsOf(world, hold.Carrier);
    if (carrier == hold.CarrierPhysics)
        return;
    hold.CarrierPhysics = carrier;
    if (carrier.IsValid())
        Simulation->ExcludePair(carrier, hold.BodyPhysics, PairExclusion::Carried);
}

void BodyCarrySystem::MeetAgainWhenApart(const World& world)
{
    std::erase_if(Overlapping, [&](Passing& pair) {
        if (std::ranges::any_of(Holds, [&](const Hold& hold) {
                return hold.Carrier == pair.Carrier && hold.BodyPhysics == pair.Body;
            }))
            return true; // Taken up again.
        if (const PhysicsBodyId now = PhysicsOf(world, pair.Carrier); now.IsValid() && now != pair.CarrierPhysics)
        {
            pair.CarrierPhysics = now;
            Simulation->ExcludePair(now, pair.Body, PairExclusion::Carried);
        }
        if (Simulation->AreWithin(pair.CarrierPhysics, pair.Body, kApart))
            return false;
        Simulation->IncludePair(pair.CarrierPhysics, pair.Body, PairExclusion::Carried);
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

CarryReach BodyCarrySystem::ReachOf(const World& world, EntityId carrier, EntityId body) const
{
    return CarryReachOf(world, *Simulation, Movers != nullptr ? Movers->LocalCollision() : nullptr, carrier, body);
}

Vec3d BodyCarrySystem::AimAsBodySees(const World& world, EntityId carrier, EntityId body) const
{
    const auto held = std::ranges::find(Holds, carrier, &Hold::Carrier);
    const Quatf toBody = held != Holds.end() && held->Body == body
        ? BetweenOf(world, held->Way).ToBody.Rotation
        : ReachOf(world, carrier, body).Back.Rotation.Inverse();
    return toBody.RotateVector(AimOf(world, carrier).Direction);
}

PhysicsConstraintId BodyCarrySystem::ConstraintOf(EntityId carrier) const
{
    const auto found = std::ranges::find(Holds, carrier, &Hold::Carrier);
    return found != Holds.end() ? found->Constraint : PhysicsConstraintId{};
}
