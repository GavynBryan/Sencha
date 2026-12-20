#include <physics/BodiesAtApertures.h>

#include <ecs/World.h>
#include <math/geometry/3d/AabbTransform.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    Aabb3d Grown(const Aabb3d& box, float by)
    {
        return Aabb3d(box.Min - Vec3d(by, by, by), box.Max + Vec3d(by, by, by));
    }

    Aabb3d BoundsOf(const PhysicsWorld& physics, PhysicsBodyId body)
    {
        const BodyTransform pose = physics.GetBodyTransform(body);
        return TransformAabb(physics.GetLocalBounds(body),
                             Transform3f{ pose.Position, pose.Rotation, Vec3d::One() }.ToMat4());
    }

    // The margin with which BoxWithinApertureReach holds the box, in whole metres so that a body
    // coming nearer does not have the sets built again and again.
    float ReachThatHolds(const ApertureFrame& frame, const Aabb3d& box)
    {
        const ApertureInterval depth = BoxSupportInterval(box, frame.Origin, frame.Normal);
        const ApertureInterval across = BoxSupportInterval(box, frame.Origin, frame.Right);
        const ApertureInterval up = BoxSupportInterval(box, frame.Origin, frame.Up);
        return std::ceil(std::max({ -depth.Near, depth.Far, std::max(-across.Near, across.Far) - frame.HalfExtents.X,
                                    std::max(-up.Near, up.Far) - frame.HalfExtents.Y }));
    }
}

BodiesAtApertures::BodiesAtApertures(PhysicsWorld& physics, LocalCollisionSets& sets)
    : Physics(physics)
    , Sets(sets)
{
}

const ApertureFrame* BodiesAtApertures::FrameOf(LocalCollisionKey key) const
{
    const auto found = std::ranges::find(Watched, key, &ApertureAt::Key);
    return found != Watched.end() ? &found->Frame : nullptr;
}

const BodiesAtApertures::Stand* BodiesAtApertures::FindStand(EntityId entity) const
{
    const auto found = std::ranges::find(Standing, entity, &Stand::Entity);
    return found != Standing.end() ? &*found : nullptr;
}

void BodiesAtApertures::Gather(const World& world)
{
    Found.clear();
    for (const ApertureAt& aperture : Watched)
        Physics.CollectDynamicBodies(LocalCollisionReach(aperture.Frame), Found);
    Near.clear();
    for (const PhysicsBodyId body : Found)
        Near.push_back({ .Entity = UnpackEntity(Physics.GetUserData(body)), .Body = body });
    for (const Stand& stand : Standing)
        Near.push_back({ .Entity = stand.Entity, .Body = stand.Body });
    std::erase_if(Near, [&](const Candidate& candidate) {
        const PhysicsBodyLink* link =
            world.IsAlive(candidate.Entity) ? world.TryGetIfRegistered<PhysicsBodyLink>(candidate.Entity) : nullptr;
        return link == nullptr || link->Body != candidate.Body;
    });
    std::ranges::sort(Near, {}, &Candidate::Entity);
    const auto again = std::ranges::unique(Near, {}, &Candidate::Entity);
    Near.erase(again.begin(), again.end());
    std::erase_if(Standing, [&](const Stand& stand) {
        return std::ranges::find(Near, stand.Body, &Candidate::Body) == Near.end();
    });
    for (Candidate& candidate : Near)
        candidate.Free = world.TryGetIfRegistered<Parent>(candidate.Entity) == nullptr
            && world.TryGet<LocalTransform>(candidate.Entity) != nullptr && !Physics.IsConstrained(candidate.Body);
}

LocalCollisionMotion BodiesAtApertures::MotionOf(const World& world, PhysicsBodyId body, float dt) const
{
    const Aabb3d bounds = BoundsOf(Physics, body);
    const Vec3d centre = Physics.GetMassProperties(body).CenterOfMass;
    const Gravity gravity = GravityOf(world);
    const Vec3d travel = Physics.GetLinearVelocity(body) * dt
        + gravity.Acceleration() * (Physics.GetGravityScale(body) * dt * dt);
    const float radius = (bounds.HalfExtent() + (bounds.Center() - centre)).Magnitude();
    const float turned = std::min(Physics.GetAngularVelocity(body).Magnitude() * dt, 1.0f) * radius;
    const Aabb3d swept =
        Grown(bounds.ExpandedToInclude(Aabb3d(bounds.Min + travel, bounds.Max + travel)), Ahead + turned);
    return LocalCollisionMotion{ .Centre = centre, .Swept = swept, .Probed = swept, .Up = gravity.Up };
}

LocalCollisionChoice BodiesAtApertures::Choose(const World& world, const Candidate& candidate,
                                               const LocalCollisionMotion& motion) const
{
    if (!candidate.Free)
        return {};
    const Stand* stand = FindStand(candidate.Entity);
    const auto closed = [&](LocalCollisionKey at, const ApertureFrame&) {
        const bool cameOut = stand != nullptr && stand->CameOut && stand->Aperture.Key == at;
        return FrameOf(at) == nullptr || (ClosedTo != nullptr && !cameOut && ClosedTo(world, candidate.Entity, at));
    };
    return Sets.Choose(stand != nullptr ? std::optional(stand->Aperture.Key) : std::nullopt, motion, std::cref(closed));
}

