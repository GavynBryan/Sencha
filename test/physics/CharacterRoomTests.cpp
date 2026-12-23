// Where a character's capsule finds room around an aperture (movement/CharacterRoom.h).

#include "LinkCrossingHost.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <movement/CharacterRoom.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>

#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <vector>

using namespace LinkCrossingTest;

// Coming down off the ceiling takes it nearer a plane that leans back, and it still has to end up in front.
TEST(CharacterRoom, StandingUpUnderALowCeilingEndsInFrontOfAnExitThatLeansBack)
{
    const CharacterController shape{};
    const EntityId character{ 7, 1 };
    const Quatf leaning = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(10.0f));
    const ApertureFrame exit =
        MakeApertureFrame(Transform3f(Vec3d::Zero(), leaning, Vec3d::One()), Vec2d{ 2.0f, 2.0f });
    for (const float ceiling : { 0.3f, 0.35f, 0.4f })
    {
        PhysicsWorld physics;
        (void)AddStaticBox(physics, Vec3d(20.0f, 0.5f, 20.0f), Vec3d(0.0f, ceiling + 0.5f, 0.0f));
        const Vec3d centre = exit.Normal * 0.02f;
        const std::optional<Vec3d> room = NearestRoomToStandUp(physics, character, shape, exit, Vec3d::Up(), centre, {});
        ASSERT_TRUE(room.has_value()) << ceiling;
        EXPECT_TRUE(CharacterHasRoomAt(physics, character, shape, Vec3d::Up(), *room, {})) << ceiling;
        EXPECT_GE(ApertureSignedDistance(exit, *room), ApertureSignedDistance(exit, centre) - 1e-3f) << ceiling;
    }
}

// Every place found for a capsule along a turned up, around the same things turned with it, is the upright one turned.
TEST(CharacterRoom, ATurnedCapsuleFindsTheTurnedPlaces)
{
    struct Block
    {
        Vec3d HalfExtents;
        Vec3d Centre;
    };
    const std::array<Block, 5> blocks{ {
        { Vec3d(10.0f, 0.5f, 5.0f), Vec3d(0.0f, -0.5f, 6.0f) }, // the floor either side of an opening in it
        { Vec3d(10.0f, 0.5f, 5.0f), Vec3d(0.0f, -0.5f, -6.0f) },
        { Vec3d(4.5f, 0.5f, 1.0f), Vec3d(5.5f, -0.5f, 0.0f) },
        { Vec3d(4.5f, 0.5f, 1.0f), Vec3d(-5.5f, -0.5f, 0.0f) },
        { Vec3d(1.0f, 0.2f, 1.0f), Vec3d(0.0f, 2.1f, 4.0f) }, // and a low ceiling
    } };
    const EntityId character{ 7, 1 };
    const CharacterController shape{};
    const auto placesFor = [&](const Quatf& turn) {
        PhysicsWorld physics;
        for (const Block& block : blocks)
        {
            BodyDesc body;
            body.Shape = CollisionShape::MakeBox(block.HalfExtents);
            body.Position = turn.RotateVector(block.Centre);
            body.Rotation = turn;
            body.Motion = BodyMotion::Static;
            body.Layer = CollisionLayer::Static;
            (void)physics.AddBody(body);
        }
        const Vec3d up = turn.RotateVector(Vec3d::Up()).Normalized();
        const auto opening = [&](const Quatf& facing) {
            return MakeApertureFrame(Transform3f(Vec3d::Zero(), turn * facing, Vec3d::One()), Vec2d{ 1.0f, 1.0f });
        };
        const ApertureFrame inTheFloor = opening(Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f)));
        const ApertureFrame inAWall = opening(Quatf::Identity());
        const auto at = [&](float x, float y, float z) { return turn.RotateVector(Vec3d(x, y, z)); };
        std::vector<std::optional<Vec3d>> found{
            NearestRoomOnRim(physics, character, shape, inTheFloor, up, at(0.3f, 0.2f, 0.1f), {}),
            NearestRoomInFront(&physics, character, shape, inAWall, up, at(0.0f, 0.4f, -0.1f), {}),
            NearestRoomToStandUp(physics, character, shape, inAWall, up, at(0.0f, 0.4f, -3.0f), {}),
            RoomToStepOut(physics, character, EntityId{ 8, 1 }, shape, up, at(2.0f, 1.5f, 2.0f), at(2.0f, 0.4f, 3.0f), {}),
        };
        for (std::optional<Vec3d>& place : found)
            if (place)
                place = turn.Conjugate().RotateVector(*place);
        // Under the ceiling, 1.9 m up, there is room to stand and none to lie across.
        const Vec3d under = at(0.0f, 0.95f, 4.0f);
        EXPECT_TRUE(CharacterHasRoomAt(physics, character, shape, up, under, {}));
        return found;
    };
    const std::vector<std::optional<Vec3d>> upright = placesFor(Quatf::Identity());
    ASSERT_TRUE(upright[0] && upright[3]);
    for (const Vec3d& degrees : { Vec3d(90, 0, 0), Vec3d(-90, 0, 0), Vec3d(0, 0, 90), Vec3d(180, 0, 0), Vec3d(37, 71, -112) })
    {
        const std::vector<std::optional<Vec3d>> turned = placesFor(Quatf::FromPitchYawRollDegrees(degrees));
        for (std::size_t index = 0; index < upright.size(); ++index)
        {
            ASSERT_EQ(turned[index].has_value(), upright[index].has_value()) << index << ", turned by " << degrees;
            if (upright[index])
            {
                EXPECT_LT((*turned[index] - *upright[index]).Magnitude(), 0.001f) << index << ", turned by " << degrees;
            }
        }
    }
}
