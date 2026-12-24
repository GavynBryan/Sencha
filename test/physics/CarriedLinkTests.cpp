// A character walked through a link that carries gravity onto a wall, with the level's solids, its mover and its own
// movement: it does there what it does past an ordinary doorway, in its own axes (docs/zone/links.md, "Carrying gravity").

#include "../support/FarPlaces.h"
#include "../support/TurnedUps.h"
#include "LinkCrossingHost.h"

#include <math/PositionSpacing.h>
#include <movement/LinkCrossingLog.h>
#include <movement/components/CharacterFacts.h>
#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

using namespace LinkCrossingTest;

namespace
{
constexpr float kHalfHeight = 0.9f;
const Vec2d kMouth(1.0f, 1.2f);

// A room and a hall alike: a floor, and an opening standing on it at the origin whose front looks along +Z. The hall
// is turned by `turn` about its opening's foot, so what is floor to who stands up in it may be anything to the World.
struct TurnedHall : LinkCrossingHost
{
    TurnedHall(const Quatf& turn, LinkGravity gravity, const Vec3d& room, const Vec3d& hall)
        : Turn(turn)
        , Gravity(gravity)
        , RoomFoot(room)
        , HallFoot(hall)
    {
        AddFloor(RoomFoot, Quatf::Identity());
        AddFloor(HallFoot, turn);
        const Quatf outward = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f));
        const Vec3d middle(0.0f, kMouth.Y, 0.0f);
        Import(kRoom, ApertureFacing(kRoomAperture, RoomFoot + middle, outward, kMouth));
        Import(kHall, ApertureFacing(kHallAperture, InTheHall(middle), turn * outward, kMouth));
        WorldLink door = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
        door.Gravity = gravity;
        AuthorLink(door);
        Resolve();
        Walker = Character(RoomFoot + Vec3d(0.0f, kHalfHeight + 0.02f, 2.5f), PersistentStoragePartition);
    }

    [[nodiscard]] Vec3d InTheHall(const Vec3d& local) const { return HallFoot + Turn.RotateVector(local); }

    void AddFloor(const Vec3d& foot, const Quatf& turn) { AddSolid(foot, turn, Vec3d(0.0f, -0.5f, 0.0f), Vec3d(12.0f, 0.5f, 12.0f)); }
    void AddSolid(const Vec3d& foot, const Quatf& turn, const Vec3d& centre, const Vec3d& half)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(half);
        box.Position = foot + turn.RotateVector(centre);
        box.Rotation = turn;
        box.Motion = BodyMotion::Static;
        box.Layer = CollisionLayer::Static;
        (void)Physics.AddBody(box);
    }

    void Step(const MovementIntent& intent)
    {
        World& world = Runtime.Entities();
        Movers.Reconcile(world, Partitions);
        (void)Sets.BuildPending();
        StepCharacterTick(world, &Movers, Walker, intent, ++Ticks, kDt);
        Traversal.Drain();
    }

    template <typename T>
    [[nodiscard]] const T& Of()
    {
        return *std::as_const(Runtime.Entities()).TryGet<T>(Walker);
    }
    [[nodiscard]] bool Crossed() { return RelocationSerialOf(Runtime.Entities(), Walker) % 2 == 1; }
    [[nodiscard]] GravityFrame Frame() { return GravityFrameOf(Runtime.Entities(), Walker); }

    // A wish straight on for someone who walked in along -Z. What an ordinary doorway turns, their look among it, turns
    // the wish too; one that carries gravity turns nothing they measure.
    [[nodiscard]] Vec3d StraightOn(const Vec3d& wish)
    {
        const bool turned = Crossed() && Gravity == LinkGravity::Preserved;
        return turned ? Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)).RotateVector(wish) : wish;
    }

    Quatf Turn;
    LinkGravity Gravity;
    Vec3d RoomFoot;
    Vec3d HallFoot;
    EntityId Walker;
    std::uint64_t Ticks = 0;
};

// Where the walker is, from the foot of the opening it is in front of, and all it has, as someone standing up there
// would measure them.
struct Moment
{
    bool Crossed = false;
    Vec3d Position;
    Vec3d Velocity;
    SupportKind Support = SupportKind::None;
};

constexpr int kWalksFrom = 20;
constexpr int kJumpsAt = 120;
constexpr int kStopsAt = 200;
constexpr int kStoppedBy = 260;
constexpr int kEnd = 320;
// A mover stands off what it touches by up to a millimetre more or less.
constexpr float kContactTolerance = 0.002f;
// In spacings of a stored position: each tick that moves the walker rounds it by up to half of one.
constexpr float kMostRounded = 0.5f * static_cast<float>(kStoppedBy - kWalksFrom);
// Far out, rounding lifts a walker off a floor that lies along no axis for a tick at a time: 3 times as this is built.
constexpr int kMostTicksApartFarOut = 4;

