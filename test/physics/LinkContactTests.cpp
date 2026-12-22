// Moving bodies that touch through a link (docs/physics/rigid-bodies.md, "Contacts through a link").

#include "ContactScene.h"
#include "LinkedRooms.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace LinkCrossingTest;
using far_places::Facing;
using far_places::TurnedDegrees;

constexpr float kTurns[] = { 0.0f, 90.0f, 180.0f };

// Two doors in two walls, the second turned about up.
Facing WallsTurned(float degrees)
{
    return { "walls", TurnedDegrees(0.0f, 0.0f), TurnedDegrees(degrees, 0.0f) };
}

// Two openings that differ by how far one is tipped over: a wall, a floor, a wall upside down.
Facing WallTipped(float degrees)
{
    return { "tipped", TurnedDegrees(0.0f, 0.0f), TurnedDegrees(0.0f, degrees) };
}

// A floor that opens into a ceiling, turned about up, so that weight points one way on both sides.
Facing FloorOverCeiling(float degrees)
{
    return { "floor over ceiling", TurnedDegrees(0.0f, 90.0f), TurnedDegrees(degrees, -90.0f) };
}

enum class In : std::uint8_t
{
    Room,
    Hall,
};

struct Box
{
    In Side = In::Room;
    // In the door's own axes: right, up and back behind its plane.
    Vec3d At = Vec3d::Zero();
    Vec3d Velocity = Vec3d::Zero();
    Vec3d Half{ 0.25f, 0.25f, 0.25f };
    float Mass = 10.0f;
    float Friction = kDefaultBodyFriction;
    float Bounce = 0.0f;
    float GravityScale = 0.0f;
};

struct LinkedBoxes : LinkedRooms
{
    explicit LinkedBoxes(const Facing& facing)
        : LinkedRooms(facing, Vec3d::Zero(), far_places::HallDoorBeside(Vec3d::Zero()))
    {
    }

    const Quatf& Turned(In side) const { return side == In::Room ? Faces.RoomRotation : Faces.HallRotation; }
    Vec3d Inside(In side, const Vec3d& local) const { return side == In::Room ? InTheRoom(local) : InTheHall(local); }

    EntityId Add(const Box& box)
    {
        RigidBody body;
        body.Motion = BodyMotion::Dynamic;
        body.Mass = box.Mass;
        body.GravityScale = box.GravityScale;
        body.LinearDamping = 0.0f;
        body.AngularDamping = 0.0f;
        body.LinearVelocity = Turned(box.Side).RotateVector(box.Velocity);
        const EntityId entity =
            Body(CollisionShape::MakeBox(box.Half), { Inside(box.Side, box.At), Turned(box.Side), Vec3d::One() }, body,
                 box.Side == In::Room ? kRoom : kHall);
        Collider& collider = *Runtime.Entities().TryGet<Collider>(entity);
        collider.Friction = box.Friction;
        collider.Restitution = box.Bounce;
        return entity;
    }

    // A platform in the hall that only its own velocity moves, by the plane of the hall's door.
    PhysicsBodyId AddPlatform(const Vec3d& at, const Vec3d& half)
    {
        BodyDesc platform;
        platform.Shape = CollisionShape::MakeBox(half);
        platform.Position = InTheHall(at);
        platform.Rotation = Faces.HallRotation;
        platform.Motion = BodyMotion::Kinematic;
        platform.Layer = CollisionLayer::Moving;
        return Physics.AddBody(platform);
    }

    void Step(int ticks = 1)
    {
        for (int tick = 0; tick < ticks; ++tick)
        {
            StepBodies();
            MostContacts = std::max(MostContacts, Physics.LinkContactCount());
            for (const ContactEvent& event : Physics.ContactEvents())
                Events.push_back(event);
        }
    }

    bool IsInTheRoom(EntityId box) { return Runtime.Entities().GetEntityPartition(box) == PartitionOf(kRoom); }
    // Everything as the hall sees it, with what is in the room where it would come out.
    BodyTransform PoseInTheHall(EntityId box)
    {
        const BodyTransform pose = Physics.GetBodyTransform(BodyOf(box));
        const Transform3f& through = Door().AToB;
        return IsInTheRoom(box)
            ? BodyTransform{ through.TransformPoint(pose.Position), through.Rotation * pose.Rotation }
            : pose;
    }
    Vec3d TurnedToTheHall(EntityId box, const Vec3d& direction)
    {
        return IsInTheRoom(box) ? Door().AToB.Rotation.RotateVector(direction) : direction;
    }
    Vec3d VelocityInTheHall(EntityId box) { return TurnedToTheHall(box, VelocityOf(box)); }
    Vec3d SpinInTheHall(EntityId box) { return TurnedToTheHall(box, Physics.GetAngularVelocity(BodyOf(box))); }
    // Metres in front of the hall's door.
    float Out(EntityId box) { return ApertureSignedDistance(Door().FrameB, PoseInTheHall(box).Position); }

    std::uint32_t MostContacts = 0;
    std::vector<ContactEvent> Events;
};

// What two boxes have between them, as the hall sees it, about the middle of its door.
struct Motion
{
    Vec3d Linear = Vec3d::Zero();
    Vec3d Angular = Vec3d::Zero();
    double Energy = 0.0;
};

Vec3d AngularMomentumOf(const Box& box, const Quatf& rotation, const Vec3d& spin)
{
    const Vec3d square(box.Half.X * box.Half.X, box.Half.Y * box.Half.Y, box.Half.Z * box.Half.Z);
    const float third = box.Mass / 3.0f;
    const Vec3d local = rotation.Conjugate().RotateVector(spin);
    return rotation.RotateVector(Vec3d(third * (square.Y + square.Z) * local.X, third * (square.X + square.Z) * local.Y,
                                       third * (square.X + square.Y) * local.Z));
}

