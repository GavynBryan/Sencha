// A root that came out of a link at an end letting no traveller in is remembered
// there while it stays within reach of the end, so its trailing half is still
// drawn through the link: docs/zone/links.md, "Recent exits".

#include "LinkedViewTestScene.h"

#include <ecs/World.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/RecentLinkExits.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
constexpr LinkId kLink{ 5 };
constexpr Vec3d kExitEnd{ 20.0f, 0.0f, 0.0f };

struct ExitScene
{
    World Entities;
    std::vector<ResolvedLink> Active;

    ExitScene()
    {
        Entities.RegisterComponent<WorldTransform>();
        Active.push_back(LinkedViewTestScene::Link(kLink.Value, LinkedViewTestScene::Aperture(Vec3d::Zero(), 0.0f),
                                                   LinkedViewTestScene::Aperture(kExitEnd, 180.0f),
                                                   StoragePartitionId{ 1 }, StoragePartitionId{ 2 },
                                                   DockDirectionAToB));
    }

    EntityId At(Vec3d position)
    {
        const EntityId entity = Entities.CreateEntity();
        WorldTransform transform{};
        transform.Value.Position = position;
        Entities.AddComponent(entity, transform);
        return entity;
    }

    const RecentLinkExits* Exits() const { return Entities.TryGetResource<RecentLinkExits>(); }
};

CrossingEnd EnteredAt(DockSide side, std::uint32_t directions)
{
    return CrossingEnd{ .Link = kLink, .Entered = side, .Directions = directions };
}
} // namespace

TEST(RecentLinkExits, AnyCameOutOfAnswersForTheEndWhoeverCameOut)
{
    RecentLinkExits exits;
    EXPECT_FALSE(exits.AnyCameOutOf(kLink, DockSide::B));
    ASSERT_TRUE(exits.Record(EntityId{ 3, 1 }, kLink, DockSide::B));
    EXPECT_TRUE(exits.AnyCameOutOf(kLink, DockSide::B));
    EXPECT_FALSE(exits.AnyCameOutOf(kLink, DockSide::A));
    EXPECT_FALSE(exits.AnyCameOutOf(LinkId{ 6 }, DockSide::B));
}

TEST(RecentLinkExits, ACrossingOutOfAnEndLettingNoOneInIsRecorded)
{
    ExitScene scene;
    const EntityId root = scene.At(kExitEnd);
    RecordLinkExit(scene.Entities, root, EnteredAt(DockSide::A, DockDirectionAToB));
    ASSERT_NE(scene.Exits(), nullptr);
    EXPECT_TRUE(scene.Exits()->CameOutOf(root, kLink, DockSide::B));
    EXPECT_FALSE(scene.Exits()->CameOutOf(root, kLink, DockSide::A));
}

TEST(RecentLinkExits, ACrossingOutOfAnEndLettingTravellersInRecordsNothingAndForgetsTheLast)
{
    ExitScene scene;
    const EntityId root = scene.At(kExitEnd);
    RecordLinkExit(scene.Entities, root, EnteredAt(DockSide::B, DockDirectionBoth));
    EXPECT_EQ(scene.Exits(), nullptr) << "no resource until something needs recording";

    RecordLinkExit(scene.Entities, root, EnteredAt(DockSide::A, DockDirectionAToB));
    RecordLinkExit(scene.Entities, root, EnteredAt(DockSide::B, DockDirectionBoth));
    EXPECT_TRUE(scene.Exits()->Entries().empty());
}

TEST(RecentLinkExits, ADockCrossingRecordsNothing)
{
    ExitScene scene;
    const EntityId root = scene.At(kExitEnd);
    RecordLinkExit(scene.Entities, root, CrossingEnd{ .Entered = DockSide::A, .Directions = DockDirectionAToB });
    EXPECT_EQ(scene.Exits(), nullptr);
}