std::vector<Moment> WalkThrough(TurnedHall& halls)
{
    std::vector<Moment> moments;
    for (int tick = 0; tick < kEnd; ++tick)
    {
        MovementIntent intent;
        if (tick >= kWalksFrom && tick < kStopsAt)
            intent.WishDir = halls.StraightOn(Vec3d(0.1f, 0.0f, -0.6f));
        intent.Jump = tick == kJumpsAt;
        halls.Step(intent);
        const bool crossed = halls.Crossed();
        const Quatf back = crossed ? halls.Turn.Conjugate() : Quatf::Identity();
        moments.push_back({ .Crossed = crossed,
                            .Position = back.RotateVector(halls.Centre(halls.Walker) - (crossed ? halls.HallFoot : halls.RoomFoot)),
                            .Velocity = back.RotateVector(halls.Of<KinematicState>().Velocity),
                            .Support = halls.Of<SupportState>().Kind });
    }
    return moments;
}

void ExpectWalkedJumpedLandedAndStopped(const std::vector<Moment>& moments)
{
    ASSERT_FALSE(moments[kWalksFrom].Crossed);
    ASSERT_TRUE(moments[kJumpsAt - 1].Crossed) << "it reached the opening";
    EXPECT_EQ(moments[kJumpsAt - 1].Support, SupportKind::Stable) << "it walks there";
    EXPECT_NEAR(moments[kJumpsAt - 1].Position.Y, kHalfHeight, 0.03f);
    float highest = 0.0f;
    for (int tick = kJumpsAt; tick < kStopsAt; ++tick)
        highest = std::max(highest, moments[static_cast<std::size_t>(tick)].Position.Y);
    EXPECT_GT(highest, kHalfHeight + 0.5f) << "it jumps off it";
    const Moment& stopped = moments[kStoppedBy];
    for (std::size_t tick = kStoppedBy; tick < moments.size(); ++tick)
    {
        EXPECT_EQ(moments[tick].Support, SupportKind::Stable);
        EXPECT_LT((moments[tick].Position - stopped.Position).Magnitude(), 0.001f) << "tick " << tick;
        EXPECT_NEAR(moments[tick].Position.Y, kHalfHeight, 0.03f) << "on what is its floor";
    }
}
} // namespace

// The ordinary doorway of an upright hall is what each is held to.
TEST(CarriedLink, ACharacterWalksOntoAWallAndWalksJumpsLandsAndStopsThere)
{
    for (const float metres : { 0.0f, 8000.0f })
    {
        const Vec3d room = far_places::PlaceOut(metres, 0);
        const Vec3d hall = metres == 0.0f ? Vec3d(60.0f, 0.0f, 0.0f) : -room;
        TurnedHall ordinary(Quatf::Identity(), LinkGravity::Preserved, room, hall);
        const std::vector<Moment> expected = WalkThrough(ordinary);
        ExpectWalkedJumpedLandedAndStopped(expected);
        for (const TurnedUp& turn : TurnsOntoAnything())
        {
            SCOPED_TRACE(std::format("{}, {} m out", turn.Name, metres));
            TurnedHall carrying(turn.Rotation, LinkGravity::Carried, room, hall);
            const std::vector<Moment> walked = WalkThrough(carrying);
            ExpectWalkedJumpedLandedAndStopped(walked);
            const Vec3d up = turn.Rotation.RotateVector(Vec3d::Up());
            EXPECT_LT((UpOf(carrying.Frame()) - up).Magnitude(), 4.5e-3f);
            const float allowed = kContactTolerance + kMostRounded * PositionSpacing(room);
            int apart = 0;
            for (std::size_t tick = 0; tick < walked.size(); ++tick)
            {
                SCOPED_TRACE(tick);
                const bool crossedApart = walked[tick].Crossed != expected[tick].Crossed;
                apart += crossedApart || walked[tick].Support != expected[tick].Support ? 1 : 0;
                if (crossedApart)
                    continue;
                ASSERT_LT((walked[tick].Position - expected[tick].Position).Magnitude(), allowed);
                // Landing on a slope between the axes may take the tolerance a tick longer to be rid of a tick's fall.
                ASSERT_LT((walked[tick].Velocity - expected[tick].Velocity).Magnitude(), WorldGravity{}.Strength * kDt + 0.01f);
            }
            EXPECT_LE(apart, metres == 0.0f ? 0 : kMostTicksApartFarOut);
        }
    }
}