struct Collision
{
    Box First;
    Box Second;
};

Motion MotionOf(LinkedBoxes& rooms, const Collision& of, EntityId first, EntityId second)
{
    Motion sum;
    for (const auto& [entity, box] : { std::pair(first, of.First), std::pair(second, of.Second) })
    {
        const BodyTransform pose = rooms.PoseInTheHall(entity);
        const Vec3d velocity = rooms.VelocityInTheHall(entity);
        const Vec3d spin = rooms.SpinInTheHall(entity);
        const Vec3d turning = AngularMomentumOf(box, pose.Rotation, spin);
        sum.Linear += velocity * box.Mass;
        sum.Angular += (pose.Position - rooms.HallDoor).Cross(velocity * box.Mass) + turning;
        sum.Energy += 0.5 * (box.Mass * velocity.SqrMagnitude() + spin.Dot(turning));
    }
    return sum;
}

// 1 kg reaching through, met by 2 kg in the hall, which stands in no opening or in the hall's own.
Collision MetHeadOn(float aside, bool secondInAnOpening)
{
    const float reach = secondInAnOpening ? 0.2f : 0.9f;
    const Box first{ .At = Vec3d(0.0f, 0.0f, reach - 1.0f),
                     .Velocity = Vec3d(0.0f, 0.0f, 0.8f),
                     .Half = Vec3d(0.25f, 0.25f, 1.0f),
                     .Mass = 1.0f };
    const Box second{ .Side = In::Hall,
                      .At = Vec3d(aside, 0.0f, -(reach + 0.25f + 0.13f)),
                      .Velocity = Vec3d(0.0f, 0.0f, 2.2f),
                      .Mass = 2.0f };
    return { first, second };
}

std::vector<Facing> EveryTurn()
{
    std::vector<Facing> turns;
    for (const float degrees : kTurns)
    {
        turns.push_back(WallsTurned(degrees));
        turns.push_back(WallTipped(degrees));
    }
    turns.push_back(far_places::Facings().back());
    return turns;
}

std::string Name(const Facing& facing, float number)
{
    return std::string(facing.Name) + " " + std::to_string(number);
}
} // namespace

TEST(LinkContact, ACollisionKeepsMomentum)
{
    float worstLinear = 0.0f;
    float worstAngular = 0.0f;
    double worstEnergy = 0.0;
    for (const Facing& facing : EveryTurn())
        for (const float aside : { 0.0f, 0.3f })
            for (const bool secondInAnOpening : { false, true })
                for (const float friction : { 0.0f, 0.5f })
                    for (const float bounce : { 0.0f, 1.0f })
                    {
                        SCOPED_TRACE(Name(facing, aside) + (secondInAnOpening ? " in an opening" : " in none")
                                     + " friction " + std::to_string(friction) + " bounce " + std::to_string(bounce));
                        LinkedBoxes rooms(facing);
                        Collision both = MetHeadOn(aside, secondInAnOpening);
                        both.First.Friction = both.Second.Friction = friction;
                        both.First.Bounce = bounce;
                        const EntityId first = rooms.Add(both.First);
                        const EntityId second = rooms.Add(both.Second);
                        rooms.Step();
                        const Motion before = MotionOf(rooms, both, first, second);
                        rooms.Step(9);
                        const Motion after = MotionOf(rooms, both, first, second);
                        ASSERT_EQ(rooms.Crossed(), 0u);
                        const Vec3d apart = rooms.VelocityInTheHall(second) - rooms.VelocityInTheHall(first);
                        const float parting = apart.Dot(rooms.Door().FrameB.Normal);
                        if (aside == 0.0f)
                        {
                            EXPECT_NEAR(parting, 3.0f * bounce, bounce > 0.0f ? 0.02f : 1e-3f);
                        }
                        worstLinear = std::max(worstLinear, (after.Linear - before.Linear).Magnitude());
                        worstAngular = std::max(worstAngular, (after.Angular - before.Angular).Magnitude());
                        EXPECT_NEAR((after.Linear - before.Linear).Magnitude(), 0.0f, 1e-4f);
                        EXPECT_NEAR((after.Angular - before.Angular).Magnitude(), 0.0f, 1e-4f);
                        if (friction > 0.0f || bounce < 1.0f)
                            continue;
                        worstEnergy = std::max(worstEnergy, std::abs(after.Energy / before.Energy - 1.0));
                        EXPECT_NEAR(after.Energy / before.Energy, 1.0, 0.02);
                    }
    std::cout << "[ measured ] linear " << worstLinear << " kg m/s, angular " << worstAngular << " kg m2/s, energy "
              << 100.0 * worstEnergy << " %\n";
}

