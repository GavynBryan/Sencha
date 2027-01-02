#include <physics/BodiesAtApertures.h>

#include <ecs/World.h>
#include <math/geometry/3d/AabbDistance.h>
#include <math/geometry/3d/AabbTransform.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <ranges>
#include <utility>

namespace
{
    Aabb3d InTheWorld(const PhysicsWorld& physics, PhysicsBodyId body, const Aabb3d& local)
    {
        const BodyTransform pose = physics.GetBodyTransform(body);
        return TransformAabb(local, Transform3f{ pose.Position, pose.Rotation, Vec3d::One() }.ToMat4());
    }

    Vec3d LocalCentreOf(const PhysicsWorld& physics, PhysicsBodyId body)
    {
        const BodyTransform pose = physics.GetBodyTransform(body);
        return pose.Rotation.Conjugate().RotateVector(physics.GetMassProperties(body).CenterOfMass - pose.Position);
    }

    // Of the box the body turns with, which is tighter than its bounds in the world.
    ApertureInterval DepthOf(const PhysicsWorld& physics, PhysicsBodyId body, const ApertureFrame& frame)
    {
        const BodyTransform pose = physics.GetBodyTransform(body);
        const Quatf toBody = pose.Rotation.Conjugate();
        return BoxSupportInterval(physics.GetLocalBounds(body), toBody.RotateVector(frame.Origin - pose.Position),
                                  toBody.RotateVector(frame.Normal));
    }

    bool StandsIn(const PhysicsWorld& physics, PhysicsBodyId body, const ApertureFrame& frame)
    {
        return BoxStraddlesAperture(frame, InTheWorld(physics, body, physics.GetLocalBounds(body)))
            && DepthOf(physics, body, frame).Near < 0.0f;
    }

