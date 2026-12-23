// CharacterMover stood along an up that is not the world's: the same scene, turned with the character, gives the
// same motion in the character's own frame.

#include <gtest/gtest.h>

#include <math/Angle.h>
#include <physics/CharacterMover.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsWorld.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace
{
constexpr float kFixedDt = 1.0f / 60.0f;
constexpr float kGravity = 9.81f;
constexpr int kTicks = 120;
constexpr float kSamePlace = 0.001f;

struct Box
{
    Vec3d Centre;
    Vec3d HalfExtents;
    Quatf Rotation = Quatf::Identity();
};

// As it would be for a character standing as the world does, starting at `Start`.
struct Scene
{
    std::string Name;
    std::vector<Box> Boxes;
    Vec3d Start;
    Vec3d Walk;
    std::vector<Vec3d> Triangles{};
};

struct Turn
{
    std::string Name;
    Quatf Rotation;
};

struct Tick
{
    Vec3d Position;
    Vec3d Velocity;
    CharacterSupportKind Support = CharacterSupportKind::None;
};

const Box kFloor{ Vec3d(0.0f, -0.5f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f) }; // top at y = 0
const Vec3d kStanding(0.0f, 0.92f, 0.0f);

std::vector<Turn> Turns()
{
    const auto turned = [](float pitch, float yaw, float roll) {
        return Quatf::FromPitchYawRollDegrees(Vec3d(pitch, yaw, roll));
    };
    return { { "onto the wall behind", turned(90.0f, 0.0f, 0.0f) },
             { "onto the wall in front", turned(-90.0f, 0.0f, 0.0f) },
             { "onto the left wall", turned(0.0f, 0.0f, -90.0f) },
             { "onto the right wall", turned(0.0f, 0.0f, 90.0f) },
             { "onto the ceiling", turned(180.0f, 0.0f, 0.0f) },
             { "onto the ceiling, turned", turned(0.0f, 33.0f, 180.0f) },
             { "onto a 45 degree slope", turned(45.0f, 0.0f, 0.0f) },
             { "onto no axis at all", turned(37.0f, 71.0f, -112.0f) } };
}

// The scene and the character turned by `turn` about the origin, and what it did, turned back.
std::vector<Tick> MotionThrough(const Scene& scene, const Quatf& turn)
{
    CollisionShapeCache shapes;
    PhysicsWorld world;
    world.SetShapeCache(&shapes);
    if (!scene.Triangles.empty())
    {
        BodyDesc desc;
        desc.MeshShape = shapes.BuildMesh(scene.Triangles).Shape;
        desc.Rotation = turn;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        (void)world.AddBody(desc);
    }
    for (const Box& box : scene.Boxes)
    {
        BodyDesc desc;
        desc.Shape = CollisionShape::MakeBox(box.HalfExtents);
        desc.Position = turn.RotateVector(box.Centre);
        desc.Rotation = (turn * box.Rotation).Normalized();
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        (void)world.AddBody(desc);
    }

    const Vec3d up = turn.RotateVector(Vec3d::Up()).Normalized();
    CharacterMoverConfig config;
    config.Up = up;
    CharacterMover mover(world, config, turn.RotateVector(scene.Start));

    std::vector<Tick> ticks;
    float rising = 0.0f;
    CharacterSupportKind support = CharacterSupportKind::None;
    for (int tick = 0; tick < kTicks; ++tick)
    {
        if (support == CharacterSupportKind::Stable)
            rising = std::max(rising, 0.0f);
        rising -= kGravity * kFixedDt;

        CharacterMoveRequest request(up * -kGravity, up);
        request.Velocity = turn.RotateVector(scene.Walk) + up * rising;
        request.DeltaSeconds = kFixedDt;
        const CharacterMoveResult moved = mover.Move(request);
        support = moved.Support.Kind;
        rising = moved.Velocity.Dot(up);
        ticks.push_back({ turn.Conjugate().RotateVector(moved.Position),
                          turn.Conjugate().RotateVector(moved.Velocity), support });
    }
    return ticks;
}

void ExpectTheSameMotion(const Scene& scene, const std::vector<Tick>& upright)
{
    for (const Turn& turn : Turns())
    {
        SCOPED_TRACE(scene.Name + ", " + turn.Name);
        const std::vector<Tick> turned = MotionThrough(scene, turn.Rotation);
        float across = 0.0f;
        float along = 0.0f;
        int supportedOtherwise = 0;
        for (int tick = 0; tick < kTicks; ++tick)
        {
            const Vec3d apart = turned[tick].Position - upright[tick].Position;
            across = std::max(across, Vec3d(apart.X, 0.0f, apart.Z).Magnitude());
            along = std::max(along, std::abs(apart.Y));
            supportedOtherwise += turned[tick].Support != upright[tick].Support ? 1 : 0;
        }
        EXPECT_LE(across, kSamePlace) << "across its up";
        EXPECT_LE(along, kSamePlace) << "along its up";
        EXPECT_EQ(supportedOtherwise, 0) << "ticks held up otherwise";
    }
}

Box Ramp(float degrees)
{
    // Rises towards +X from the origin, its top through it.
    const Quatf rotation = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(degrees));
    return Box{ rotation.RotateVector(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(30.0f, 0.5f, 10.0f), rotation };
}
} // namespace

