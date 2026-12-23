// Where a character's capsule finds room around an aperture (movement/CharacterRoom.h).

#include "LinkCrossingHost.h"

#include <math/geometry/3d/ApertureFrame.h>
#include <movement/CharacterRoom.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>

#include <gtest/gtest.h>

#include <optional>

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
        EXPECT_TRUE(CharacterHasRoomAt(physics, character, shape, *room, {})) << ceiling;
        EXPECT_GE(ApertureSignedDistance(exit, *room), ApertureSignedDistance(exit, centre) - 1e-3f) << ceiling;
    }
}