namespace
{
// How long a crate that spins at 3 rad/s goes on, flat on another that stands in the floor's opening, or with both
// of them in the hall.
float SecondsUntilItStopsSpinning(float degrees, bool throughTheFloor)
{
    constexpr float kHalf = 0.25f;
    LinkedBoxes rooms(FloorOverCeiling(degrees));
    // Out from the hall's ceiling, which is the way up.
    const float lowerAt = throughTheFloor ? -0.1f : -3.0f;
    rooms.AddSolidBox(rooms.InTheHall(Vec3d(0.0f, 0.0f, lowerAt - kHalf - 0.25f)), Vec3d(1.0f, 1.0f, 0.25f),
                      rooms.Faces.HallRotation);
    (void)rooms.Add({ .Side = In::Hall, .At = Vec3d(0.0f, 0.0f, lowerAt), .GravityScale = 1.0f });
    const float upperAt = lowerAt + 2.0f * kHalf;
    Box spinning{ .At = Vec3d(0.0f, 0.0f, -upperAt), .GravityScale = 1.0f };
    if (!throughTheFloor)
    {
        spinning.Side = In::Hall;
        spinning.At.Z = upperAt;
    }
    const EntityId upper = rooms.Add(spinning);
    rooms.Step(30);
    rooms.Physics.SetAngularVelocity(rooms.BodyOf(upper), Vec3d(0.0f, 3.0f, 0.0f));
    int ticks = 0;
    while (ticks < 300 && std::abs(rooms.Physics.GetAngularVelocity(rooms.BodyOf(upper)).Y) > 0.05f)
    {
        rooms.Step();
        ++ticks;
    }
    return static_cast<float>(ticks) / 60.0f;
}

// One crate has gone down through the floor and stands on something in the hall with its top in the room.
// The other stands on that.
struct Standing : LinkedBoxes
{
    static constexpr float kHalf = 0.25f;
    static constexpr float kPokesOut = 0.15f;

    Standing(float degrees, float massOnTop)
        : LinkedBoxes(FloorOverCeiling(degrees))
    {
        const float lowerAt = kPokesOut - kHalf;
        AddSolidBox(InTheHall(Vec3d(0.0f, 0.0f, lowerAt - kHalf - 0.25f)), Vec3d(1.0f, 1.0f, 0.25f),
                    Faces.HallRotation);
        Lower = Add({ .Side = In::Hall, .At = Vec3d(0.1f, 0.0f, lowerAt), .GravityScale = 1.0f });
        Upper = Add({ .At = Vec3d(0.0f, 0.05f, -(kPokesOut + kHalf)), .Mass = massOnTop, .GravityScale = 1.0f });
    }

    float Overlap() { return 2.0f * kHalf - (Out(Lower) - Out(Upper)); }

    EntityId Lower{};
    EntityId Upper{};
};
} // namespace

TEST(LinkContact, ACrateStandsOnOneThatStandsInAFloorOpening)
{
    float worstSettling = 0.0f;
    float worstOverlap = 0.0f;
    int worstAsleep = 0;
    for (const float degrees : kTurns)
        for (const float massOnTop : { 10.0f, 50.0f })
            for (const bool nudgesUpper : { false, true })
            {
                SCOPED_TRACE(std::to_string(degrees) + " degrees, " + std::to_string(massOnTop) + " kg on top");
                Standing crates(degrees, massOnTop);
                crates.Step();
                const Vec3d upperBegan = crates.Centre(crates.Upper);
                const Vec3d lowerBegan = crates.Centre(crates.Lower);
                int asleep = 0;
                for (int tick = 0; tick < 180; ++tick)
                {
                    crates.Step();
                    const float settled = std::max(Vec3d::Distance(crates.Centre(crates.Upper), upperBegan),
                                                   Vec3d::Distance(crates.Centre(crates.Lower), lowerBegan));
                    worstSettling = std::max(worstSettling, settled);
                    worstOverlap = std::max(worstOverlap, crates.Overlap());
                    if (crates.Physics.IsBodyActive(crates.BodyOf(crates.Upper))
                        || crates.Physics.IsBodyActive(crates.BodyOf(crates.Lower)))
                        asleep = tick + 1;
                }
                worstAsleep = std::max(worstAsleep, asleep);
                EXPECT_LT(asleep, 120);
                EXPECT_EQ(crates.Physics.LinkContactCount(), 1u) << "kept while both sleep";
                const EntityId nudged = nudgesUpper ? crates.Upper : crates.Lower;
                crates.Physics.ApplyImpulse(crates.BodyOf(nudged), Vec3d(2.0f, 0.0f, 0.0f));
                crates.Step();
                EXPECT_TRUE(crates.Physics.IsBodyActive(crates.BodyOf(crates.Upper)));
                EXPECT_TRUE(crates.Physics.IsBodyActive(crates.BodyOf(crates.Lower)));
            }
    EXPECT_LT(worstSettling, 0.025f);
    EXPECT_LT(worstOverlap, 0.03f);
    std::cout << "[ measured ] settling " << worstSettling << " m, overlap " << worstOverlap << " m, asleep after "
              << worstAsleep << " steps\n";
}

TEST(LinkContact, ACrateThatSpinsFlatOnAnotherSlowsAsInARoom)
{
    for (const float degrees : kTurns)
    {
        const float across = SecondsUntilItStopsSpinning(degrees, true);
        const float inARoom = SecondsUntilItStopsSpinning(degrees, false);
        std::cout << "[ measured ] stops after " << across << " s, in a room after " << inARoom << " s\n";
        EXPECT_LT(across, 1.0f) << degrees;
        EXPECT_NEAR(across, inARoom, 0.1f) << degrees;
    }
}

