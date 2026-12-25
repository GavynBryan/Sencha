// A contact line runs in the room its thrower stands in. Where its root is past an opening they are not, it runs from the
// opening on, and none is thrown the other way (docs/gameplay/contact-lines.md).

#include "OpeningsInWalls.h"

#include <controller/AimOrigin.h>
#include <line/ContactLineSystem.h>

#include <gtest/gtest.h>

#include <vector>

using namespace openings_in_walls;

namespace
{
constexpr AssetId kLinePrefab{ 0x11E0 };

// Its aim origin is `eye` from its middle, in its own axes.
struct Thrower : OpeningsInWalls
{
    explicit Thrower(const Vec3d& eye, WallMadeOf wall = WallMadeOf::ABox)
        : OpeningsInWalls({}, wall)
        , Lines(Entities(), ContactLineSystem::Services{ .Physics = &Physics, .Prefabs = &Prefabs, .Projectiles = System,
                                                         .LocalCollision = &Sets })
    {
        Entities().AddComponent<AimOrigin>(Shooter, AimOrigin{ eye });
        // Level geometry, which a line stays in: nothing with attributes is.
        for (const EntityId target : { RoomTarget, HallTarget })
            Entities().RemoveComponent<AttributeSet>(target);
        Prefabs.Register(kLinePrefab, [](World& world, StoragePartitionId partition) {
            const EntityId root = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(root, LocalTransform{});
            world.AddComponent<WorldTransform>(root, WorldTransform{});
            ContactLine line;
            line.AnchorSeconds = 60.0f;
            world.AddComponent<ContactLine>(root, line);
            return std::vector<EntityId>{ root };
        });
    }

    VerbAdmission Throw(const Vec3d& at)
    {
        VerbInvocation invocation;
        invocation.Owner = LeaseOwner{ Shooter };
        invocation.Tick = TickIndex + 1;
        return Lines.Extend(invocation, Shooter, AssetRef{ AssetType::Scene, "asset://line.smap", kLinePrefab },
                            AssetRef{ AssetType::Scene, "asset://bolt.smap", Prefab }, at);
    }

    void TickLine(int ticks)
    {
        for (int tick = 0; tick < ticks; ++tick)
        {
            Tick();
            FixedLogicContext fixed{ .Config = Config,
                                     .Runtime = Runtime,
                                     .Time = FixedSimTime{ .DeltaSeconds = TickSeconds, .TickIndex = TickIndex },
                                     .Entities = Entities(),
                                     .Partitions = Logic };
            Lines.FixedLogic(fixed);
        }
    }

    std::vector<ContactLineState> Out()
    {
        std::vector<ContactLineState> out;
        std::as_const(Entities()).ForEachComponent<ContactLineState>(
            [&](EntityId, const ContactLineState& state) { out.push_back(state); });
        return out;
    }

    ContactLineSystem Lines;
};
} // namespace

TEST(ContactLinePastOpening, ThrownWithItsRootStillInTheOpeningItRunsFromTheOpeningAndStays)
{
    for (const WallMadeOf wall : { WallMadeOf::ABox, WallMadeOf::AMesh })
    {
        Thrower scene(kIn * 0.8f, wall);
        scene.Stand(scene.HallDoor, 0.5f);
        ASSERT_EQ(scene.Throw(scene.HallDoor.TransformPoint(kOut * OpeningsInWalls::kTargetFace)), VerbAdmission::Accepted);
        ASSERT_EQ(scene.Out().size(), 1u);
        EXPECT_NEAR((scene.Out()[0].Tip - scene.HallDoor.Position).Magnitude(), 0.0f, 0.02f) << "where the opening is";
        scene.TickLine(12);
        ASSERT_EQ(scene.Out().size(), 1u) << "the wall it comes out of does not cut it";
        EXPECT_EQ(scene.Out()[0].Stage, ContactLineStage::Anchored);
        EXPECT_NEAR((scene.Out()[0].Tip - scene.HallDoor.TransformPoint(kOut * OpeningsInWalls::kTargetFace)).Magnitude(),
                    0.0f, 0.02f);
    }
}

TEST(ContactLinePastOpening, OneThatIsOutIsNotCutWhenItsRootGoesIntoTheOpeningFirst)
{
    Thrower scene(kIn * 0.8f);
    scene.Stand(scene.RoomDoor, 1.5f);
    ASSERT_EQ(scene.Throw(scene.RoomDoor.TransformPoint(kOut * OpeningsInWalls::kTargetFace)), VerbAdmission::Accepted);
    scene.TickLine(12);
    ASSERT_EQ(scene.Out().size(), 1u);
    ASSERT_EQ(scene.Out()[0].Stage, ContactLineStage::Anchored);
    scene.Stand(scene.RoomDoor, 0.3f);
    scene.TickLine(5);
    ASSERT_EQ(scene.Out().size(), 1u);
    EXPECT_EQ(scene.Out()[0].Stage, ContactLineStage::Anchored);
}

TEST(ContactLinePastOpening, NoneIsThrownOnThroughTheOpening)
{
    Thrower scene(kIn * 0.8f);
    scene.Stand(scene.RoomDoor, 0.5f);
    EXPECT_EQ(scene.Throw(scene.RoomDoor.TransformPoint(kIn * 5.0f)), VerbAdmission::Refused);
    EXPECT_TRUE(scene.Out().empty());
    EXPECT_EQ(ProjectilesInFlight(scene.Entities()), 0u);
}
