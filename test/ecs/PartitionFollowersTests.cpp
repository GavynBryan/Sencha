#include <ecs/PartitionFollowers.h>

#include <gtest/gtest.h>

#include <utility>
#include <vector>

namespace
{
struct Links
{
    std::vector<std::pair<EntityId, EntityId>> Pairs;
    std::size_t Batches = 0;

    static void Follow(void* context, World& world, std::span<const EntityPartitionMove> moves)
    {
        Links& links = *static_cast<Links*>(context);
        ++links.Batches;
        for (const EntityPartitionMove& move : moves)
            for (const auto& [leader, dependent] : links.Pairs)
                if (leader == move.Entity && world.IsAlive(dependent))
                    (void)world.MoveEntityToPartition(dependent, move.Current);
    }
};

constexpr StoragePartitionId kZone{ 3 };
constexpr StoragePartitionId kElsewhere{ 4 };
} // namespace

TEST(PartitionFollowers, DispatchingDrainsTheJournalWithNoFollowers)
{
    World world;
    for (int i = 0; i < 3; ++i)
        (void)world.MoveEntityToPartition(world.CreateEntity(kZone), kElsewhere);
    EXPECT_EQ(DispatchPartitionMoves(world), 3u);
    EXPECT_TRUE(world.PendingPartitionMoves().empty());
    EXPECT_EQ(DispatchPartitionMoves(world), 0u);
}

TEST(PartitionFollowers, AChainFollowsItsHeadOneLevelPerRound)
{
    World world;
    const EntityId head = world.CreateEntity(kZone);
    const EntityId middle = world.CreateEntity(kZone);
    const EntityId tail = world.CreateEntity(kZone);
    Links links{ .Pairs = { { head, middle }, { middle, tail } } };
    const PartitionFollowerId id = world.AddResource<PartitionFollowers>().Register(&links, &Links::Follow);
    ASSERT_TRUE(id.IsValid());

    ASSERT_TRUE(world.MoveEntityToPartition(head, kElsewhere));
    EXPECT_EQ(DispatchPartitionMoves(world), 3u);
    EXPECT_EQ(world.GetEntityPartition(middle), kElsewhere);
    EXPECT_EQ(world.GetEntityPartition(tail), kElsewhere);
    EXPECT_EQ(links.Batches, 3u);
    EXPECT_TRUE(world.PendingPartitionMoves().empty());
}

TEST(PartitionFollowers, AnUnregisteredFollowerSeesNothing)
{
    World world;
    const EntityId head = world.CreateEntity(kZone);
    const EntityId dependent = world.CreateEntity(kZone);
    Links links{ .Pairs = { { head, dependent } } };
    PartitionFollowers& followers = world.AddResource<PartitionFollowers>();
    followers.Unregister(followers.Register(&links, &Links::Follow));
    EXPECT_EQ(followers.Count(), 0u);

    ASSERT_TRUE(world.MoveEntityToPartition(head, kElsewhere));
    (void)DispatchPartitionMoves(world);
    EXPECT_EQ(links.Batches, 0u);
    EXPECT_EQ(world.GetEntityPartition(dependent), kZone);
}

TEST(PartitionFollowers, ExactMaxRoundChainSucceedsWithoutAsserting)
{
    World world;
    constexpr int kNodes = 64;
    std::vector<EntityId> chain;
    chain.reserve(kNodes);
    for (int i = 0; i < kNodes; ++i)
        chain.push_back(world.CreateEntity(kZone));

    Links links;
    for (int i = 0; i + 1 < kNodes; ++i)
        links.Pairs.emplace_back(chain[i], chain[i + 1]);
    (void)world.AddResource<PartitionFollowers>().Register(&links, &Links::Follow);

    ASSERT_TRUE(world.MoveEntityToPartition(chain.front(), kElsewhere));
    EXPECT_EQ(DispatchPartitionMoves(world), static_cast<std::size_t>(kNodes));
    EXPECT_EQ(world.GetEntityPartition(chain.back()), kElsewhere);
    EXPECT_TRUE(world.PendingPartitionMoves().empty());
}

TEST(PartitionFollowers, UnregisteringInsideFollowDoesNotInvalidateIteration)
{
    struct SelfRemoving
    {
        PartitionFollowers* Host = nullptr;
        PartitionFollowerId SelfId;
        int Calls = 0;

        static void Run(void* ctx, World&, std::span<const EntityPartitionMove>)
        {
            auto& self = *static_cast<SelfRemoving*>(ctx);
            ++self.Calls;
            self.Host->Unregister(self.SelfId);
        }
    };

    World world;
    PartitionFollowers& followers = world.AddResource<PartitionFollowers>();
    SelfRemoving first{};
    first.Host = &followers;
    int secondCalls = 0;
    first.SelfId = followers.Register(&first, &SelfRemoving::Run);
    (void)followers.Register(&secondCalls, [](void* ctx, World&, std::span<const EntityPartitionMove>) {
        ++(*static_cast<int*>(ctx));
    });

    const EntityId e = world.CreateEntity(kZone);
    ASSERT_TRUE(world.MoveEntityToPartition(e, kElsewhere));
    (void)DispatchPartitionMoves(world);
    EXPECT_EQ(first.Calls, 1);
    EXPECT_EQ(secondCalls, 1);
    EXPECT_EQ(followers.Count(), 1u);
}

#ifndef NDEBUG
TEST(PartitionFollowersDeath, OscillatingFollowersAssertAfterMaxRounds)
{
    EXPECT_DEATH(
        {
            World world;
            const EntityId entity = world.CreateEntity(kZone);
            (void)world.AddResource<PartitionFollowers>().Register(
                nullptr,
                [](void*, World& w, std::span<const EntityPartitionMove> moves) {
                    for (const EntityPartitionMove& move : moves)
                        (void)w.MoveEntityToPartition(move.Entity, move.Previous);
                });
            (void)world.MoveEntityToPartition(entity, kElsewhere);
            (void)DispatchPartitionMoves(world);
        },
        "64 rounds");
}
#endif