namespace
{
struct Ride
{
    float Jump = 0.0f; // the most any crate moved on the lift in one step
    float Tilt = 0.0f; // degrees
    float Sank = 0.0f; // the most any was below where the stack was put
    std::uint64_t Crossed = 0;
};

// A stack of crates, the top one of `topMass`, on a lift that goes down at half a metre a second until all are
// through the floor, or as far in the hall alone.
Ride RideDown(float degrees, std::size_t crates, float topMass, bool throughTheFloor)
{
    constexpr float kSpeed = 0.5f;
    constexpr float kHalf = 0.25f;
    const Vec3d platformHalf(1.0f, 1.0f, 0.1f);
    LinkedBoxes rooms(FloorOverCeiling(degrees));
    const float liftTop = throughTheFloor ? 0.1f : 4.0f; // below the hall's ceiling
    const PhysicsBodyId lift = rooms.AddPlatform(Vec3d(0.0f, 0.0f, -liftTop - platformHalf.Z), platformHalf);
    const auto liftAt = [&] { return rooms.Physics.GetBodyTransform(lift).Position; };
    const auto standsAt = [&](std::size_t crate) { return kHalf * static_cast<float>(2 * crate + 1); };
    std::vector<EntityId> stack(crates);
    for (std::size_t i = 0; i < stack.size(); ++i)
    {
        Box crate{ .Mass = i + 1 == stack.size() ? topMass : 10.0f, .GravityScale = 1.0f };
        crate.Side = throughTheFloor ? In::Room : In::Hall;
        crate.At.Z = throughTheFloor ? liftTop - standsAt(i) : standsAt(i) - liftTop;
        crate.Velocity.Z = throughTheFloor ? kSpeed : -kSpeed;
        stack[i] = rooms.Add(crate);
    }
    const Quatf upright =
        throughTheFloor ? rooms.Door().AToB.Rotation * rooms.Faces.RoomRotation : rooms.Faces.HallRotation;
    std::vector<std::optional<Vec3d>> last(crates);
    Ride ride;
    const int ticks = 80 * static_cast<int>(crates);
    for (int tick = 0; tick < ticks; ++tick)
    {
        rooms.Physics.MoveKinematicBody(lift, liftAt() + Vec3d::Down() * (kSpeed * kDt), rooms.Faces.HallRotation, kDt);
        rooms.Step();
        for (std::size_t i = 0; i < stack.size(); ++i)
        {
            const BodyTransform pose = rooms.PoseInTheHall(stack[i]);
            const Vec3d onLift = pose.Position - liftAt();
            ride.Jump = std::max(ride.Jump, Vec3d::Distance(onLift, last[i].value_or(onLift)));
            ride.Tilt = std::max(ride.Tilt, ToDegrees(ContactScene::AngleBetween(upright, pose.Rotation)));
            ride.Sank = std::max(ride.Sank, platformHalf.Z + standsAt(i) - onLift.Y);
            last[i] = onLift;
        }
    }
    ride.Crossed = rooms.Crossed();
    return ride;
}
} // namespace

TEST(LinkContact, AStackGoesDownThroughAFloorOnALift)
{
    for (const float degrees : kTurns)
        for (const std::size_t crates : { 3u, 5u })
        {
            SCOPED_TRACE(std::to_string(degrees) + " degrees, " + std::to_string(crates) + " crates");
            const Ride ride = RideDown(degrees, crates, 10.0f, true);
            EXPECT_EQ(ride.Crossed, crates);
            EXPECT_LT(ride.Jump, 0.01f);
            EXPECT_LT(ride.Tilt, 3.0f) << "leaning or turned";
            EXPECT_LT(ride.Sank, 0.01f);
            std::cout << "[ measured ] " << crates << " crates: jump " << ride.Jump << " m, tilt " << ride.Tilt
                      << " degrees\n";
        }
}

// Each crossing leaves its contacts with nothing to start from. The step after it makes up for that.
TEST(LinkContact, AHeavyLoadSinksLittleMoreWhereAStackCrosses)
{
    const Ride through = RideDown(0.0f, 3, 40.0f, true);
    const Ride inOneRoom = RideDown(0.0f, 3, 40.0f, false);
    EXPECT_EQ(through.Crossed, 3u);
    EXPECT_EQ(inOneRoom.Crossed, 0u);
    EXPECT_LT(through.Sank, 1.5f * inOneRoom.Sank);
    std::cout << "[ measured ] sank " << through.Sank << " m through the floor, " << inOneRoom.Sank
              << " m in one room\n";
}

namespace
{
constexpr float kFast = 20.0f;
const Vec3d kFastHalf(0.2f, 0.2f, 0.2f);

// `thrown` goes at `struck`, which stands in the middle of the doors. How far they overlap at most.
float WorstOverlapOf(LinkedBoxes& rooms, EntityId thrown, EntityId struck, float fromBehind)
{
    float worst = -1.0f;
    for (int tick = 0; tick < 30; ++tick)
    {
        rooms.Step();
        const float ahead = (rooms.Out(struck) - rooms.Out(thrown)) * fromBehind;
        const Vec3d apart = rooms.PoseInTheHall(struck).Position - rooms.PoseInTheHall(thrown).Position;
        const float aside = std::abs(apart.Dot(rooms.Door().FrameB.Right));
        EXPECT_TRUE(ahead > 0.0f || aside > kFastHalf.X * 2.0f) << "it went through";
        worst = std::max(worst, std::min(kFastHalf.Z * 2.0f - ahead, kFastHalf.X * 2.0f - aside));
    }
    return worst;
}
} // namespace

