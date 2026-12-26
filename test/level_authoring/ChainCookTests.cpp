// A chain from the Chain tool's plan through the level cook and the zone import, stepped: what the
// designer placed hangs, holds its weight, and stays in one piece.

#include "../editor/LinkPrefabs.h"
#include "../physics/AuthoredJointScene.h"
#include "../level_cook/CookedSmapReaders.h"
#include "cook/DocumentCook.h"
#include "document/DocumentSerialization.h"
#include "document/placement/PlacementCommand.h"
#include "commands/ICommand.h"
#include "selection/SelectionContext.h"
#include "selection/SelectionService.h"

#include <world/build/EntityBuildPackage.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace
{
class ChainCookTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { RegisterDocumentSerializers(); }

    void SetUp() override
    {
        Level.SetContentRoots({ Prefabs.Root });
        Rope = Prefabs.Write("rope", CollisionShape::MakeCapsule(0.03f, 0.1f));
    }

    void Run(const ChainSettings& settings, const ChainEnd& from, const ChainEnd& to)
    {
        const ChainLinkReading link = ReadChainLink(Rope, Level);
        ASSERT_TRUE(link.Refusal.empty()) << link.Refusal;
        const PlacementSubject prefab{ .What = PlacementSubject::Kind::SceneSource, .Key = Rope };
        const std::unique_ptr<ICommand> command =
            MakePlacementCommand(PendingChain(prefab, PlanChain(link.Link, settings, from, to)), Level, Selection);
        ASSERT_NE(command, nullptr);
        command->Execute();
    }

    // Cooks what the document holds and puts it in a running level.
    void Open(AuthoredJointScene& level)
    {
        ASSERT_TRUE(Level.SaveAs((Prefabs.Root / "room.sscene").generic_string()));
        const DocumentCookResult result = CookDocument(Prefabs.Root / "room.sscene", Prefabs.Root, &Prefabs.Logging);
        ASSERT_TRUE(result.Success) << result.Error;
        EntityBuildPackage package;
        SmapError error;
        ASSERT_TRUE(BuildEntityPackageFromSmap(ReadCookedScene(result.CookedScenePath), level.Serializers, package, {}, &error))
            << error.Message;
        ZoneImportError refused;
        ASSERT_TRUE(ImportPackageIntoPartition(level.Entities(), level.Schema, package, AuthoredJointScene::kHere, {},
                                               level.Serializers, level.Context, &refused))
            << refused.Message;
    }

    std::vector<EntityId> JointsIn(AuthoredJointScene& level)
    {
        std::vector<EntityId> joints;
        level.Reader().ForEachComponent<PhysicsJoint>([&](EntityId entity, const PhysicsJoint&) { joints.push_back(entity); });
        return joints;
    }

    LinkPrefabs Prefabs;
    EditorDocument Level{ Prefabs.Logging };
    SelectionContext Context;
    SelectionService Selection{ Context };
    std::string Rope;
};

constexpr Vec3d kHook(0.0f, 5.0f, 0.0f);
} // namespace

TEST_F(ChainCookTest, AChainHoldsAHeavyWeightThatSwings)
{
    const EntityId crate = LinkPrefabs::AddBody(Level, CollisionShape::MakeBox(Vec3d(0.25f, 0.25f, 0.25f)),
                                                RigidBody{ .Mass = 100.0f }, Transform3f::Translation(Vec3d(2.0f, 3.0f, 0.0f)));
    const PersistentEntityId weight = Level.GetScene().PersistentIdOf(crate);
    const Vec3d on(2.0f, 3.25f, 0.0f);
    Run({}, { .Point = kHook }, { .Point = on, .Body = weight, .IsHeld = true, .CanMove = true });

    AuthoredJointScene level;
    Open(level);
    const float length = (on - kHook).Magnitude();
    float lowest = 100.0f;
    for (int tick = 0; tick < 600; ++tick)
    {
        level.Tick();
        const Vec3d held = level.PointOf(level.Find(weight), Vec3d(0.0f, 0.25f, 0.0f));
        ASSERT_LT((held - kHook).Magnitude(), length * 1.01f) << "stretched at tick " << tick;
        lowest = std::min(lowest, held.Y);
    }
    EXPECT_NEAR(lowest, kHook.Y - length, 0.05f) << "it swung through the bottom";
    const std::vector<EntityId> joints = JointsIn(level);
    EXPECT_EQ(joints.size(), 13u + 2u); // before each link, at the weight, and the tie
    for (const EntityId joint : joints)
        EXPECT_TRUE(level.IsMade(joint));
}

