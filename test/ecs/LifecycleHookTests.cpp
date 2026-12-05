#include <ecs/CommandBuffer.h>
#include <ecs/Ecs.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

static int              g_FirstAdds     = 0;
static EntityId         g_FirstAddEntity{};
static int              g_FirstRemoves  = 0;
static int              g_SecondRemoves = 0;
static std::vector<int> g_RemoveOrder;

struct HookFirst  { int Tag = 0; };
struct HookSecond { int Tag = 0; };
struct PlainData  { float Value = 0.f; };

template <>
struct ComponentTraits<HookFirst>
{
    static void OnAdd(HookFirst&, World&, EntityId e)
    {
        ++g_FirstAdds;
        g_FirstAddEntity = e;
    }
    static void OnRemove(const HookFirst& c, World&, EntityId)
    {
        ++g_FirstRemoves;
        g_RemoveOrder.push_back(c.Tag);
    }
};

template <>
struct ComponentTraits<HookSecond>
{
    static void OnRemove(const HookSecond& c, World&, EntityId)
    {
        ++g_SecondRemoves;
        g_RemoveOrder.push_back(c.Tag);
    }
};

struct RefCountService
{
    std::array<int, 8> Counts{};
    std::array<int, 8> MinSeenAfterAdd{};
    int MissedResource = 0;
    int Releases = 0;
    std::array<int, 8>* ExternalCounts = nullptr;

    ~RefCountService()
    {
        if (ExternalCounts != nullptr)
            *ExternalCounts = Counts;
    }
};

static int g_MissedResource = 0;
static int g_RefReleases = 0;

struct RefHandle { int Slot = 0; };

template <>
struct ComponentTraits<RefHandle>
{
    static void OnAdd(RefHandle& c, World& w, EntityId)
    {
        if (auto* svc = w.TryGetResource<RefCountService>())
        {
            const int next = ++svc->Counts[c.Slot];
            if (svc->MinSeenAfterAdd[c.Slot] == 0 || next < svc->MinSeenAfterAdd[c.Slot])
                svc->MinSeenAfterAdd[c.Slot] = next;
        }
        else
        {
            ++g_MissedResource;
        }
    }
    static void OnRemove(const RefHandle& c, World& w, EntityId)
    {
        if (auto* svc = w.TryGetResource<RefCountService>())
        {
            const int next = --svc->Counts[c.Slot];
            if (next < svc->MinSeenAfterAdd[c.Slot])
                svc->MinSeenAfterAdd[c.Slot] = next;
            ++svc->Releases;
            ++g_RefReleases;
        }
        else
        {
            ++g_MissedResource;
        }
    }
};

static std::uintptr_t g_AlignedRemoveAddr = 0;
static int g_AlignedRemoveVal = 0;
static int g_LargeRemoveVal = 0;

struct alignas(64) AlignedHooked
{
    int Value = 0;
};

struct LargeHooked
{
    int Marker = 0;
    std::byte Pad[700] = {};
};

template <>
struct ComponentTraits<AlignedHooked>
{
    static void OnAdd(AlignedHooked&, World&, EntityId) {}
    static void OnRemove(const AlignedHooked& c, World&, EntityId)
    {
        g_AlignedRemoveAddr = reinterpret_cast<std::uintptr_t>(&c);
        g_AlignedRemoveVal = c.Value;
    }
};

template <>
struct ComponentTraits<LargeHooked>
{
    static void OnAdd(LargeHooked&, World&, EntityId) {}
    static void OnRemove(const LargeHooked& c, World&, EntityId)
    {
        g_LargeRemoveVal = c.Marker;
    }
};

SENCHA_DECLARE_COMPONENT_TYPE(HookFirst,     "test.lifecycle.hook_first");
SENCHA_DECLARE_COMPONENT_TYPE(HookSecond,    "test.lifecycle.hook_second");
SENCHA_DECLARE_COMPONENT_TYPE(PlainData,     "test.lifecycle.plain");
SENCHA_DECLARE_COMPONENT_TYPE(RefHandle,     "test.lifecycle.ref_handle");
SENCHA_DECLARE_COMPONENT_TYPE(AlignedHooked, "test.lifecycle.aligned_hooked");
SENCHA_DECLARE_COMPONENT_TYPE(LargeHooked,   "test.lifecycle.large_hooked");

class LifecycleHookTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        g_FirstAdds         = 0;
        g_FirstAddEntity    = EntityId{};
        g_FirstRemoves      = 0;
        g_SecondRemoves     = 0;
        g_MissedResource    = 0;
        g_RefReleases       = 0;
        g_AlignedRemoveAddr = 0;
        g_AlignedRemoveVal  = 0;
        g_LargeRemoveVal    = 0;
        g_RemoveOrder.clear();

        world.RegisterComponent<HookFirst>();
        world.RegisterComponent<HookSecond>();
        world.RegisterComponent<PlainData>();
        world.RegisterComponent<RefHandle>();
        world.RegisterComponent<AlignedHooked>();
        world.RegisterComponent<LargeHooked>();
    }

    World world;
};

TEST_F(LifecycleHookTest, MovingARowBetweenArchetypesOrPartitionsFiresNoRemove)
{
    const EntityId e = world.CreateEntity();
    world.AddComponent<HookFirst>(e, { 7 });
    world.AddComponent<PlainData>(e);
    world.RemoveComponent<PlainData>(e);
    ASSERT_TRUE(world.MoveEntityToPartition(e, StoragePartitionId{ 3 }));
    EXPECT_EQ(g_FirstRemoves, 0);
    EXPECT_EQ(world.TryGet<HookFirst>(e)->Tag, 7);
}

TEST_F(LifecycleHookTest, DestroyEntityFiresOnRemove)
{
    const EntityId e = world.CreateEntity();
    world.AddComponent<HookFirst>(e, { 7 });
    world.DestroyEntity(e);
    EXPECT_EQ(g_FirstRemoves, 1);
}

TEST_F(LifecycleHookTest, DestroyEntityFiresHookedColumnsInRegistrationOrder)
{
    const EntityId e = world.CreateEntity();
    world.AddComponent<HookSecond>(e, { 2 });
    world.AddComponent<HookFirst>(e, { 1 });

    world.DestroyEntity(e);

    ASSERT_EQ(g_RemoveOrder.size(), 2u);
    EXPECT_EQ(g_RemoveOrder[0], 1);
    EXPECT_EQ(g_RemoveOrder[1], 2);
}

TEST_F(LifecycleHookTest, DestroyEntityMidChunkFiresTheDestroyedRowsValue)
{
    const EntityId a = world.CreateEntity();
    const EntityId b = world.CreateEntity();
    const EntityId c = world.CreateEntity();
    world.AddComponent<HookFirst>(a, { 10 });
    world.AddComponent<HookFirst>(b, { 20 });
    world.AddComponent<HookFirst>(c, { 30 });
    g_RemoveOrder.clear();
    g_FirstRemoves = 0;

    world.DestroyEntity(b);

    ASSERT_EQ(g_FirstRemoves, 1);
    EXPECT_EQ(g_RemoveOrder[0], 20);
    EXPECT_TRUE(world.IsAlive(a));
    EXPECT_TRUE(world.IsAlive(c));
}

TEST_F(LifecycleHookTest, DestroyEntityWithoutHookedComponentsFiresNothing)
{
    const EntityId e = world.CreateEntity();
    world.AddComponent<PlainData>(e, { 1.f });
    world.DestroyEntity(e);
    EXPECT_EQ(g_FirstRemoves, 0);
    EXPECT_EQ(g_SecondRemoves, 0);
}

TEST_F(LifecycleHookTest, RemoveComponentThenDestroyFiresOnce)
{
    const EntityId e = world.CreateEntity();
    world.AddComponent<HookFirst>(e, { 5 });
    world.RemoveComponent<HookFirst>(e);
    EXPECT_EQ(g_FirstRemoves, 1);
    world.DestroyEntity(e);
    EXPECT_EQ(g_FirstRemoves, 1);
}

TEST_F(LifecycleHookTest, CommandBufferDestroyFiresOnRemoveAtFlush)
{
    const EntityId e = world.CreateEntity();
    world.AddComponent<HookFirst>(e, { 3 });

    CommandBuffer cmds(world);
    cmds.DestroyEntity(e);
    EXPECT_EQ(g_FirstRemoves, 0);

    cmds.Flush();
    EXPECT_EQ(g_FirstRemoves, 1);
    EXPECT_FALSE(world.IsAlive(e));
}

