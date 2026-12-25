#include <carry/BodyCarrySystem.h>

#include <app/GameContexts.h>
#include <authored/AuthoredEventDispatcher.h>
#include <carry/CarryHold.h>
#include <controller/Aim.h>
#include <ecs/World.h>
#include <math/IsFinite.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MotionChannels.h>
#include <physics/BodiesAtApertures.h>
#include <physics/CharacterMoverPool.h>
#include <physics/LinkPath.h>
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
#include <zone/OwnedRay.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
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

// How the carrier's space and its body's relate. The defaults are for one held with no link between.
struct HoldLink
{
    Transform3f ToBody = Transform3f::Identity();
    Transform3f ToCarrier = Transform3f::Identity();
    const ApertureFrame* Opening = nullptr; // on the carrier's side
};

const ResolvedLink* FindActiveLink(const World& world, LinkId id)
{
    const ResolvedLinks* links = world.TryGetResource<ResolvedLinks>();
    return links != nullptr ? links->Find(id) : nullptr;
}

// None when the link it is held through is no longer active.
std::optional<HoldLink> HoldLinkOf(const World& world, const std::optional<LocalCollisionKey>& throughLink)
{
    if (!throughLink)
        return HoldLink{};
    const ResolvedLink* link = FindActiveLink(world, throughLink->Link);
    if (link == nullptr)
        return std::nullopt;
    return HoldLink{ .ToBody = MappingFrom(*link, throughLink->Side),
                     .ToCarrier = MappingFrom(*link, OtherSide(throughLink->Side)),
                     .Opening = EndOf(*link, throughLink->Side).Frame };
}

BodyTransform TransformPose(const Transform3f& mapping, const BodyTransform& pose)
{
    return { mapping.TransformPoint(pose.Position), (mapping.Rotation * pose.Rotation).Normalized() };
}

// Whether the line from the aim to the body still passes the opening it is held through. One dragged past the
// opening's edge is not held any more.
bool LinePassesOpening(const HoldLink& link, const Vec3d& origin, const Vec3d& middle, float radius)
{
    return link.Opening == nullptr || CrossApertureFromFront(*link.Opening, origin, middle, radius).has_value();
}

std::optional<LocalCollisionKey> ApertureBodyEntered(std::span<const BodySweep> bodies, EntityId body)
{
    const auto sweep = std::ranges::find(bodies, body, &BodySweep::Entity);
    return sweep != bodies.end() ? OtherEnd(sweep->CameOut) : std::nullopt;
}

// In the order it entered them. A carrier is a character or a body.
std::vector<LocalCollisionKey> AperturesCarrierEntered(std::span<const LinkCrossingEvent> crossings,
                                                       std::span<const BodySweep> bodies, EntityId carrier)
{
    std::vector<LocalCollisionKey> entered;
    for (const LinkCrossingEvent& crossing : crossings)
        if (crossing.Entity == carrier && crossing.Kind == LinkCrossingEventKind::Committed
            && crossing.Origin == LinkCrossingOrigin::Live)
            entered.push_back({ crossing.Link, crossing.Entered });
    if (const std::optional<LocalCollisionKey> asBody = ApertureBodyEntered(bodies, carrier))
        entered.push_back(*asBody);
    return entered;
}

// None when it passes too many links to follow.
std::optional<LinkPath> PathAfterCrossings(std::span<const LocalCollisionKey> carrierEntered,
                                           const std::optional<LocalCollisionKey>& throughLink,
                                           const std::optional<LocalCollisionKey>& bodyEntered)
{
    LinkPath path;
    // Back to where the carrier was, on to where the body was, and after the body.
    for (const LocalCollisionKey& entered : std::views::reverse(carrierEntered))
        if (!path.Append(OtherEnd(entered)))
            return std::nullopt;
    if (!path.Append(throughLink) || !path.Append(bodyEntered))
        return std::nullopt;
    return path;
}