TEST(LinkContact, WhatIsThrownFastDoesNotPassThrough)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
        for (const float sideways : { 0.0f, 3.0f })
        {
            SCOPED_TRACE(Name(WallsTurned(degrees), sideways));
            {
                LinkedBoxes rooms(WallsTurned(degrees));
                const EntityId thrown = rooms.Add({ .At = Vec3d(0.0f, 0.0f, -0.05f - kFastHalf.Z),
                                                    .Velocity = Vec3d(sideways, 0.0f, kFast), .Half = kFastHalf });
                const EntityId struck =
                    rooms.Add({ .Side = In::Hall, .At = Vec3d(0.0f, 0.0f, -0.1f - kFastHalf.Z), .Half = kFastHalf });
                worst = std::max(worst, WorstOverlapOf(rooms, thrown, struck, 1.0f));
                EXPECT_LT(rooms.VelocityOf(thrown).Magnitude(), 0.6f * kFast);
            }
            for (const float away : { 0.45f, 0.61f, 0.8f, 1.0f, 1.3f })
            {
                SCOPED_TRACE(away);
                LinkedBoxes rooms(WallsTurned(degrees));
                const EntityId standing = rooms.Add({ .At = Vec3d(0.0f, 0.0f, -0.05f), .Half = kFastHalf });
                const EntityId thrown = rooms.Add({ .Side = In::Hall,
                                                    .At = Vec3d(0.0f, 0.0f, -0.15f - away),
                                                    .Velocity = Vec3d(sideways * 0.1f, 0.0f, kFast),
                                                    .Half = kFastHalf });
                worst = std::max(worst, WorstOverlapOf(rooms, thrown, standing, -1.0f));
                EXPECT_LT(rooms.VelocityOf(thrown).Magnitude(), 0.6f * kFast);
            }
        }
    EXPECT_LT(worst, 0.05f);
    std::cout << "[ measured ] overlap " << worst << " m\n";
}

// A ledge on either side stops what is thrown just before it touches. What it would have bounced by is over then, however long after
// the two do touch.
TEST(LinkContact, WhatIsStoppedShortDoesNotBounceLater)
{
    constexpr float kReach = 0.9f; // out of the hall's door
    constexpr float kShort = 0.006f;
    LinkedBoxes rooms(WallsTurned(90.0f));
    const EntityId standing = rooms.Add({ .At = Vec3d(0.0f, 0.0f, kReach - 1.0f),
                                          .Half = Vec3d(0.25f, 0.25f, 1.0f),
                                          .Mass = 1000.0f,
                                          .Bounce = 1.0f });
    for (const float side : { -0.45f, 0.45f })
        rooms.AddSolidBox(rooms.InTheHall(Vec3d(side, 0.0f, 0.1f - kReach - kShort)), Vec3d(0.15f, 0.25f, 0.1f),
                          rooms.Faces.HallRotation);
    const EntityId thrown = rooms.Add({ .Side = In::Hall,
                                        .At = Vec3d(0.0f, 0.0f, -(kReach + kShort + 0.015f + 0.25f)),
                                        .Velocity = Vec3d(0.0f, 0.0f, 8.0f),
                                        .Half = Vec3d(0.6f, 0.25f, 0.25f) });
    rooms.Step(3);
    ASSERT_LT(rooms.VelocityOf(thrown).Magnitude(), 0.5f) << "stopped by the ledge";
    const PhysicsBodyId body = rooms.BodyOf(standing);
    rooms.Physics.SetLinearVelocity(body, rooms.Faces.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, 0.3f)));
    float fastest = 0.0f;
    for (int tick = 0; tick < 30; ++tick)
    {
        rooms.Step();
        fastest = std::max(fastest, rooms.VelocityOf(thrown).Magnitude());
    }
    EXPECT_GT(fastest, 0.1f) << "pushed once the two touch";
    EXPECT_LT(fastest, 0.7f);
}

TEST(LinkContact, WhatPassesFiveCentimetresClearIsNotTurned)
{
    constexpr float kClear = 0.05f;
    float worst = 0.0f;
    for (const float degrees : kTurns)
        for (const bool overTheEnd : { false, true })
        {
            SCOPED_TRACE(Name(WallsTurned(degrees), overTheEnd ? 1.0f : 0.0f));
            LinkedBoxes rooms(WallsTurned(degrees));
            constexpr float kReach = 0.7f;
            Box standing{ .At = Vec3d(0.0f, 0.0f, kReach - 0.75f), .Half = Vec3d(0.2f, 0.2f, 0.75f) };
            const EntityId still = rooms.Add(standing);
            const float past = kClear + kFastHalf.Z;
            // Over its end, across it; or beside it, towards the wall it comes out of.
            const EntityId thrown = overTheEnd
                ? rooms.Add({ .Side = In::Hall, .At = Vec3d(-2.0f, 0.0f, -(kReach + past)),
                              .Velocity = Vec3d(kFast, 0.0f, 0.0f), .Half = kFastHalf })
                : rooms.Add({ .Side = In::Hall, .At = Vec3d(0.2f + past, 0.0f, -2.5f),
                              .Velocity = Vec3d(0.0f, 0.0f, kFast), .Half = kFastHalf });
            rooms.Step();
            const Vec3d began = rooms.VelocityInTheHall(thrown);
            for (int tick = 0; tick < 12; ++tick)
            {
                rooms.Step();
                worst = std::max(worst, (rooms.VelocityInTheHall(thrown) - began).Magnitude());
            }
            worst = std::max(worst, rooms.VelocityOf(still).Magnitude());
        }
    EXPECT_LT(worst, 1e-3f);
    std::cout << "[ measured ] change of velocity " << worst << " m/s\n";
}