TEST(CharacterMoverAlongUp, ItStandsWithoutSliding)
{
    const Scene scene{ "standing", { kFloor }, kStanding, Vec3d::Zero() };
    const std::vector<Tick> upright = MotionThrough(scene, Quatf::Identity());
    ASSERT_EQ(upright.back().Support, CharacterSupportKind::Stable);
    ExpectTheSameMotion(scene, upright);
}

// A floor and three steps as a level's mesh has them, the first riser at x = 1. Which tick a riser is taken on is a
// matter of rounding, for an upright character too, so what is asked is that it gets up.
TEST(CharacterMoverAlongUp, ItWalksUpAStairWhicheverWayItFaces)
{
    constexpr int kSteps = 3;
    constexpr float kTread = 0.4f;
    std::vector<Turn> turns = Turns();
    turns.push_back({ "upright", Quatf::Identity() });
    for (const float rise : { 0.2f, 0.34f })
    {
        Scene scene{ "stair", {}, kStanding, Vec3d(2.0f, 0.0f, 0.0f) };
        const auto quad = [&](const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d) {
            scene.Triangles.insert(scene.Triangles.end(), { a, b, c, a, c, d });
        };
        const auto level = [&](float from, float to, float y) {
            quad(Vec3d(from, y, -5.0f), Vec3d(from, y, 5.0f), Vec3d(to, y, 5.0f), Vec3d(to, y, -5.0f));
        };
        level(-20.0f, 1.0f, 0.0f);
        for (int step = 0; step < kSteps; ++step)
        {
            const float x = 1.0f + kTread * static_cast<float>(step);
            const float bottom = rise * static_cast<float>(step);
            quad(Vec3d(x, bottom, -5.0f), Vec3d(x, bottom, 5.0f), Vec3d(x, bottom + rise, 5.0f),
                 Vec3d(x, bottom + rise, -5.0f));
            level(x, step + 1 < kSteps ? x + kTread : 40.0f, bottom + rise);
        }
        for (const Turn& turn : turns)
        {
            int notUp = 0;
            for (int heading = 0; heading < 360; heading += 5)
            {
                const Quatf facing =
                    Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, static_cast<float>(heading), 0.0f));
                const Tick last = MotionThrough(scene, turn.Rotation * facing).back();
                notUp += last.Position.Y < 0.9f + rise * static_cast<float>(kSteps) - 0.01f ? 1 : 0;
            }
            EXPECT_EQ(notUp, 0) << "of 72 headings, risers of " << rise << " m, " << turn.Name;
        }
    }
}

TEST(CharacterMoverAlongUp, ItWalksUpAGentleSlopeAndNotASteepOne)
{
    const Scene gentle{ "gentle slope", { Ramp(40.0f) }, Vec3d(0.0f, 1.2f, 0.0f), Vec3d(2.0f, 0.0f, 0.0f) };
    const std::vector<Tick> climbed = MotionThrough(gentle, Quatf::Identity());
    ASSERT_EQ(climbed.back().Support, CharacterSupportKind::Stable);
    ASSERT_GT(climbed.back().Position.Y, 2.0f);
    ExpectTheSameMotion(gentle, climbed);

    const Scene steep{ "steep slope", { Ramp(60.0f) }, Vec3d(0.0f, 1.4f, 0.0f), Vec3d(2.0f, 0.0f, 0.0f) };
    const std::vector<Tick> slid = MotionThrough(steep, Quatf::Identity());
    ASSERT_EQ(slid.back().Support, CharacterSupportKind::Steep);
    ASSERT_LT(slid.back().Position.Y, 1.4f);
    ExpectTheSameMotion(steep, slid);
}

TEST(CharacterMoverAlongUp, WhatItsSideBrushesHoldsNothingUp)
{
    const Scene scene{ "side brush",
                       { Box{ Vec3d(1.5f, 0.0f, 0.0f), Vec3d(0.5f, 50.0f, 5.0f) } }, // face at x = 1
                       Vec3d(0.6f, 0.0f, 0.0f), Vec3d(4.5f, 0.0f, 0.0f) };
    const std::vector<Tick> upright = MotionThrough(scene, Quatf::Identity());
    ASSERT_NEAR(upright.back().Position.X, 0.68f, 0.01f) << "it was not against the wall";
    for (const Tick& tick : upright)
        ASSERT_EQ(tick.Support, CharacterSupportKind::None);
    ExpectTheSameMotion(scene, upright);
}

TEST(CharacterMoverAlongUp, ANewUpTurnsItAboutItsCentre)
{
    PhysicsWorld world;
    const Vec3d centre(3.0f, 2.0f, -4.0f);
    CharacterMover mover(world, CharacterMoverConfig{}, centre);
    CharacterMoveRequest request(Vec3d::Zero(), Vec3d(1.0f, 0.0f, 0.0f));
    request.DeltaSeconds = kFixedDt;
    EXPECT_EQ(mover.Move(request).Position, centre);
}