void BodiesAtApertures::AskForReach(const World& world, float dt)
{
    bool asked = false;
    for (const Candidate& candidate : Near)
    {
        const LocalCollisionMotion motion = MotionOf(world, candidate.Body, dt);
        const LocalCollisionChoice choice = Choose(world, candidate, motion);
        if (!choice.BeyondReach)
            continue;
        Sets.AskReach(choice.At->Link, ReachThatHolds(*FrameOf(*choice.At), motion.Probed));
        asked = true;
    }
    if (asked)
        (void)Sets.BuildPending();
}

void BodiesAtApertures::BeforeStep(World& world, float dt)
{
    Swept.clear();
    if (!WatchesAny())
        return;
    Gather(world);
    AskForReach(world, dt);
    for (const Candidate& candidate : Near)
        Settle(world, candidate, dt);
}

bool BodiesAtApertures::StillStands(const Stand& stand, const LocalCollisionMotion& motion,
                                    const LocalCollisionChoice& choice) const
{
    const ApertureFrame* frame = FrameOf(stand.Aperture.Key);
    return frame != nullptr && *frame == stand.Aperture.Frame && choice.Source.UsesLocalSet
        && choice.At == stand.Aperture.Key
        && BoxReachesApertureFromFront(stand.Aperture.Frame, motion.Centre, motion.Swept);
}

void BodiesAtApertures::Settle(World& world, const Candidate& candidate, float dt)
{
    LocalCollisionMotion motion = MotionOf(world, candidate.Body, dt);
    LocalCollisionChoice choice = Choose(world, candidate, motion);
    if (const Stand* stand = FindStand(candidate.Entity); stand != nullptr && !StillStands(*stand, motion, choice))
    {
        Leave(world, candidate, stand->Aperture.Frame);
        motion = MotionOf(world, candidate.Body, dt);
        choice = Choose(world, candidate, motion);
    }
    if (choice.BeyondReach)
        Sets.CountBeyondReach();
    Physics.SetBodyStaticCollision(candidate.Body, choice.Source);
    if (!candidate.Free)
        return;
    const std::optional<LocalCollisionKey> at = choice.Source.UsesLocalSet ? choice.At : std::nullopt;
    if (at && FindStand(candidate.Entity) == nullptr)
        Standing.push_back({ .Entity = candidate.Entity, .Body = candidate.Body, .Aperture = { *at, *FrameOf(*at) } });
    Swept.push_back(BodySweep{ .Entity = candidate.Entity,
                               .Body = candidate.Body,
                               .From = motion.Centre,
                               .To = motion.Centre,
                               .At = at });
}

// What still reaches behind the plane would stand in the wall there.
void BodiesAtApertures::Leave(World& world, const Candidate& candidate, ApertureFrame frame)
{
    std::erase_if(Standing, [&](const Stand& stand) { return stand.Entity == candidate.Entity; });
    const Aabb3d bounds = BoundsOf(Physics, candidate.Body);
    if (!BoxStraddlesAperture(frame, bounds))
        return;
    MoveOut(world, candidate, frame,
            ApertureStandOff(frame) - BoxSupportInterval(bounds, frame.Origin, frame.Normal).Near);
    ++PutInFront_;
}

void BodiesAtApertures::MoveOut(World& world, const Candidate& candidate, const ApertureFrame& frame, float distance)
{
    const auto notInto = [&](const Vec3d& velocity) {
        return velocity - frame.Normal * std::min(velocity.Dot(frame.Normal), 0.0f);
    };
    const BodyTransform pose = Physics.GetBodyTransform(candidate.Body);
    const Vec3d position = pose.Position + frame.Normal * distance;
    const Vec3d velocity = notInto(Physics.GetLinearVelocity(candidate.Body));
    Physics.SetBodyTransform(candidate.Body, position, pose.Rotation);
    Physics.SetLinearVelocity(candidate.Body, velocity);
    if (LocalTransform* local = candidate.Free ? world.TryGet<LocalTransform>(candidate.Entity) : nullptr)
        local->Value.Position = position;
    if (RigidBody* body = world.TryGet<RigidBody>(candidate.Entity))
        body->LinearVelocity = velocity;
}

void BodiesAtApertures::AfterStep()
{
    for (BodySweep& sweep : Swept)
        sweep.To = Physics.GetMassProperties(sweep.Body).CenterOfMass;
}

void BodiesAtApertures::CameOutOf(EntityId entity, const ApertureAt& exit)
{
    const auto stand = std::ranges::find(Standing, entity, &Stand::Entity);
    if (stand == Standing.end())
        return;
    stand->Aperture = exit;
    stand->CameOut = true;
}

void BodiesAtApertures::HoldInFront(World& world, const BodySweep& body, const ApertureFrame& frame)
{
    const Vec3d centre = Physics.GetMassProperties(body.Body).CenterOfMass;
    MoveOut(world, { .Entity = body.Entity, .Body = body.Body, .Free = true }, frame,
            ApertureStandOff(frame) - ApertureSignedDistance(frame, centre));
}