TEST(LinkContact, TwoInOneEndMeetOnlyAsTheyDoInFront)
{
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        LinkedBoxes rooms(WallsTurned(degrees));
        const Vec3d half(0.2f, 0.2f, 0.4f);
        const EntityId still = rooms.Add({ .At = Vec3d(0.3f, 0.0f, -0.05f), .Half = half });
        const EntityId moving =
            rooms.Add({ .At = Vec3d(-0.3f, 0.0f, -0.05f), .Velocity = Vec3d(2.0f, 0.0f, 0.0f), .Half = half });
        rooms.Step(30);
        EXPECT_EQ(rooms.MostContacts, 0u);
        EXPECT_NEAR(rooms.VelocityInTheHall(still).Magnitude(), 1.0f, 0.02f);
        EXPECT_NEAR((rooms.VelocityInTheHall(still) + rooms.VelocityInTheHall(moving)).Magnitude(), 2.0f, 1e-3f);
    }
}

namespace
{
// The same two, with nothing between them, where the hall sees them.
struct WithoutALink
{
    WithoutALink(LinkedBoxes& rooms, const Collision& both)
        : World(ContactScene::Weightless())
        , First(World.AddBody(Desc(rooms, both.First, 1)))
        , Second(World.AddBody(Desc(rooms, both.Second, 2)))
    {
    }

    static BodyDesc Desc(LinkedBoxes& rooms, const Box& box, std::uint32_t index)
    {
        BodyDesc desc = ContactScene::Solid(EntityId{ index, 1 }, BodyMotion::Dynamic,
                                            CollisionShape::MakeBox(box.Half), rooms.Inside(box.Side, box.At));
        desc.Rotation = rooms.Turned(box.Side);
        desc.Mass = box.Mass;
        desc.Friction = box.Friction;
        if (box.Side == In::Room)
        {
            const Transform3f& through = rooms.Door().AToB;
            desc.Position = through.TransformPoint(desc.Position);
            desc.Rotation = through.Rotation * desc.Rotation;
        }
        return desc;
    }

    PhysicsWorld World;
    PhysicsBodyId First;
    PhysicsBodyId Second;
};
} // namespace

TEST(LinkContact, OneInEachEndMeetOnceAndAsIfThereWereNoLink)
{
    float worst = 0.0f;
    for (const float degrees : kTurns)
        // Where they meet: behind the hall's plane, on it and in front of it.
        for (const float meetAt : { -0.25f, 0.0f, 0.25f })
            for (const float aside : { 0.0f, 0.2f })
            {
                SCOPED_TRACE(Name(WallsTurned(degrees), meetAt) + " aside " + std::to_string(aside));
                LinkedBoxes rooms(WallsTurned(degrees));
                const Vec3d half(0.2f, 0.2f, 0.4f);
                const Collision both{
                    { .At = Vec3d(0.0f, 0.0f, meetAt - 0.41f), .Velocity = Vec3d(0.0f, 0.0f, 0.5f), .Half = half },
                    { .Side = In::Hall, .At = Vec3d(aside, 0.0f, -meetAt - 0.41f),
                      .Velocity = Vec3d(0.0f, 0.0f, 0.5f), .Half = half },
                };
                const EntityId first = rooms.Add(both.First);
                const EntityId second = rooms.Add(both.Second);
                WithoutALink plain(rooms, both);
                const Transform3f& through = rooms.Door().AToB;
                plain.World.SetLinearVelocity(plain.First,
                    (through.Rotation * rooms.Faces.RoomRotation).RotateVector(both.First.Velocity));
                plain.World.SetLinearVelocity(plain.Second,
                    rooms.Faces.HallRotation.RotateVector(both.Second.Velocity));
                for (int tick = 0; tick < 20; ++tick)
                {
                    rooms.Step();
                    plain.World.Step(kDt);
                    for (const auto& [entity, body] :
                         { std::pair(first, plain.First), std::pair(second, plain.Second) })
                    {
                        const BodyTransform pose = rooms.PoseInTheHall(entity);
                        worst = std::max({
                            worst,
                            Vec3d::Distance(pose.Position, plain.World.GetBodyTransform(body).Position),
                            Vec3d::Distance(rooms.VelocityInTheHall(entity), plain.World.GetLinearVelocity(body)),
                            Vec3d::Distance(rooms.SpinInTheHall(entity), plain.World.GetAngularVelocity(body)),
                        });
                    }
                }
                EXPECT_EQ(rooms.MostContacts, 1u);
                EXPECT_EQ(rooms.Crossed(), 0u);
            }
    EXPECT_LT(worst, 1e-3f);
    std::cout << "[ measured ] difference " << worst << "\n";
}

TEST(LinkContact, TheWallBesideAnOpeningIsBetweenThem)
{
    for (const float degrees : kTurns)
        // Either side of touching the wall, and sunk into it as far as a body may.
        for (const float offTheWall : { 0.005f, 0.0f, -0.015f })
        {
            SCOPED_TRACE(Name(WallsTurned(degrees), offTheWall));
            LinkedBoxes rooms(WallsTurned(degrees));
            const float beside = LinkedRooms::kOpeningHalfExtent + 0.25f + 0.05f;
            const EntityId pressed = rooms.Add({ .At = Vec3d(beside, 0.0f, -0.25f - offTheWall),
                                                 .Velocity = Vec3d(0.0f, 0.0f, 1.0f) });
            const EntityId other = rooms.Add({ .Side = In::Hall, .At = Vec3d(-beside, 0.0f, -0.25f - 0.001f) });
            rooms.Step();
            for (int tick = 0; tick < 30; ++tick)
            {
                rooms.Physics.ApplyImpulse(rooms.BodyOf(pressed),
                                           rooms.Faces.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, 10.0f)));
                rooms.Step();
            }
            EXPECT_EQ(rooms.MostContacts, 0u);
            EXPECT_EQ(rooms.VelocityOf(other), Vec3d::Zero());
            EXPECT_EQ(rooms.Crossed(), 0u);
        }
}