    // One that goes with a leader may be wholly past the plane while the leader is in front of it.
    bool StandsIn(const PhysicsWorld& physics, const BodyGroup& group, const ApertureFrame& frame)
    {
        return StandsIn(physics, group.Leader, frame) || std::ranges::any_of(group.Others, [&](PhysicsBodyId body) {
                   const BodyTransform pose = physics.GetBodyTransform(body);
                   return PlacedBoxReachesThroughAperture(frame, physics.GetLocalBounds(body),
                                                          Transform3f{ pose.Position, pose.Rotation, Vec3d::One() });
               });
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

const KeyedAperture* BodiesAtApertures::FindWatched(LocalCollisionKey key) const
{
    const auto found = std::ranges::find(Watched, key, &KeyedAperture::Key);
    return found != Watched.end() ? &*found : nullptr;
}

const ApertureFrame* BodiesAtApertures::FrameOf(LocalCollisionKey key) const
{
    const KeyedAperture* watched = FindWatched(key);
    return watched != nullptr ? &watched->Frame : nullptr;
}

const BodiesAtApertures::Stand* BodiesAtApertures::FindStand(EntityId entity) const
{
    const auto found = std::ranges::find(Standing, entity, &Stand::Entity);
    return found != Standing.end() ? &*found : nullptr;
}

void BodiesAtApertures::Gather(const World& world)
{
    Found.clear();
    for (const KeyedAperture& aperture : Watched)
        Physics.CollectLooseBodies(LocalCollisionReach(aperture.Frame), Found);
    Near.clear();
    for (const PhysicsBodyId body : Found)
        Near.push_back({ .Entity = UnpackEntity(Physics.GetUserData(body)), .Body = body });
    for (const Stand& stand : Standing)
        Near.push_back({ .Entity = stand.Entity, .Body = stand.Body });
    std::erase_if(Near, [&](Candidate& candidate) {
        const PhysicsBodyLink* link =
            world.IsAlive(candidate.Entity) ? world.TryGetIfRegistered<PhysicsBodyLink>(candidate.Entity) : nullptr;
        if (link == nullptr || link->Body != Physics.GroupOfBody(candidate.Body).Leader)
            return true;
        candidate.Body = link->Body;
        return false;
    });
    std::ranges::sort(Near, {}, &Candidate::Entity);
    const auto again = std::ranges::unique(Near, {}, &Candidate::Entity);
    Near.erase(again.begin(), again.end());
    std::erase_if(Standing, [&](const Stand& stand) {
        return std::ranges::find(Near, stand.Body, &Candidate::Body) == Near.end();
    });
    for (Candidate& candidate : Near)
    {
        candidate.Followed = Physics.IsFollowed(candidate.Body);
        candidate.Free = world.TryGetIfRegistered<Parent>(candidate.Entity) == nullptr
            && world.TryGet<LocalTransform>(candidate.Entity) != nullptr && !Physics.IsHeld(candidate.Body);
    }
}

Vec3d BodiesAtApertures::TravelOf(PhysicsBodyId body, float dt) const
{
    return Physics.GetLinearVelocity(body) * dt + Physics.GetFallAcceleration(body) * (dt * dt);
}

Aabb3d BodiesAtApertures::SweptBoxOf(PhysicsBodyId body, float dt) const
{
    const Aabb3d bounds = InTheWorld(Physics, body, Physics.GetLocalReach(body));
    const Vec3d centre = Physics.GetMassProperties(body).CenterOfMass;
    const Vec3d travel = TravelOf(body, dt);
    const float radius = (bounds.HalfExtent() + (bounds.Center() - centre)).Magnitude();
    const float turned = std::min(Physics.GetAngularVelocity(body).Magnitude() * dt, 1.0f) * radius;
    return GrownBy(bounds.ExpandedToInclude(Aabb3d(bounds.Min + travel, bounds.Max + travel)), Ahead + turned);
}

LocalCollisionMotion BodiesAtApertures::MotionOf(PhysicsBodyId body, float dt) const
{
    const BodyGroup group = Physics.GroupOfBody(body);
    Aabb3d swept = SweptBoxOf(group.Leader, dt);
    for (const PhysicsBodyId other : group.Others)
        swept.ExpandToInclude(SweptBoxOf(other, dt));
    return LocalCollisionMotion{ .Centre = Physics.GetMassProperties(group.Leader).CenterOfMass,
                                 .Swept = swept,
                                 .Probed = swept,
                                 .Up = Physics.GetUp(group.Leader) };
}

float BodiesAtApertures::DepthAfter(const BodyGroup& group, const ApertureFrame& frame, float dt) const
{
    return std::ranges::min(group.Bodies() | std::views::transform([&](PhysicsBodyId body) {
        return DepthOf(Physics, body, frame).Near + TravelOf(body, dt).Dot(frame.Normal);
    }));
}

bool BodiesAtApertures::IsOpenTo(const World& world, EntityId entity, LocalCollisionKey at) const
{
    const Stand* stand = FindStand(entity);
    const bool cameOut = stand != nullptr && stand->CameOut && stand->Aperture.Key == at;
    return cameOut || ClosedTo == nullptr || !ClosedTo(world, entity, at);
}

// The one it stands in, or else the one it is furthest into, or nearest to, at the end of the step.
std::optional<LocalCollisionKey> BodiesAtApertures::ApertureFor(const World& world, const Candidate& candidate,
                                                                const LocalCollisionMotion& motion, float dt) const
{
    const BodyGroup group = Physics.GroupOfBody(candidate.Body);
    const Stand* stand = FindStand(candidate.Entity);
    std::optional<LocalCollisionKey> nearest;
    float least = 0.0f;
    for (const KeyedAperture& aperture : Watched)
    {
        if (!BoxReachesApertureFromFront(aperture.Frame, motion.Centre, motion.Swept)
            || !IsOpenTo(world, candidate.Entity, aperture.Key))
            continue;
        if (stand != nullptr && stand->Aperture.Key == aperture.Key
            && StandsIn(Physics, group, aperture.Frame))
            return aperture.Key;
        const float ends = DepthAfter(group, aperture.Frame, dt);
        if (nearest && ends >= least)
            continue;
        nearest = aperture.Key;
        least = ends;
    }
    return nearest;
}

LocalCollisionChoice BodiesAtApertures::Choose(const World& world, const Candidate& candidate,
                                               const LocalCollisionMotion& motion, float dt) const
{
    const std::optional<LocalCollisionKey> at =
        candidate.Free ? ApertureFor(world, candidate, motion, dt) : std::nullopt;
    return at ? Sets.Choose(at, motion) : LocalCollisionChoice{};
}

void BodiesAtApertures::AskForReach(const World& world, float dt)
{
    bool asked = false;
    for (const Candidate& candidate : Near)
    {
        if (candidate.Followed)
            continue;
        const LocalCollisionMotion motion = MotionOf(candidate.Body, dt);
        const LocalCollisionChoice choice = Choose(world, candidate, motion, dt);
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
    InOpenings.clear();
    if (!WatchesAny())
        return;
    Gather(world);
    AskForReach(world, dt);
    for (const Candidate& candidate : Near)
    {
        // The machine that simulates it carries it across and stops it at a plane. Here it only shows at the far end.
        if (candidate.Followed)
            NoteInOpening(candidate.Body,
                          candidate.Free ? ApertureFor(world, candidate, MotionOf(candidate.Body, dt), dt)
                                         : std::nullopt);
        else
            Settle(world, candidate, dt);
    }
    for (const BodySweep& sweep : Swept)
        NoteInOpening(sweep.Body, sweep.At);
    Physics.SetBodiesInOpenings(InOpenings);
}

void BodiesAtApertures::NoteInOpening(PhysicsBodyId body, const std::optional<LocalCollisionKey>& aperture)
{
    const KeyedAperture* const at = aperture ? FindWatched(*aperture) : nullptr;
    if (at == nullptr || !at->Exit)
        return;
    for (const PhysicsBodyId going : Physics.GroupOfBody(body).Bodies())
        InOpenings.push_back({ .Body = going, .At = at->Key, .Entry = at->Frame, .Exit = *at->Exit });
}

void BodiesAtApertures::SetStaticCollision(PhysicsBodyId body, const StaticCollisionSource& source)
{
    for (const PhysicsBodyId going : Physics.GroupOfBody(body).Bodies())
        Physics.SetBodyStaticCollision(going, source);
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
    LocalCollisionMotion motion = MotionOf(candidate.Body, dt);
    LocalCollisionChoice choice = Choose(world, candidate, motion, dt);
    if (const Stand* stand = FindStand(candidate.Entity); stand != nullptr && !StillStands(*stand, motion, choice))
    {
        Leave(world, candidate, stand->Aperture.Frame);
        motion = MotionOf(candidate.Body, dt);
        choice = Choose(world, candidate, motion, dt);
    }
    if (choice.BeyondReach)
        Sets.CountBeyondReach();
    SetStaticCollision(candidate.Body, choice.Source);
    if (!candidate.Free)
        return;
    const std::optional<LocalCollisionKey> at = choice.Source.UsesLocalSet ? choice.At : std::nullopt;
    if (at && FindStand(candidate.Entity) == nullptr)
        Standing.push_back({ .Entity = candidate.Entity, .Body = candidate.Body, .Aperture = { *at, *FrameOf(*at) } });
    Swept.push_back(BodySweep{ .Entity = candidate.Entity,
                               .Body = candidate.Body,
                               .From = motion.Centre,
                               .To = motion.Centre,
                               .LocalCentre = LocalCentreOf(Physics, candidate.Body),
                               .At = at });
}

// What still reaches behind the plane would stand in the wall there.
void BodiesAtApertures::Leave(World& world, const Candidate& candidate, ApertureFrame frame)
{
    std::erase_if(Standing, [&](const Stand& stand) { return stand.Entity == candidate.Entity; });
    const BodyGroup group = Physics.GroupOfBody(candidate.Body);
    if (!StandsIn(Physics, group, frame))
        return;
    MoveOut(world, candidate, frame, ApertureStandOff(frame) - DepthAfter(group, frame, 0.0f));
    ++PutInFront_;
}

void BodiesAtApertures::MoveOut(World& world, const Candidate& candidate, const ApertureFrame& frame, float distance)
{
    const auto notInto = [&](const Vec3d& velocity) {
        return velocity - frame.Normal * std::min(velocity.Dot(frame.Normal), 0.0f);
    };
    for (const PhysicsBodyId going : Physics.GroupOfBody(candidate.Body).Bodies())
    {
        const BodyTransform pose = Physics.GetBodyTransform(going);
        const Vec3d velocity = notInto(Physics.GetLinearVelocity(going));
        Physics.SetBodyTransform(going, pose.Position + frame.Normal * distance, pose.Rotation);
        Physics.SetLinearVelocity(going, velocity);
    }
    if (LocalTransform* local = candidate.Free ? world.TryGet<LocalTransform>(candidate.Entity) : nullptr)
        local->Value.Position = Physics.GetBodyTransform(candidate.Body).Position;
    if (RigidBody* body = world.TryGet<RigidBody>(candidate.Entity))
        body->LinearVelocity = Physics.GetLinearVelocity(candidate.Body);
}

void BodiesAtApertures::AfterStep()
{
    for (BodySweep& sweep : Swept)
        sweep.To = Physics.GetMassProperties(sweep.Body).CenterOfMass;
}

const KeyedAperture* BodiesAtApertures::OpeningOf(EntityId entity) const
{
    const Stand* stand = FindStand(entity);
    return stand != nullptr ? &stand->Aperture : nullptr;
}

void BodiesAtApertures::CameOutOf(EntityId entity, const KeyedAperture& exit)
{
    const auto sweep = std::ranges::find(Swept, entity, &BodySweep::Entity);
    if (sweep != Swept.end())
        sweep->CameOut = exit.Key;
    const auto stand = std::ranges::find(Standing, entity, &Stand::Entity);
    if (stand == Standing.end())
        return;
    stand->Aperture = exit;
    stand->CameOut = true;
    SetStaticCollision(stand->Body, Sets.Find(exit.Key).value_or(StaticCollisionSource{}));
    for (const PhysicsBodyId going : Physics.GroupOfBody(stand->Body).Bodies())
        Physics.BodyCameThrough(going);
}

void BodiesAtApertures::HoldInFront(World& world, const BodySweep& body, const ApertureFrame& frame)
{
    const Vec3d centre = Physics.GetMassProperties(body.Body).CenterOfMass;
    MoveOut(world, { .Entity = body.Entity, .Body = body.Body, .Free = true }, frame,
            ApertureStandOff(frame) - ApertureSignedDistance(frame, centre));
}