TEST_F(LifecycleHookTest, CommandBufferAddToAPendingEntityFiresOnAddWithALiveEntity)
{
    CommandBuffer cmds(world);
    const PendingEntity spawned = cmds.CreateEntity();
    cmds.AddComponent<HookFirst>(spawned, { 9 });
    EXPECT_EQ(g_FirstAdds, 0);

    cmds.Flush();

    EXPECT_EQ(g_FirstAdds, 1);
    EXPECT_TRUE(world.IsAlive(g_FirstAddEntity));

    const std::vector<EntityId> alive = world.GetAliveEntities();
    ASSERT_EQ(alive.size(), 1u);
    EXPECT_EQ(g_FirstAddEntity, alive[0]);
    EXPECT_EQ(std::as_const(world).TryGet<HookFirst>(g_FirstAddEntity)->Tag, 9);
}

TEST_F(LifecycleHookTest, CommandBufferOverwriteOfHookedComponentRunsAddAndRemoveHooks)
{
    auto& svc = world.AddResource<RefCountService>();
    const EntityId entity = world.CreateEntity();
    world.AddComponent<RefHandle>(entity, { 2 });
    ASSERT_EQ(svc.Counts[2], 1);

    CommandBuffer cmds(world);
    cmds.AddComponent<RefHandle>(entity, { 5 });
    cmds.Flush();

    EXPECT_EQ(svc.Counts[2], 0) << "overwritten handle must be released";
    EXPECT_EQ(svc.Counts[5], 1) << "new handle must be retained";
    EXPECT_EQ(std::as_const(world).TryGet<RefHandle>(entity)->Slot, 5);
}

TEST_F(LifecycleHookTest, CommandBufferRepeatedAddOfHookedComponentBalancesRefs)
{
    auto& svc = world.AddResource<RefCountService>();
    const EntityId entity = world.CreateEntity();

    CommandBuffer cmds(world);
    cmds.AddComponent<RefHandle>(entity, { 1 });
    cmds.AddComponent<RefHandle>(entity, { 3 });
    cmds.Flush();

    EXPECT_EQ(svc.Counts[1], 0);
    EXPECT_EQ(svc.Counts[3], 1);
    EXPECT_EQ(std::as_const(world).TryGet<RefHandle>(entity)->Slot, 3);
}

TEST_F(LifecycleHookTest, CommandBufferBatchOfRemoveOnlyHookedComponentFiresOnRemoveOnOverwrite)
{
    const EntityId held = world.CreateEntity();
    const EntityId fresh = world.CreateEntity();
    world.AddComponent<HookSecond>(held, { 11 });

    CommandBuffer cmds(world);
    cmds.AddComponent<HookSecond>(held, { 22 });
    cmds.AddComponent<HookSecond>(fresh, { 33 });
    cmds.Flush();

    ASSERT_EQ(g_SecondRemoves, 1);
    EXPECT_EQ(g_RemoveOrder[0], 11);
    EXPECT_EQ(std::as_const(world).TryGet<HookSecond>(held)->Tag, 22);
    EXPECT_EQ(std::as_const(world).TryGet<HookSecond>(fresh)->Tag, 33);
}

TEST_F(LifecycleHookTest, ReplaceComponentRunsNewAddBeforeOldRemove)
{
    auto& svc = world.AddResource<RefCountService>();
    const EntityId entity = world.CreateEntity();
    world.AddComponent<RefHandle>(entity, { 2 });
    world.AddComponent<PlainData>(entity, { 1.0f });
    const uint64_t structural = world.StructuralVersion();

    // Same-slot replacement must retain before releasing so the count never hits 0.
    svc.MinSeenAfterAdd[2] = svc.Counts[2];
    EXPECT_TRUE(world.ReplaceComponent<RefHandle>(entity, { 2 }));
    EXPECT_EQ(svc.Counts[2], 1);
    EXPECT_GE(svc.MinSeenAfterAdd[2], 1);

    EXPECT_TRUE(world.ReplaceComponent<RefHandle>(entity, { 5 }));
    EXPECT_EQ(svc.Counts[2], 0);
    EXPECT_EQ(svc.Counts[5], 1);
    EXPECT_EQ(world.TryGet<RefHandle>(entity)->Slot, 5);
    EXPECT_EQ(world.StructuralVersion(), structural);

    const EntityId bare = world.CreateEntity();
    EXPECT_FALSE(world.ReplaceComponent<RefHandle>(bare, { 1 }));
    EXPECT_EQ(svc.Counts[1], 0);
}