// It covers an edge of the opening, and the other stands past that edge at the far end.
// Each is wide enough to be at the opening, and the wall is between where they would meet.
TEST(LinkContact, WhatIsThrownAtTheWallBesideAnOpeningIsNotFeltBehindIt)
{
    for (const float degrees : kTurns)
        for (const float away : { 0.05f, 0.15f, 0.25f })
        {
            SCOPED_TRACE(Name(WallsTurned(degrees), away));
            LinkedBoxes rooms(WallsTurned(degrees));
            const Vec3d wide(0.4f, 0.25f, 0.25f);
            const float beside = LinkedRooms::kOpeningHalfExtent + 0.35f;
            const EntityId still = rooms.Add({ .At = Vec3d(beside, 0.0f, -0.35f), .Half = wide });
            (void)rooms.Add({ .Side = In::Hall,
                              .At = Vec3d(-beside, 0.0f, -0.25f - away),
                              .Velocity = Vec3d(0.0f, 0.0f, kFast),
                              .Half = wide });
            rooms.Step(3);
            EXPECT_LT(rooms.VelocityOf(still).Magnitude(), 1e-3f);
        }
}

TEST(LinkContact, AWideCrateOverTheEdgeDoesNotReachWhatIsBesideTheOpening)
{
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        LinkedBoxes rooms(WallsTurned(degrees));
        const float edge = LinkedRooms::kOpeningHalfExtent;
        const Vec3d wide(0.6f, 0.25f, 0.25f);
        const EntityId pressed = rooms.Add({ .At = Vec3d(edge + 0.2f, 0.0f, -0.25f), .Half = wide });
        const EntityId other = rooms.Add({ .Side = In::Hall, .At = Vec3d(-edge - 0.4f, 0.0f, -0.25f - 0.001f) });
        rooms.Step();
        for (int tick = 0; tick < 30; ++tick)
        {
            const Vec3d into = rooms.Faces.RoomRotation.RotateVector(Vec3d(0.0f, 0.0f, 2.0f));
            rooms.Physics.ApplyImpulseAt(rooms.BodyOf(pressed), into, rooms.InTheRoom(Vec3d(edge + 0.5f, 0.0f, 0.0f)));
            rooms.Step();
        }
        EXPECT_EQ(rooms.MostContacts, 0u);
        EXPECT_EQ(rooms.VelocityOf(other), Vec3d::Zero());
    }
}

TEST(LinkContact, AnExcludedPairAndChannelsThatDoNotMeetPassThroughEachOther)
{
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        const Collision both = MetHeadOn(0.0f, false);
        LinkedBoxes excluded(WallsTurned(degrees));
        const EntityId first = excluded.Add(both.First);
        const EntityId second = excluded.Add(both.Second);
        excluded.Bodies.SyncToPhysics(excluded.Runtime.Entities(), excluded.Partitions, kDt);
        excluded.Physics.ExcludePair(excluded.BodyOf(first), excluded.BodyOf(second));
        excluded.Step(6);
        EXPECT_EQ(excluded.MostContacts, 0u);
        EXPECT_NEAR(excluded.VelocityOf(second).Magnitude(), 2.2f, 1e-4f);

        excluded.Physics.IncludePair(excluded.BodyOf(first), excluded.BodyOf(second));
        excluded.Step();
        EXPECT_EQ(excluded.MostContacts, 1u) << "from the next step on";

        LinkedBoxes ghost(WallsTurned(degrees));
        (void)ghost.Add(both.First);
        BodyDesc unmet = WithoutALink::Desc(ghost, both.Second, 2);
        unmet.Collision = CollisionFilter{ .Is = CollisionChannels::Shot, .Meets = CollisionChannels::World };
        unmet.GravityScale = 0.0f;
        const PhysicsBodyId passing = ghost.Physics.AddBody(unmet);
        ghost.Physics.SetLinearVelocity(passing, ghost.Door().FrameB.Normal * -2.2f);
        ghost.Step(6);
        EXPECT_EQ(ghost.MostContacts, 0u);
        EXPECT_NEAR(ghost.Physics.GetLinearVelocity(passing).Magnitude(), 2.2f, 1e-4f);
    }
}

TEST(LinkContact, ThePredicateIsAskedWhereTheyMeet)
{
    LinkedBoxes rooms(WallsTurned(90.0f));
    const Collision both = MetHeadOn(0.0f, false);
    (void)rooms.Add(both.First);
    const EntityId second = rooms.Add(both.Second);
    std::vector<BodyContact> asked;
    rooms.Physics.SetContactPredicate([&](const BodyContact& contact) {
        asked.push_back(contact);
        return false;
    });
    rooms.Step(10);
    EXPECT_EQ(rooms.MostContacts, 0u);
    EXPECT_NEAR(rooms.VelocityOf(second).Magnitude(), 2.2f, 1e-4f);
    ASSERT_FALSE(asked.empty());
    EXPECT_NEAR(Vec3d::Distance(asked.front().Point, rooms.InTheHall(Vec3d(0.0f, 0.0f, -0.9f))), 0.0f, 0.3f);
}