// None when one of the links is gone.
std::optional<Transform3f> MappingAlong(const World& world, std::span<const LocalCollisionKey> entered)
{
    Transform3f mapping = Transform3f::Identity();
    for (const LocalCollisionKey& aperture : entered)
    {
        const ResolvedLink* link = FindActiveLink(world, aperture.Link);
        if (link == nullptr)
            return std::nullopt;
        mapping = MappingFrom(*link, aperture.Side) * mapping;
    }
    return mapping;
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
    const bool places = std::isfinite(carry.Distance) && std::isfinite(carry.BreakDistance) && IsFinite(carry.Turn)
        && carry.Turn.Length() > 0.0f;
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
    , Events(services.Events)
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
                   return change.Partition == world.GetEntityPartition(entity) && change.LeavesPhysics();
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
    // First, so that every hold left is still the one its carrier asks for.
    EndHolds(world, dt);
    SettleClaims(world);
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
        Claims.push_back({ carrier, body, CanNeverBegin(readable, body, carry) });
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

bool BodyCarrySystem::IsInLine(const World& world, const Hold& hold, const Vec3d& middle) const
{
    const Aim aim = AimOf(world, hold.Carrier);
    const HoldLink held = HoldLinkOf(world, hold.ThroughLink).value_or(HoldLink{});
    return LinePassesOpening(held, aim.Origin, middle, hold.Bounds.HalfExtent().Magnitude())
        || RayStartFromOwner(world, hold.Carrier, aim.Origin, aim.Direction, LocalCollision()).IsPast(*hold.ThroughLink);
}

std::optional<CarryEnd> BodyCarrySystem::WhyEnded(const World& world, Hold& hold, float dt) const
{
    if (!world.IsAlive(hold.Carrier) || !world.IsAlive(hold.Body))
        return CarryEnd::Gone;
    const std::optional<HoldLink> held = HoldLinkOf(world, hold.ThroughLink);
    if (!held || RelocationSerialOf(world, hold.Carrier) != hold.CarrierSerial
        || RelocationSerialOf(world, hold.Body) != hold.BodySerial)
        return CarryEnd::Parted;
    const PhysicsBodyLink* link = world.TryGet<PhysicsBodyLink>(hold.Body);
    const RigidBody* body = world.TryGet<RigidBody>(hold.Body);
    if (link == nullptr || link->Body != hold.BodyPhysics || body == nullptr || body->Motion != BodyMotion::Dynamic)
        return CarryEnd::Gone;

    const Vec3d middle =
        held->ToCarrier.TransformPoint(MiddleOf(Simulation->GetBodyTransform(hold.BodyPhysics), hold.Bounds));
    const float off = (middle - hold.Asked).Magnitude();
    const bool coming = off < hold.Off - kComing * dt;
    hold.Off = off;
    if (off <= hold.Seen.BreakDistance && IsInLine(world, hold, middle))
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
    hold.ThroughLink = ReachOf(world, carrier, body).EntryAperture;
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
        hold.Mass * std::abs(Simulation->GetGravityScale(hold.BodyPhysics)) * WorldGravityOf(world).Strength;
    const float lift = std::max(hold.Seen.MaxForce - weight, 0.0f);
    const CarryHeading asked = CarryHeadingOf(world, hold.Carrier, aim);
    hold.Swing.Follow(asked, SwingLimitsOf(hold.Seen.MaxForce, hold.Mass, arm), SwingLimitsOf(lift, hold.Mass, arm),
                      dt);

    const Vec3d velocity = CarrierVelocity(world, hold.Carrier, hold.CarrierAsked, hold.CarrierPlace, dt);
    const Vec3d origin = aim.Origin + velocity * dt;
    // At one metre a radian is a metre.
    hold.Origin.Follow(origin, velocity, SwingLimitsOf(hold.Seen.MaxForce, hold.Mass, 1.0f).Acceleration,
                       SwingLimitsOf(lift, hold.Mass, 1.0f).Acceleration, dt);
    const BodyTransform target = CarryTarget(hold.Seen, hold.Origin.Place, hold.Swing.Heading, hold.Bounds);
    hold.Asked = CarryTarget(hold.Seen, origin, asked, hold.Bounds).Position;
    const Vec3d targetVelocity = (target.Position - hold.Target.Position) / dt;
    const Transform3f toBody = HoldLinkOf(world, hold.ThroughLink).value_or(HoldLink{}).ToBody;
    const auto inBodySpace = [&](const Vec3d& vector) { return toBody.Rotation.RotateVector(vector); };
    TakeAlong(hold.BodyPhysics, inBodySpace(hold.Velocity), inBodySpace(targetVelocity));
    Simulation->SetDrivenPoseTarget(hold.Constraint,
                                    { .WorldFrame = TransformPose(toBody, hold.Target),
                                      .LinearVelocity = inBodySpace(targetVelocity),
                                      .AngularVelocity = inBodySpace(Vec3d::Up() * hold.Swing.Rate.Yaw) });
    hold.Target = target;
    hold.CarrierAsked = AskedOf(world, hold.Carrier);
    hold.CarrierPlace = PlaceOf(world, hold.Carrier);
    hold.Velocity = targetVelocity;
}

void BodyCarrySystem::TakeAlong(PhysicsBodyId body, const Vec3d& lastTargetVelocity, const Vec3d& targetVelocity)
{
    const Vec3d change = targetVelocity - lastTargetVelocity;
    const float size = change.Dot(change);
    if (!(size > 0.0f))
        return;
    const Vec3d velocity = Simulation->GetLinearVelocity(body);
    // One that a wall holds still has nothing to lose when its carrier stops.
    const float share = std::clamp((targetVelocity - velocity).Dot(change) / size, 0.0f, 1.0f);
    if (share > 0.0f)
        Simulation->SetLinearVelocity(body, velocity + change * share);
}

void BodyCarrySystem::FollowThroughLinks(const World& world, std::span<const BodySweep> bodies)
{
    const LinkCrossings* crossings = world.TryGetResource<LinkCrossings>();
    for (Hold& hold : Holds)
        Follow(world, hold, crossings != nullptr ? std::span(crossings->Events) : std::span<const LinkCrossingEvent>{},
               bodies);
}

// A hold it leaves unchanged is parted by WhyEnded, which sees that one of the two was relocated.
void BodyCarrySystem::Follow(const World& world, Hold& hold, std::span<const LinkCrossingEvent> crossings,
                             std::span<const BodySweep> bodies)
{
    const std::vector<LocalCollisionKey> carrierEntered = AperturesCarrierEntered(crossings, bodies, hold.Carrier);
    const std::optional<LocalCollisionKey> bodyEntered = ApertureBodyEntered(bodies, hold.Body);
    if (carrierEntered.empty() && !bodyEntered)
        return;

    // Any other count means a teleport came too, or that the crossing was made before the hold began.
    const std::uint32_t carrierSerial = RelocationSerialOf(world, hold.Carrier);
    const std::uint32_t bodySerial = RelocationSerialOf(world, hold.Body);
    if (carrierSerial != hold.CarrierSerial + carrierEntered.size()
        || bodySerial != hold.BodySerial + (bodyEntered ? 1u : 0u))
        return;

    const std::optional<LinkPath> path = PathAfterCrossings(carrierEntered, hold.ThroughLink, bodyEntered);
    const std::optional<Transform3f> carrierMapping = MappingAlong(world, carrierEntered);
    if (!path || path->Hops().size() > 1 || !carrierMapping)
        return;

    if (!carrierEntered.empty())
        hold.TransformCarrierSpace(*carrierMapping);
    hold.ThroughLink = path->Hops().empty() ? std::nullopt : std::optional(path->Hops().front());
    hold.CarrierSerial = carrierSerial;
    hold.BodySerial = bodySerial;
}

void BodyCarrySystem::Hold::TransformCarrierSpace(const Transform3f& mapping)
{
    const auto turned = [&](const Vec3d& vector) { return mapping.Rotation.RotateVector(vector); };
    Target = TransformPose(mapping, Target);
    Asked = mapping.TransformPoint(Asked);
    Origin.Place = mapping.TransformPoint(Origin.Place);
    Origin.Catching = turned(Origin.Catching);
    CarrierPlace = mapping.TransformPoint(CarrierPlace);
    CarrierAsked = turned(CarrierAsked);
    Velocity = turned(Velocity);
    // As the carrier's aim is turned, so the body is asked for the place it was.
    const AimAngles heading = TurnAim({ Swing.Heading.Yaw, Swing.Heading.Pitch }, mapping.Rotation).Aim;
    Swing.Heading = { heading.Yaw, heading.Pitch };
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
    if (Events == nullptr)
        return;
    const CarryEnded ended{ .Carrier = world.IsAlive(carrier) ? carrier : EntityId{},
                            .Body = world.IsAlive(body) ? body : EntityId{},
                            .Reason = reason };
    (void)Events->AnnounceAtEach(std::array{ ended.Carrier, ended.Body }, ended);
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

const LocalCollisionSets* BodyCarrySystem::LocalCollision() const
{
    return Movers != nullptr ? Movers->LocalCollision() : nullptr;
}

CarryReach BodyCarrySystem::ReachOf(const World& world, EntityId carrier, EntityId body) const
{
    return CarryReachOf(world, *Simulation, LocalCollision(), carrier, body);
}

Vec3d BodyCarrySystem::AimInBodySpace(const World& world, EntityId carrier, EntityId body) const
{
    const Vec3d aimed = AimOf(world, carrier).Direction;
    const auto hold = std::ranges::find(Holds, carrier, &Hold::Carrier);
    if (hold != Holds.end() && hold->Body == body)
        return HoldLinkOf(world, hold->ThroughLink).value_or(HoldLink{}).ToBody.Rotation.RotateVector(aimed);
    // Taken up this tick, it is held from the next physics step on.
    return ReachOf(world, carrier, body).BodyToCarrier.Inverse().RotateVector(aimed);
}

PhysicsConstraintId BodyCarrySystem::ConstraintOf(EntityId carrier) const
{
    const auto found = std::ranges::find(Holds, carrier, &Hold::Carrier);
    return found != Holds.end() ? found->Constraint : PhysicsConstraintId{};
}
