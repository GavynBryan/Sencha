// Two characters in each other's way: they stop, neither moves the other, and one can stand on another
// (docs/physics/rigid-bodies.md, "Characters and characters").

#include <physics/CharacterMover.h>
#include <physics/PhysicsWorld.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
constexpr float kMiddle = 0.9f; // of a character, over what it stands on
constexpr float kRadius = 0.3f;
constexpr float kApart = 2.0f * kRadius; // between the middles of two that touch
const Vec3d kGravity(0.0f, -9.81f, 0.0f);

struct Walker
{
    Walker(PhysicsWorld& world, const Vec3d& at, std::uint32_t name, CollisionFilter collision = kCharacterCollision)
        : Mover(world, { .Owner = EntityId{ name, 1 }, .Collision = collision }, at)
        , Name{ name, 1 }
    {
    }

    // Over what it stands on, in its own time.
    void Move(const Vec3d& walk, float timeScale = 1.0f)
    {
        CharacterMoveRequest request(kGravity, Vec3d::Up());
        const Vec3d ground = On.Kind == CharacterSupportKind::Stable ? On.Velocity : Vec3d::Zero();
        const float fall = On.Kind == CharacterSupportKind::Stable ? ground.Y : Velocity.Y;
        request.Velocity = Vec3d(walk.X + ground.X, fall, walk.Z + ground.Z) + kGravity * kDt;
        if (Jumps)
            request.Velocity.Y += 5.0f;
        request.AllowGroundSnap = !Jumps;
        Jumps = false;
        request.DeltaSeconds = kDt * timeScale;
        request.TimeScale = timeScale;
        const CharacterMoveResult moved = Mover.Move(request);
        Velocity = moved.Velocity;
        On = moved.Support;
    }

    [[nodiscard]] Vec3d At() const { return Mover.GetPosition(); }

    CharacterMover Mover;
    EntityId Name;
    Vec3d Velocity = Vec3d::Zero();
    CharacterSupportResult On;
    bool Jumps = false;
};

struct Room
{
    Room()
    {
        World.SetGravity(kGravity);
        AddFixed(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(40.0f, 0.5f, 40.0f));
    }

    PhysicsBodyId AddFixed(const Vec3d& at, const Vec3d& half, BodyMotion motion = BodyMotion::Static)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(half);
        box.Position = at;
        box.Motion = motion;
        box.Layer = motion == BodyMotion::Static ? CollisionLayer::Static : CollisionLayer::Moving;
        return World.AddBody(box);
    }

    PhysicsWorld World;
};

float LevelDistance(const Vec3d& a, const Vec3d& b) { return std::hypot(a.X - b.X, a.Z - b.Z); }

// Below zero, two that stand upright are in each other.
float Gap(const Walker& a, const Walker& b)
{
    const float over = std::max(std::abs(a.At().Y - b.At().Y) - 2.0f * (kMiddle - kRadius), 0.0f);
    return std::hypot(LevelDistance(a.At(), b.At()), over) - 2.0f * kRadius;
}
} // namespace

TEST(CharactersMeet, TwoWhoWalkIntoEachOtherStop)
{
    Room room;
    Walker a(room.World, Vec3d(-2.0f, kMiddle, 0.0f), 1);
    Walker b(room.World, Vec3d(2.0f, kMiddle, 0.0f), 2);
    float nearest = 10.0f;
    for (int tick = 0; tick < 120; ++tick)
    {
        room.World.Step(kDt);
        a.Move(Vec3d(4.0f, 0.0f, 0.0f));
        b.Move(Vec3d(-4.0f, 0.0f, 0.0f));
        nearest = std::min(nearest, LevelDistance(a.At(), b.At()));
    }
    EXPECT_GT(nearest, kApart - 0.001f);
    EXPECT_LT(LevelDistance(a.At(), b.At()), kApart + 0.05f);
    EXPECT_NEAR(a.At().X + b.At().X, 0.0f, 0.1f) << "they meet in the middle";
    EXPECT_NEAR(a.At().Y, kMiddle, 0.03f);
    EXPECT_NEAR(b.At().Y, kMiddle, 0.03f);
}