TEST(RecentLinkExits, PruningDropsWhatDiedWhatLeftReachAndWhatNamesALinkNoLongerActive)
{
    ExitScene scene;
    const EntityId stays = scene.At(kExitEnd + Vec3d{ 0.0f, 0.0f, kStraddlingRootReach - 0.1f });
    const EntityId leaves = scene.At(kExitEnd + Vec3d{ 0.0f, 0.0f, kStraddlingRootReach + 0.1f });
    const EntityId dies = scene.At(kExitEnd);
    for (const EntityId root : { stays, leaves, dies })
        RecordLinkExit(scene.Entities, root, EnteredAt(DockSide::A, DockDirectionAToB));
    scene.Entities.DestroyEntity(dies);

    RecentLinkExits& exits = scene.Entities.GetResource<RecentLinkExits>();
    exits.Prune(scene.Entities, scene.Active);
    ASSERT_EQ(exits.Entries().size(), 1u);
    EXPECT_EQ(exits.Entries()[0].Root, stays);

    exits.Prune(scene.Entities, {});
    EXPECT_TRUE(exits.Entries().empty());
}

TEST(RecentLinkExits, PastTheLimitARootIsRefusedAndCountedAndARecordedOneIsStillReplaced)
{
    ExitScene scene;
    RecentLinkExits& exits = scene.Entities.AddResource<RecentLinkExits>();
    std::vector<EntityId> roots;
    for (std::size_t index = 0; index < kMaxRecentLinkExits; ++index)
    {
        roots.push_back(scene.At(kExitEnd));
        EXPECT_TRUE(exits.Record(roots.back(), kLink, DockSide::B));
    }
    EXPECT_FALSE(exits.Record(scene.At(kExitEnd), kLink, DockSide::B));
    EXPECT_EQ(exits.Refused(), 1u);
    EXPECT_EQ(exits.Entries().size(), kMaxRecentLinkExits);
    EXPECT_TRUE(exits.Record(roots.front(), kLink, DockSide::A));
    EXPECT_TRUE(exits.CameOutOf(roots.front(), kLink, DockSide::A));
    EXPECT_FALSE(exits.CameOutOf(roots.front(), kLink, DockSide::B));
}

TEST(RecentLinkExits, AnEndIsOpenToWhateverItLetsInAndToWhoeverCameOutOfIt)
{
    ExitScene scene;
    ResolvedLink& link = scene.Active.front();
    const EntityId cameOut = scene.At(kExitEnd);
    const EntityId another = scene.At(kExitEnd);
    RecordLinkExit(scene.Entities, cameOut, EnteredAt(DockSide::A, DockDirectionAToB));
    const auto open = [&](DockSide end, EntityId root, LinkEntry entry) {
        return IsOpenTo(link, end, root, entry, scene.Exits());
    };
    link.ParticipationA = link.ParticipationB = ZoneParticipation{ .Visible = true, .Physics = true };
    for (const LinkEntry entry : { LinkEntry::Travel, LinkEntry::Shown })
    {
        EXPECT_TRUE(open(DockSide::A, another, entry)) << "the way in";
        EXPECT_FALSE(open(DockSide::B, another, entry)) << "the way out lets nobody in";
        EXPECT_TRUE(open(DockSide::B, cameOut, entry)) << "but whoever came out of it";
    }
    EXPECT_TRUE(open(DockSide::B, another, LinkEntry::Sight));

    link.ParticipationA = ZoneParticipation{ .Visible = true };
    EXPECT_FALSE(open(DockSide::B, cameOut, LinkEntry::Travel)) << "nothing meets a shot in a zone without physics";
    link.ParticipationA = ZoneParticipation{ .Physics = true };
    EXPECT_TRUE(open(DockSide::B, cameOut, LinkEntry::Shown)) << "their trailing half is still cut at the plane";
    EXPECT_FALSE(IsOpenTo(link, DockSide::B, cameOut, LinkEntry::Travel, nullptr));
}