TEST_F(LifecycleHookTest, ReplaceComponentRawHonorsHooksOverAlignmentAndLargePayload)
{
    auto& svc = world.AddResource<RefCountService>();
    const EntityId e = world.CreateEntity();
    world.AddComponent<RefHandle>(e, { 4 });
    world.AddComponent<AlignedHooked>(e, { 77 });
    world.AddComponent<LargeHooked>(e, LargeHooked{ .Marker = 99 });

    const RefHandle nextRef{ 6 };
    EXPECT_TRUE(world.ReplaceComponentRaw(e, world.GetComponentId<RefHandle>(), &nextRef));
    EXPECT_EQ(svc.Counts[4], 0);
    EXPECT_EQ(svc.Counts[6], 1);

    const AlignedHooked nextAligned{ 88 };
    EXPECT_TRUE(world.ReplaceComponentRaw(e, world.GetComponentId<AlignedHooked>(), &nextAligned));
    EXPECT_EQ(g_AlignedRemoveVal, 77);
    EXPECT_EQ(g_AlignedRemoveAddr % alignof(AlignedHooked), 0u);
    EXPECT_EQ(std::as_const(world).TryGet<AlignedHooked>(e)->Value, 88);

    const LargeHooked nextLarge{ .Marker = 123 };
    EXPECT_TRUE(world.ReplaceComponentRaw(e, world.GetComponentId<LargeHooked>(), &nextLarge));
    EXPECT_EQ(g_LargeRemoveVal, 99);
    EXPECT_EQ(std::as_const(world).TryGet<LargeHooked>(e)->Marker, 123);

    EXPECT_FALSE(world.ReplaceComponentRaw(e, InvalidComponentId, &nextRef));
}

TEST(LifecycleHookTeardown, WorldDestructionDrainsHooksBeforeResourcesAndZeroesEverySlot)
{
    std::array<int, 8> finalCounts{};
    finalCounts.fill(-1);
    g_MissedResource = 0;
    g_RefReleases = 0;

    {
        World w;
        w.RegisterComponent<RefHandle>();
        auto& svc = w.AddResource<RefCountService>();
        svc.ExternalCounts = &finalCounts;

        const EntityId a = w.CreateEntity();
        const EntityId b = w.CreateEntity();
        const EntityId c = w.CreateEntity();
        w.AddComponent<RefHandle>(a, { 0 });
        w.AddComponent<RefHandle>(b, { 1 });
        w.AddComponent<RefHandle>(c, { 0 });
        EXPECT_EQ(svc.Counts[0], 2);
        EXPECT_EQ(svc.Counts[1], 1);
    }

    EXPECT_EQ(g_RefReleases, 3);
    EXPECT_EQ(g_MissedResource, 0);
    EXPECT_EQ(finalCounts[0], 0);
    EXPECT_EQ(finalCounts[1], 0);
}

TEST(LifecycleHookTeardown, WorldDestructionFiresOneRemovePerLiveComponent)
{
    g_FirstRemoves  = 0;
    g_SecondRemoves = 0;
    {
        World w;
        w.RegisterComponent<HookFirst>();
        w.RegisterComponent<HookSecond>();

        const EntityId a = w.CreateEntity();
        w.AddComponent<HookFirst>(a, { 1 });
        const EntityId b = w.CreateEntity();
        w.AddComponent<HookFirst>(b, { 2 });
        w.AddComponent<HookSecond>(b, { 3 });

        const EntityId dead = w.CreateEntity();
        w.AddComponent<HookFirst>(dead, { 4 });
        w.DestroyEntity(dead);
        g_FirstRemoves = 0;
        g_SecondRemoves = 0;
    }

    EXPECT_EQ(g_FirstRemoves, 2);
    EXPECT_EQ(g_SecondRemoves, 1);
}

TEST(LifecycleHookTeardown, MoveAssignmentDrainsTargetHooks)
{
    g_FirstRemoves = 0;

    World target;
    target.RegisterComponent<HookFirst>();
    const EntityId e = target.CreateEntity();
    target.AddComponent<HookFirst>(e, { 9 });

    World source;
    target = std::move(source);

    EXPECT_EQ(g_FirstRemoves, 1);
}