TEST(LinkContact, EventsBeginPersistAndEndOnce)
{
    for (const float degrees : kTurns)
    {
        SCOPED_TRACE(degrees);
        LinkedBoxes rooms(WallsTurned(degrees));
        const Collision both = MetHeadOn(0.0f, false);
        const EntityId first = rooms.Add(both.First);
        const EntityId second = rooms.Add(both.Second);
        rooms.Bodies.SyncToPhysics(rooms.Runtime.Entities(), rooms.Partitions, kDt);
        rooms.Physics.SetReportsContacts(rooms.BodyOf(second), true);
        rooms.Step(10);
        const auto count = [&](ContactTransition transition) { return ContactScene::Count(rooms.Events, transition); };
        ASSERT_EQ(count(ContactTransition::Began), 1);
        EXPECT_GT(count(ContactTransition::Persisted), 2);
        EXPECT_EQ(count(ContactTransition::Ended), 0);
        const ContactEvent& began = rooms.Events.front();
        EXPECT_EQ(began.Transition, ContactTransition::Began);
        EXPECT_EQ(began.Contact.FirstEntity, first);
        EXPECT_EQ(began.Contact.SecondEntity, second);
        EXPECT_NEAR(began.Contact.Normal.Dot(rooms.Door().FrameB.Normal), 1.0f, 1e-4f) << "out of the hall's door";
        float applied = 0.0f;
        for (const ContactEvent& event : rooms.Events)
            applied += event.EstimatedImpulse;
        EXPECT_NEAR(applied, 2.0f / 3.0f * 3.0f, 0.01f) << "the reduced mass times the closing speed";

        rooms.Physics.SetLinearVelocity(rooms.BodyOf(second), rooms.Door().FrameB.Normal * 5.0f);
        rooms.Step(10);
        EXPECT_EQ(count(ContactTransition::Began), 1);
        EXPECT_EQ(count(ContactTransition::Ended), 1);
        EXPECT_EQ(rooms.Physics.LinkContactCount(), 0u);
    }
}

// Through the floor on a lift, its contact with the lift is one through the link and then one in the hall.
TEST(LinkContact, AContactGoesOnWhereABodyCrosses)
{
    constexpr float kSpeed = 0.5f;
    LinkedBoxes rooms(FloorOverCeiling(90.0f));
    const Vec3d half(1.0f, 1.0f, 0.1f);
    const PhysicsBodyId lift = rooms.AddPlatform(Vec3d(0.0f, 0.0f, -0.1f - half.Z), half);
    const EntityId crate =
        rooms.Add({ .At = Vec3d(0.0f, 0.0f, -0.15f), .Velocity = Vec3d(0.0f, 0.0f, kSpeed), .GravityScale = 1.0f });
    rooms.Physics.SetReportsContacts(lift, true);
    for (int tick = 0; tick < 60; ++tick)
    {
        const Vec3d next = rooms.Physics.GetBodyTransform(lift).Position + Vec3d::Down() * (kSpeed * kDt);
        rooms.Physics.MoveKinematicBody(lift, next, rooms.Faces.HallRotation, kDt);
        rooms.Step();
    }
    EXPECT_EQ(rooms.Crossings(crate), 1u);
    EXPECT_EQ(rooms.MostContacts, 1u);
    EXPECT_EQ(rooms.Physics.LinkContactCount(), 0u);
    EXPECT_EQ(ContactScene::Count(rooms.Events, ContactTransition::Began), 1);
    EXPECT_EQ(ContactScene::Count(rooms.Events, ContactTransition::Ended), 0);
}

// One comes out of the hall's door at another that stands in the opening of a second link across from it.
TEST(LinkContact, TwoInOpeningsOfTwoLinksMeetInFrontOfBoth)
{
    LinkedBoxes rooms(WallsTurned(90.0f));
    rooms.AddWindowFacingTheHallDoor(1.2f);
    const Vec3d half(0.2f, 0.2f, 0.4f);
    const EntityId first = rooms.Add({ .At = Vec3d(0.0f, 0.0f, -0.1f), .Half = half });
    const EntityId second = rooms.Add({ .Side = In::Hall,
                                        .At = Vec3d(0.0f, 0.0f, -0.95f),
                                        .Velocity = Vec3d(0.0f, 0.0f, 1.0f),
                                        .Half = half });
    for (int tick = 0; tick < 20 && rooms.MostContacts == 0; ++tick)
        rooms.Step();
    ASSERT_EQ(rooms.MostContacts, 1u);
    ASSERT_NE(rooms.AtApertures.OpeningOf(first), nullptr);
    ASSERT_NE(rooms.AtApertures.OpeningOf(second), nullptr);
    EXPECT_EQ(rooms.AtApertures.OpeningOf(first)->Key.Link, kDoor);
    EXPECT_EQ(rooms.AtApertures.OpeningOf(second)->Key.Link, kWindow);
    rooms.Step(3);
    EXPECT_EQ(rooms.MostContacts, 1u);
    EXPECT_NEAR(rooms.VelocityInTheHall(first).Magnitude(), 0.5f, 1e-3f);
    EXPECT_NEAR(Vec3d::Distance(rooms.VelocityInTheHall(first), rooms.VelocityInTheHall(second)), 0.0f, 1e-3f);
}

TEST(LinkContact, OneThatGoesWakesWhatStoodOnIt)
{
    for (const bool removesLower : { false, true })
    {
        SCOPED_TRACE(removesLower);
        Standing crates(0.0f, 10.0f);
        crates.Step(180);
        ASSERT_FALSE(crates.Physics.IsBodyActive(crates.BodyOf(crates.Upper)));
        const float stood = crates.Centre(crates.Upper).Y;
        if (removesLower)
            crates.Runtime.Entities().DestroyEntity(crates.Lower);
        else
            crates.Physics.TeleportBody(crates.BodyOf(crates.Lower), crates.InTheHall(Vec3d(0.0f, 0.0f, -4.0f)),
                                        crates.Faces.HallRotation);
        crates.Step(20);
        EXPECT_LT(crates.Centre(crates.Upper).Y, stood - 0.2f);
    }
}
