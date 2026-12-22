#pragma once

// Two linked doors, each set flat on a wall half a metre thick: the room's faces -Z at the
// origin, spanning x -1..1 and y -2..2; the hall's faces -X at x = 40.

#include "LinkedZonesFixture.h"

#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace linked_zones
{
    inline constexpr LinkId kFlushDoor{ 0xe1 };
    inline constexpr float kHallDoorX = 40.0f;
    inline const EntityId kRoomWall{ 51, 1 };
    inline const EntityId kHallWall{ 52, 1 };
    inline const Vec3d kIntoTheRoomDoor(0.0f, 0.0f, 1.0f);
    inline const Vec3d kOutOfTheHallDoor(-1.0f, 0.0f, 0.0f);

    struct FlushDoors
    {
        explicit FlushDoors(std::uint32_t directions = DockDirectionBoth)
            : Links{ MakeResolvedLink(kFlushDoor, At(Vec3d::Zero()), At(Vec3d(kHallDoorX, 0.0f, 0.0f), 90.0f),
                                      Vec2d{ 1.0f, 2.0f }, directions) }
        {
            Physics.SetShapeCache(&Shapes);
            Box(kRoomWall, Vec3d(0.0f, 0.0f, 0.25f), Vec3d(6.0f, 4.0f, 0.25f));
            Box(kHallWall, Vec3d(kHallDoorX + 0.25f, 0.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
        }

        PhysicsBodyId Box(EntityId entity, const Vec3d& centre, const Vec3d& half)
        {
            BodyDesc box;
            box.Shape = CollisionShape::MakeBox(half);
            box.Position = centre;
            box.Motion = BodyMotion::Static;
            box.Layer = CollisionLayer::Static;
            box.UserData = PackEntity(entity);
            const PhysicsBodyId body = Physics.AddBody(box);
            EXPECT_TRUE(body.IsValid());
            return body;
        }

        void Build()
        {
            Sets.Reconcile(Links);
            (void)Sets.BuildPending();
            ASSERT_TRUE(Sets.Find({ kFlushDoor, DockSide::A }));
        }

        PhysicsWorld Physics;
        CollisionShapeCache Shapes;
        LocalCollisionSets Sets{ Physics, Shapes };
        std::vector<ResolvedLink> Links;
    };
}