TEST_F(ChainCookTest, ALooseChainPlacedSidewaysFallsAndHangs)
{
    Run({}, { .Point = kHook }, { .Point = kHook + Vec3d(2.0f, 0.0f, 0.0f) });
    AuthoredJointScene level;
    Open(level);
    level.Tick(1800);
    std::size_t links = 0;
    level.Reader().ForEachComponent<RigidBody>([&](EntityId entity, const RigidBody&) {
        ++links;
        const Vec3d at = level.PoseOf(entity).Position;
        EXPECT_NEAR(at.X, kHook.X, 0.15f);
        EXPECT_LT(at.Y, kHook.Y);
        EXPECT_GT(at.Y, kHook.Y - 2.0f);
    });
    EXPECT_EQ(links, 10u);
}

// Overlapping neighbours that met each other would be thrown apart the moment they moved.
TEST_F(ChainCookTest, OverlappingLinksLieQuiet)
{
    Run({}, { .Point = kHook }, { .Point = kHook - Vec3d(0.0f, 2.0f, 0.0f) });
    AuthoredJointScene level;
    Open(level);
    for (int tick = 0; tick < 120; ++tick)
    {
        level.Tick();
        level.Reader().ForEachComponent<RigidBody>([&](EntityId entity, const RigidBody&) {
            ASSERT_LT(std::abs(level.PoseOf(entity).Position.X - kHook.X), 0.005f) << tick;
        });
    }
}

TEST_F(ChainCookTest, WithoutItsTieTheSameChainStretches)
{
    const auto stretched = [this](bool isTied) {
        EditorDocument fresh(Prefabs.Logging);
        fresh.SetContentRoots({ Prefabs.Root });
        const EntityId crate = LinkPrefabs::AddBody(fresh, CollisionShape::MakeBox(Vec3d(0.25f, 0.25f, 0.25f)),
                                                    RigidBody{ .Mass = 100.0f },
                                                    Transform3f::Translation(Vec3d(0.0f, 0.75f, 0.0f)));
        const PersistentEntityId weight = fresh.GetScene().PersistentIdOf(crate);
        const PlacementSubject prefab{ .What = PlacementSubject::Kind::SceneSource, .Key = Rope };
        const ChainPlan plan = PlanChain(ReadChainLink(Rope, fresh).Link, { .IsTied = isTied }, { .Point = kHook },
                                         { .Point = Vec3d(0.0f, 1.0f, 0.0f), .Body = weight, .IsHeld = true, .CanMove = true });
        MakePlacementCommand(PendingChain(prefab, plan), fresh, Selection)->Execute();
        EXPECT_TRUE(fresh.SaveAs((Prefabs.Root / "room.sscene").generic_string()));
        EXPECT_TRUE(Level.Load((Prefabs.Root / "room.sscene").generic_string()));
        AuthoredJointScene level;
        Open(level);
        level.Tick(300);
        return (level.PointOf(level.Find(weight), Vec3d(0.0f, 0.25f, 0.0f)) - kHook).Magnitude() / 4.0f - 1.0f;
    };
    EXPECT_LT(stretched(true), 0.01f);
    EXPECT_GT(stretched(false), 0.05f);
}