// Its capsule lies along the new up on the far side, so that is where room is looked for.
TEST(CarriedLink, WithNoRoomToStandAlongTheNewUpItIsHeldByNameAndNothingMoves)
{
    const Quatf ontoTheWall = TurnedByDegrees(0.0f, 0.0f, -90.0f);
    TurnedHall halls(ontoTheWall, LinkGravity::Carried, Vec3d::Zero(), Vec3d(60.0f, 0.0f, 0.0f));
    // Something that moves, which nobody meets before they are across: 1.4 m over the wall just past the opening, room
    // for one who stood along the World's up and none for this one.
    (void)AddMovingBox(halls.Physics, Vec3d(0.5f, 6.0f, 6.0f), halls.InTheHall(Vec3d(0.0f, 1.4f + 0.5f, 6.1f)));
    for (int tick = 0; tick < 240; ++tick)
        halls.Step({ .WishDir = Vec3d(0.0f, 0.0f, -0.6f) });
    EXPECT_FALSE(halls.Crossed());
    EXPECT_TRUE(SameFrameBytes(halls.Frame(), GravityFrame{}));
    EXPECT_EQ(halls.Of<LinkCrossing>().Refusal, CrossingRefusal::ExitBlocked);
    EXPECT_GT(EnsureLinkCrossings(halls.Runtime.Entities()).Stats.Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)],
              0u);
    EXPECT_GT(halls.Centre(halls.Walker).Z, 0.0f) << "in front of the opening it pushes at";
    EXPECT_NEAR(halls.Centre(halls.Walker).Y, kHalfHeight, 0.03f) << "standing";
}

// Through the way back it stands on the floor it left, and its gravity is the World's to the byte.
TEST(CarriedLink, TurningRoundAndWalkingBackItStandsOnTheFloorAgain)
{
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        TurnedHall halls(turn.Rotation, LinkGravity::Carried, Vec3d::Zero(), Vec3d(60.0f, 0.0f, 0.0f));
        for (int tick = 0; tick < 100; ++tick)
            halls.Step({ .WishDir = Vec3d(0.0f, 0.0f, -0.6f) });
        ASSERT_TRUE(halls.Crossed());
        for (int tick = 0; tick < 200; ++tick)
            halls.Step({ .WishDir = Vec3d(0.0f, 0.0f, 0.6f) });
        EXPECT_FALSE(halls.Crossed());
        EXPECT_TRUE(SameFrameBytes(halls.Frame(), GravityFrame{}));
        EXPECT_EQ(halls.Of<SupportState>().Kind, SupportKind::Stable);
        EXPECT_NEAR(halls.Centre(halls.Walker).Y, kHalfHeight, 0.03f);
    }
}

// They are drawn standing along two different ups, one in each half of the opening, and block each other as they are drawn.
TEST(CarriedLink, OneWhoStandsPastItStopsWhoComesThrough)
{
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        SCOPED_TRACE(turn.Name);
        TurnedHall halls(turn.Rotation, LinkGravity::Carried, Vec3d::Zero(), Vec3d(60.0f, 0.0f, 0.0f));
        for (int tick = 0; tick < 240 && !halls.Crossed(); ++tick)
            halls.Step({ .WishDir = Vec3d(0.0f, 0.0f, -0.6f) });
        ASSERT_TRUE(halls.Crossed());
        for (int tick = 0; tick < 30; ++tick)
            halls.Step({});
        const EntityId stands = halls.Walker;
        const Vec3d stood = halls.Centre(stands);

        halls.Walker = halls.Character(halls.RoomFoot + Vec3d(0.0f, kHalfHeight + 0.02f, 2.5f), PersistentStoragePartition);
        const Transform3f& door = halls.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor)->AToB;
        for (int tick = 0; tick < 240; ++tick)
        {
            halls.Step({ .WishDir = Vec3d(0.0f, 0.0f, -0.6f) });
            const Vec3d walks = halls.Centre(halls.Walker);
            const Vec3d asDrawn = halls.Crossed() ? walks : door.TransformPoint(walks);
            ASSERT_GT((asDrawn - stood).Magnitude(), 2.0f * CharacterController{}.Radius) << "tick " << tick;
        }
        const Vec3d walks = halls.Centre(halls.Walker);
        const Vec3d asDrawn = halls.Crossed() ? walks : door.TransformPoint(walks);
        EXPECT_LT((asDrawn - stood).Magnitude(), 2.0f * CharacterController{}.Radius + 0.05f) << "it came up against them";
        EXPECT_LT((halls.Centre(stands) - stood).Magnitude(), 0.001f) << "nobody is shoved";
        EXPECT_EQ(halls.Of<SupportState>().Kind, SupportKind::Stable);
    }
}