TEST(CharactersMeet, OneWhoStandsStillIsNotMoved)
{
    for (const bool walkerFirst : { true, false })
        for (const float aside : { 0.0f, 0.2f })
        {
            Room room;
            Walker stands(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
            Walker walks(room.World, Vec3d(-2.0f, kMiddle, aside), 2);
            float moved = 0.0f;
            for (int tick = 0; tick < 120; ++tick)
            {
                room.World.Step(kDt);
                if (walkerFirst)
                    walks.Move(Vec3d(6.0f, 0.0f, 0.0f));
                stands.Move(Vec3d::Zero());
                if (!walkerFirst)
                    walks.Move(Vec3d(6.0f, 0.0f, 0.0f));
                moved = std::max(moved, LevelDistance(stands.At(), Vec3d::Zero()));
            }
            EXPECT_LT(moved, 0.001f) << "walker first " << walkerFirst << ", aside " << aside;
            EXPECT_EQ(walks.At().X > 1.0f, aside > 0.0f) << "one met off its middle is slid along, " << walks.At().X;
        }
}

TEST(CharactersMeet, OneWhoFollowsASlowerOneKeepsItsPace)
{
    Room room;
    Walker ahead(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
    Walker behind(room.World, Vec3d(-1.0f, kMiddle, 0.0f), 2);
    float least = 10.0f;
    float most = 0.0f;
    for (int tick = 0; tick < 180; ++tick)
    {
        room.World.Step(kDt);
        const float before = behind.At().X;
        ahead.Move(Vec3d(2.0f, 0.0f, 0.0f));
        behind.Move(Vec3d(4.0f, 0.0f, 0.0f));
        if (tick < 60)
            continue;
        least = std::min(least, (behind.At().X - before) / kDt);
        most = std::max(most, (behind.At().X - before) / kDt);
    }
    EXPECT_NEAR(ahead.At().X, 6.0f, 0.05f) << "the one ahead is not hurried";
    EXPECT_NEAR(least, 2.0f, 0.1f);
    EXPECT_NEAR(most, 2.0f, 0.1f);
}

TEST(CharactersMeet, AProfileThatDoesNotMeetCharactersLetsATeamThrough)
{
    constexpr std::uint32_t team = 1u << kFirstGameCollisionChannel;
    constexpr CollisionFilter teammate{ .Is = CollisionChannels::Character | team,
                                        .Meets = kCharacterCollision.Meets & ~CollisionChannels::Character & ~team };
    Room room;
    Walker a(room.World, Vec3d(-1.0f, kMiddle, 0.0f), 1, teammate);
    Walker b(room.World, Vec3d(0.0f, kMiddle, 0.0f), 2, teammate);
    for (int tick = 0; tick < 60; ++tick)
    {
        room.World.Step(kDt);
        a.Move(Vec3d(3.0f, 0.0f, 0.0f));
        b.Move(Vec3d::Zero());
    }
    EXPECT_NEAR(a.At().X, 2.0f, 0.05f);
    EXPECT_NEAR(b.At().X, 0.0f, 0.001f);
}

namespace
{
// `top` stands on `under`, moved in either order.
struct Pair : Room
{
    explicit Pair(bool topFirst, const Vec3d& at = Vec3d(0.0f, kMiddle, 0.0f))
        : Under(World, at, 1)
        , Top(World, at + Vec3d(0.0f, 2.0f * kMiddle + 0.05f, 0.0f), 2)
        , TopFirst(topFirst)
    {
    }

    void Tick(const Vec3d& underWalks = Vec3d::Zero(), const Vec3d& topWalks = Vec3d::Zero())
    {
        World.Step(kDt);
        if (TopFirst)
            Top.Move(topWalks);
        Under.Move(underWalks);
        if (!TopFirst)
            Top.Move(topWalks);
    }

    [[nodiscard]] float Between() const { return Top.At().Y - Under.At().Y; }
    [[nodiscard]] bool IsOn() const
    {
        return Top.On.Surface == Under.Name && Top.On.Kind == CharacterSupportKind::Stable;
    }

    Walker Under;
    Walker Top;
    bool TopFirst;
};
} // namespace

TEST(CharactersMeet, OneWhoseChannelsChangeIsWalkedThroughFromThenOn)
{
    Room room;
    Walker stands(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
    Walker walks(room.World, Vec3d(-2.0f, kMiddle, 0.0f), 2);
    const auto walkForASecond = [&] {
        for (int tick = 0; tick < 60; ++tick)
        {
            room.World.Step(kDt);
            stands.Move(Vec3d::Zero());
            walks.Move(Vec3d(4.0f, 0.0f, 0.0f));
        }
    };
    walkForASecond();
    EXPECT_LT(walks.At().X, -kApart + 0.05f);
    room.World.SetCollisionFilter(stands.Mover.Body(),
                                  { .Is = kCharacterCollision.Is,
                                    .Meets = kCharacterCollision.Meets & ~CollisionChannels::Character });
    walkForASecond();
    EXPECT_GT(walks.At().X, kApart);
    EXPECT_NEAR(stands.At().Y, kMiddle, 0.03f) << "the ground still holds it";
}

TEST(CharactersMeet, OneStandsOnAnothersHead)
{
    for (const bool topFirst : { true, false })
    {
        Pair pair(topFirst);
        for (int tick = 0; tick < 120; ++tick)
            pair.Tick();
        EXPECT_TRUE(pair.IsOn()) << topFirst;
        EXPECT_NEAR(pair.Between(), 2.0f * kMiddle, 0.04f);
        EXPECT_NEAR(pair.Under.At().Y, kMiddle, 0.03f);
    }
}

TEST(CharactersMeet, OneWhoWalksTakesWhoStandsOnTheirHeadAlong)
{
    for (const bool topFirst : { true, false })
    {
        Pair pair(topFirst);
        for (int tick = 0; tick < 30; ++tick)
            pair.Tick();
        for (int tick = 0; tick < 120; ++tick)
            pair.Tick(Vec3d(2.0f, 0.0f, 0.0f));
        EXPECT_TRUE(pair.IsOn()) << topFirst;
        EXPECT_NEAR(pair.Under.At().X, 4.0f, 0.05f);
        // It sets off a tick or two later, on a round head.
        EXPECT_NEAR(pair.Top.At().X, pair.Under.At().X, 0.2f);
    }
}

TEST(CharactersMeet, OneWithAnotherOnTheirHeadCanJumpAndWalkOutFromUnder)
{
    for (const bool topFirst : { true, false })
    {
        Pair pair(topFirst);
        for (int tick = 0; tick < 30; ++tick)
            pair.Tick();
        pair.Under.Jumps = true;
        float highest = 0.0f;
        float leastBetween = 10.0f;
        for (int tick = 0; tick < 90; ++tick)
        {
            pair.Tick();
            highest = std::max(highest, pair.Under.At().Y);
            leastBetween = std::min(leastBetween, pair.Between());
        }
        EXPECT_GT(highest, kMiddle + 1.0f) << topFirst;
        EXPECT_GT(leastBetween, 2.0f * kMiddle - 0.12f) << topFirst;
    }
}

TEST(CharactersMeet, OneWhoLeansOnAnotherInTheAirOrOnTheEdgeOfAHeadIsStillInTheirWay)
{
    for (const bool leanerFirst : { true, false })
        for (const Vec3d& from : { Vec3d(kApart + 0.02f, kMiddle + 0.5f, 0.0f), Vec3d(0.5f, 3.0f * kMiddle, 0.0f) })
        {
            Room room;
            Walker walks(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
            Walker leans(room.World, from, 2);
            float least = 10.0f;
            for (int tick = 0; tick < 60; ++tick)
            {
                room.World.Step(kDt);
                if (leanerFirst)
                    leans.Move(Vec3d(-2.0f, 0.0f, 0.0f));
                walks.Move(Vec3d(2.0f, 0.0f, 0.0f));
                if (!leanerFirst)
                    leans.Move(Vec3d(-2.0f, 0.0f, 0.0f));
                least = std::min(least, Gap(walks, leans));
            }
            EXPECT_GT(least, -0.002f) << "leaner first " << leanerFirst << ", from " << from.X << " " << from.Y;
        }
}

TEST(CharactersMeet, OneOnAHeadThatIsNoLongerMovedIsInTheWay)
{
    Pair pair(false);
    for (int tick = 0; tick < 30; ++tick)
        pair.Tick();
    ASSERT_TRUE(pair.IsOn());
    float highest = 0.0f;
    for (int tick = 0; tick < 60; ++tick)
    {
        pair.World.Step(kDt);
        pair.Under.Jumps = tick == 5;
        pair.Under.Move(Vec3d::Zero());
        highest = std::max(highest, pair.Under.At().Y);
    }
    EXPECT_LT(highest, kMiddle + 0.05f);
}

TEST(CharactersMeet, TheMiddleOneOfThreeJumpsWithTheTopOneAlone)
{
    for (const bool topFirst : { true, false })
    {
        Pair pair(topFirst);
        Walker third(pair.World, pair.Top.At() + Vec3d(0.0f, 2.0f * kMiddle + 0.05f, 0.0f), 3);
        const auto tick = [&] {
            pair.Tick();
            third.Move(Vec3d::Zero());
        };
        for (int settle = 0; settle < 60; ++settle)
            tick();
        pair.Top.Jumps = true;
        float highest = 0.0f;
        for (int rise = 0; rise < 90; ++rise)
        {
            tick();
            highest = std::max(highest, pair.Top.At().Y);
            EXPECT_NEAR(pair.Under.At().Y, kMiddle, 0.03f);
        }
        EXPECT_GT(highest, 3.0f * kMiddle + 1.0f) << topFirst;
        EXPECT_EQ(third.On.Surface, pair.Top.Name) << topFirst;
    }
}

TEST(CharactersMeet, OneWhoseGroundIsGoneFalls)
{
    Room room;
    auto under = std::make_unique<Walker>(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
    Walker top(room.World, Vec3d(0.0f, 3.0f * kMiddle + 0.05f, 0.0f), 2);
    for (int tick = 0; tick < 90; ++tick)
    {
        room.World.Step(kDt);
        if (tick == 30)
            under.reset();
        if (under != nullptr)
            under->Move(Vec3d::Zero());
        top.Move(Vec3d::Zero());
    }
    EXPECT_NEAR(top.At().Y, kMiddle, 0.03f);
}

TEST(CharactersMeet, ALiftTakesTwoWhoStandOnEachOtherUp)
{
    for (const bool topFirst : { true, false })
        for (const float rise : { 1.0f, 3.0f })
        {
            Pair pair(topFirst, Vec3d(10.0f, 0.2f + kMiddle, 0.0f));
            Walker alone(pair.World, Vec3d(12.0f, 0.2f + kMiddle, 0.0f), 3);
            const PhysicsBodyId lift =
                pair.AddFixed(Vec3d(11.0f, 0.1f, 0.0f), Vec3d(2.0f, 0.1f, 1.0f), BodyMotion::Kinematic);
            for (int tick = 0; tick < 30; ++tick)
            {
                pair.Tick();
                alone.Move(Vec3d::Zero());
            }
            pair.World.SetLinearVelocity(lift, Vec3d(0.0f, rise, 0.0f));
            float leastBetween = 10.0f;
            for (int tick = 0; tick < 120; ++tick)
            {
                pair.Tick();
                alone.Move(Vec3d::Zero());
                leastBetween = std::min(leastBetween, pair.Between());
            }
            EXPECT_NEAR(pair.Under.At().Y, alone.At().Y, 0.001f) << "the one on top holds nobody down";
            EXPECT_TRUE(pair.IsOn()) << topFirst << " at " << rise;
            EXPECT_NEAR(pair.Between(), 2.0f * kMiddle, 0.02f + rise * kDt) << topFirst << " at " << rise;
            // The one on top sets off a tick later.
            EXPECT_GT(leastBetween, 2.0f * kMiddle - 2.0f * rise * kDt) << topFirst << " at " << rise;
        }
}

TEST(CharactersMeet, OneWhoIsSetAsideIsPassedUntilItIsNot)
{
    Room room;
    Walker sits(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
    Walker walks(room.World, Vec3d(-1.0f, kMiddle, 0.0f), 2);
    sits.Mover.SetAside(true);
    for (int tick = 0; tick < 40; ++tick)
    {
        room.World.Step(kDt);
        walks.Move(Vec3d(3.0f, 0.0f, 0.0f));
    }
    EXPECT_NEAR(walks.At().X, 1.0f, 0.05f);
    sits.Mover.SetAside(false);
    for (int tick = 0; tick < 60; ++tick)
    {
        room.World.Step(kDt);
        walks.Move(Vec3d(-3.0f, 0.0f, 0.0f));
    }
    EXPECT_NEAR(walks.At().X, kApart, 0.05f);
}

// Each goes in its own time against the other where it now stands.
TEST(CharactersMeet, CharactersAtDifferentScalesCollideConsistently)
{
    for (const std::array scales : { std::array{ 0.25f, 1.0f }, std::array{ 1.0f, 0.25f }, std::array{ 0.5f, 0.5f },
                                     std::array{ 2.0f, 1.0f } })
    {
        Room room;
        Walker a(room.World, Vec3d(-1.5f, kMiddle, 0.0f), 1);
        Walker b(room.World, Vec3d(1.5f, kMiddle, 0.0f), 2);
        float nearest = 10.0f;
        for (int tick = 0; tick < 240; ++tick)
        {
            room.World.Step(kDt);
            a.Move(Vec3d(3.0f, 0.0f, 0.0f), scales[0]);
            b.Move(Vec3d(-3.0f, 0.0f, 0.0f), scales[1]);
            nearest = std::min(nearest, LevelDistance(a.At(), b.At()));
        }
        EXPECT_GT(nearest, kApart - 0.001f) << scales[0] << " and " << scales[1];
        EXPECT_LT(LevelDistance(a.At(), b.At()), kApart + 0.05f) << scales[0] << " and " << scales[1];
        // As far as each goes in the same time.
        const float met = -1.5f + (3.0f - kApart) * scales[0] / (scales[0] + scales[1]);
        EXPECT_NEAR(a.At().X, met, 0.1f) << scales[0] << " and " << scales[1];
    }
}

TEST(CharactersMeet, TwoInOnePlaceAreMovedApart)
{
    Room room;
    Walker a(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
    Walker b(room.World, Vec3d(0.2f, kMiddle, 0.0f), 2);
    for (int tick = 0; tick < 10; ++tick)
    {
        room.World.Step(kDt);
        a.Move(Vec3d::Zero());
        b.Move(Vec3d::Zero());
    }
    EXPECT_GT(LevelDistance(a.At(), b.At()), kApart - 0.001f);
}

TEST(CharactersMeet, ACrateThrownAtOneWithAnotherBehindMovesNeither)
{
    Room room;
    Walker struck(room.World, Vec3d(0.0f, kMiddle, 0.0f), 1);
    Walker behind(room.World, Vec3d(kApart + 0.03f, kMiddle, 0.0f), 2);
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(0.4f, 0.4f, 0.4f));
    crate.Position = Vec3d(-2.0f, kMiddle, 0.0f);
    crate.Motion = BodyMotion::Dynamic;
    crate.Mass = 60.0f;
    const PhysicsBodyId thrown = room.World.AddBody(crate);
    room.World.SetLinearVelocity(thrown, Vec3d(10.0f, 0.0f, 0.0f));
    for (int tick = 0; tick < 60; ++tick)
    {
        room.World.Step(kDt);
        struck.Move(Vec3d::Zero());
        behind.Move(Vec3d::Zero());
    }
    EXPECT_NEAR(struck.At().X, 0.0f, 0.05f);
    EXPECT_NEAR(behind.At().X, kApart + 0.03f, 0.001f);
}
