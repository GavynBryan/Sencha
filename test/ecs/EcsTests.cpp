#include <ecs/Ecs.h>

#include <gtest/gtest.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <unordered_set>
#include <utility>
#include <vector>

struct Pos  { float X = 0, Y = 0, Z = 0; };
struct Vel  { float X = 0, Y = 0, Z = 0; };
struct HP   { float Value = 100.f; };
struct Mass { float Value = 1.f; };

struct TagFrozen {};
struct TagPlayer {};

static int g_OnAddCount    = 0;
static int g_OnRemoveCount = 0;

struct Tracked      { int Id = 0; };
struct HookAddsMass { int Id = 0; };
struct ThrowOnAdd   { int Id = 0; };

template <>
struct ComponentTraits<Tracked>
{
    static void OnAdd(Tracked&, World&, EntityId)         { ++g_OnAddCount; }
    static void OnRemove(const Tracked&, World&, EntityId) { ++g_OnRemoveCount; }
};

template <>
struct ComponentTraits<HookAddsMass>
{
    static void OnAdd(HookAddsMass&, World& w, EntityId e) { w.AddComponent<Mass>(e, { 10.f }); }
};

template <>
struct ComponentTraits<ThrowOnAdd>
{
    static void OnAdd(ThrowOnAdd&, World&, EntityId) { throw std::runtime_error("on_add_throw"); }
};

SENCHA_DECLARE_COMPONENT_TYPE(Pos,          "test.pos");
SENCHA_DECLARE_COMPONENT_TYPE(Vel,          "test.vel");
SENCHA_DECLARE_COMPONENT_TYPE(HP,           "test.hp");
SENCHA_DECLARE_COMPONENT_TYPE(Mass,         "test.mass");
SENCHA_DECLARE_COMPONENT_TYPE(TagFrozen,    "test.tag_frozen");
SENCHA_DECLARE_COMPONENT_TYPE(TagPlayer,    "test.tag_player");
SENCHA_DECLARE_COMPONENT_TYPE(Tracked,      "test.tracked");
SENCHA_DECLARE_COMPONENT_TYPE(HookAddsMass, "test.hook_adds_mass");
SENCHA_DECLARE_COMPONENT_TYPE(ThrowOnAdd,   "test.throw_on_add");
SENCHA_DECLARE_COMPONENT_TYPE(float,        "test.float");
SENCHA_DECLARE_COMPONENT_TYPE(double,       "test.double");

// Compile-time Query const-correctness guarantees.
static_assert(std::constructible_from<Query<Read<Pos>>, const World&>);
static_assert(std::constructible_from<Query<Read<Pos>>, World&>);
static_assert(!std::constructible_from<Query<Write<Pos>>, const World&>);
static_assert(std::constructible_from<Query<Write<Pos>>, World&>);
static_assert(!std::constructible_from<Query<Read<Pos>, Write<Vel>>, const World&>);

class EcsTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        g_OnAddCount    = 0;
        g_OnRemoveCount = 0;

        world.RegisterComponent<Pos>();
        world.RegisterComponent<Vel>();
        world.RegisterComponent<HP>();
        world.RegisterComponent<Mass>();
        world.RegisterComponent<TagFrozen>();
        world.RegisterComponent<TagPlayer>();
        world.RegisterComponent<Tracked>();
        world.RegisterComponent<HookAddsMass>();
        world.RegisterComponent<ThrowOnAdd>();
    }

    World world;
};

TEST_F(EcsTest, RegisteredComponentsHaveStableIds)
{
    const ComponentId posId = world.GetComponentId<Pos>();
    EXPECT_NE(posId, InvalidComponentId);
    EXPECT_EQ(world.GetComponentId<Pos>(), posId);
}

TEST_F(EcsTest, DoubleRegistrationReturnsSameId)
{
    World w2;
    const ComponentId a = w2.RegisterComponent<Pos>();
    const ComponentId b = w2.RegisterComponent<Pos>();
    EXPECT_EQ(a, b);
}

TEST_F(EcsTest, RegistrationAfterEntityCreationAssertsInDebug)
{
    world.CreateEntity();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(world.RegisterComponent<float>(),
                 "Component registration after entity creation");
#endif
}

TEST_F(EcsTest, TagComponentIsRegisteredCorrectly)
{
    EXPECT_TRUE(world.IsRegistered<TagFrozen>());
    const ComponentMeta* meta = world.GetMeta(world.GetComponentId<TagFrozen>());
    ASSERT_NE(meta, nullptr);
    EXPECT_TRUE(meta->IsTag);
    EXPECT_EQ(meta->Size, 0u);
}

TEST_F(EcsTest, CreateDestroyAndRecycleGeneration)
{
    EXPECT_EQ(world.EntityCount(), 0u);
    const EntityId first = world.CreateEntity();
    EXPECT_TRUE(first.IsValid());
    EXPECT_TRUE(world.IsAlive(first));
    EXPECT_EQ(world.EntityCount(), 1u);

    const EntityIndex idx = first.Index;
    world.DestroyEntity(first);
    EXPECT_FALSE(world.IsAlive(first));
    EXPECT_EQ(world.EntityCount(), 0u);

    const EntityId second = world.CreateEntity();
    EXPECT_EQ(second.Index, idx);
    EXPECT_NE(second.Generation, first.Generation);
    EXPECT_FALSE(world.IsAlive(first));
    EXPECT_TRUE(world.IsAlive(second));
    EXPECT_EQ(world.EntityCount(), 1u);
}

TEST_F(EcsTest, DestroyDuringActiveQueryAssertsInDebug)
{
    [[maybe_unused]] EntityId e = world.CreateEntity();
    world.PushQueryScope();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(world.DestroyEntity(e), "DestroyEntity called while a query/lifecycle hook is active");
#endif
    world.PopQueryScope();
}

TEST_F(EcsTest, AddRemoveAndPreserveMultipleComponents)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 1.f, 2.f, 3.f });
    world.AddComponent<Vel>(e, { 4.f, 5.f, 6.f });
    world.AddComponent<HP>(e, { 50.f });

    EXPECT_TRUE(world.HasComponent<Pos>(e));
    EXPECT_TRUE(world.HasComponent<Vel>(e));
    EXPECT_TRUE(world.HasComponent<HP>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e)->Y, 2.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(e)->Z, 6.f);
    EXPECT_EQ(std::as_const(world).TryGet<HP>(e)->Value, 50.f);

    world.RemoveComponent<Pos>(e);
    EXPECT_FALSE(world.HasComponent<Pos>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e), nullptr);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(e)->X, 4.f);
}

TEST_F(EcsTest, TryGetAndHasComponentHandleDeadUnregisteredAndInvalidIdsSafely)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});

    EXPECT_EQ(world.TryGet<float>(e), nullptr);
    EXPECT_EQ(std::as_const(world).TryGet<float>(e), nullptr);
    EXPECT_FALSE(world.HasComponent(e, InvalidComponentId));
    EXPECT_EQ(world.GetComponentRaw(e, InvalidComponentId), nullptr);
    EXPECT_EQ(std::as_const(world).GetComponentRaw(e, InvalidComponentId), nullptr);

    world.DestroyEntity(e);
    EXPECT_EQ(world.TryGet<Pos>(e), nullptr);
    EXPECT_EQ(world.ArchetypeOf(e), UINT32_MAX);
}

TEST_F(EcsTest, AddComponentDuringActiveQueryAssertsInDebug)
{
    [[maybe_unused]] EntityId e = world.CreateEntity();
    world.PushQueryScope();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(world.AddComponent<Pos>(e), "AddComponent called while a query/lifecycle hook is active");
#endif
    world.PopQueryScope();
}

TEST_F(EcsTest, TagComponentHasNoColumnAndDoesNotReduceRowsPerChunk)
{
    const EntityId plain = world.CreateEntity();
    world.AddComponent<Pos>(plain, { 1.f, 0.f, 0.f });

    const EntityId tagged = world.CreateEntity();
    world.AddComponent<Pos>(tagged, { 2.f, 0.f, 0.f });
    world.AddComponent<TagFrozen>(tagged);

    const EntityId tagOnly = world.CreateEntity();
    world.AddComponent<TagFrozen>(tagOnly);

    const uint32_t plainArchId   = world.ArchetypeOf(plain);
    const uint32_t taggedArchId  = world.ArchetypeOf(tagged);
    const uint32_t tagOnlyArchId = world.ArchetypeOf(tagOnly);
    ASSERT_NE(plainArchId, taggedArchId);

    const auto& archetypes = world.GetArchetypes();
    EXPECT_EQ(archetypes[plainArchId]->RowsPerChunk, archetypes[taggedArchId]->RowsPerChunk);
    EXPECT_TRUE(archetypes[tagOnlyArchId]->Columns.empty());
    EXPECT_EQ(archetypes[tagOnlyArchId]->RowsPerChunk,
              static_cast<uint32_t>(ChunkSizeBytes / sizeof(EntityIndex)));

    // 100 tag-only entities fit in a single chunk (capacity 4096).
    for (int i = 0; i < 99; ++i)
    {
        const EntityId e = world.CreateEntity();
        world.AddComponent<TagFrozen>(e);
    }
    EXPECT_EQ(archetypes[tagOnlyArchId]->Chunks.size(), 1u);

    world.RemoveComponent<TagFrozen>(tagged);
    EXPECT_FALSE(world.HasComponent<TagFrozen>(tagged));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(tagged)->X, 2.f);
}

TEST_F(EcsTest, EntitiesWithSameSignatureShareArchetypeAndCountComponentsMatches)
{
    EntityId e1 = world.CreateEntity();
    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e1, {});
    world.AddComponent<Vel>(e1, {});
    world.AddComponent<Pos>(e2, {});
    world.AddComponent<Vel>(e2, {});

    EXPECT_EQ(world.ArchetypeOf(e1), world.ArchetypeOf(e2));
    EXPECT_EQ(world.CountComponents<Pos>(), 2u);
    EXPECT_EQ(world.CountComponents<Vel>(), 2u);
    EXPECT_EQ(world.CountComponents<Mass>(), 0u);
    EXPECT_EQ(world.CountComponents<float>(), 0u);
}

TEST_F(EcsTest, AnEmptyEntityTakesItsRowAtItsSignature)
{
    const EntityId first  = world.CreateEntity();
    const EntityId second = world.CreateEntity();
    const EntityId third  = world.CreateEntity();
    ArchetypeSignature posVel;
    posVel.set(world.GetComponentId<Pos>());
    posVel.set(world.GetComponentId<Vel>());

    world.AssignEmptyEntitySignature(first, posVel);
    ASSERT_TRUE(world.InitializeComponent<Pos>(first, { 1.f, 2.f, 3.f }));
    ASSERT_TRUE(world.InitializeComponent<Vel>(first, { 4.f, 5.f, 6.f }));
    world.AssignEmptyEntitySignature(third, ArchetypeSignature{});

    EXPECT_EQ(std::as_const(world).TryGet<Pos>(first)->Y, 2.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(first)->Z, 6.f);
    EXPECT_FALSE(world.HasComponent<Pos>(second));
    world.AddComponent<Pos>(third, { 9.f, 0.f, 0.f });
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(third)->X, 9.f);
    world.DestroyEntity(second);
    EXPECT_TRUE(world.IsAlive(first) && world.IsAlive(third));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(first)->X, 1.f);
}

TEST_F(EcsTest, SwapAndPopAcrossMultipleChunksPreservesEverySurvivor)
{
    constexpr int kCount = 1500;
    std::vector<EntityId> entities;
    entities.reserve(kCount);
    for (int i = 0; i < kCount; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, { static_cast<float>(i), 0.f, 0.f });
        entities.push_back(e);
    }

    const Archetype& posArch = *world.GetArchetypes()[world.ArchetypeOf(entities[0])];
    ASSERT_GE(posArch.Chunks.size(), 2u);

    // Destroy middle rows from both chunks and verify every surviving entity.
    for (int i = 0; i < kCount; i += 7)
        world.DestroyEntity(entities[i]);

    for (int i = 0; i < kCount; ++i)
    {
        if (i % 7 == 0)
        {
            EXPECT_FALSE(world.IsAlive(entities[i]));
            EXPECT_EQ(std::as_const(world).TryGet<Pos>(entities[i]), nullptr);
        }
        else
        {
            ASSERT_TRUE(world.IsAlive(entities[i]));
            EXPECT_FLOAT_EQ(std::as_const(world).TryGet<Pos>(entities[i])->X, static_cast<float>(i));
        }
    }

    int visited = 0;
    Query<Read<Pos>> q(world);
    q.ForEachChunk([&](auto& view) {
        const auto pos = view.template Read<Pos>();
        for (uint32_t r = 0; r < view.Count(); ++r)
        {
            const EntityId resolved = view.Entity(r);
            EXPECT_TRUE(world.IsAlive(resolved));
            EXPECT_FLOAT_EQ(std::as_const(world).TryGet<Pos>(resolved)->X, pos[r].X);
            ++visited;
        }
    });
    EXPECT_EQ(visited, static_cast<int>(world.EntityCount()));
}

TEST_F(EcsTest, QueryAccessorsReadWriteWithWithoutAndCacheUpdate)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<HP>(e1, { 100.f });
    world.AddComponent<TagPlayer>(e1);

    EntityId e2 = world.CreateEntity();
    world.AddComponent<HP>(e2, { 50.f });
    world.AddComponent<TagPlayer>(e2);
    world.AddComponent<TagFrozen>(e2);

    EntityId e3 = world.CreateEntity();
    world.AddComponent<HP>(e3, { 80.f });

    Query<Write<HP>, With<TagPlayer>, Without<TagFrozen>> q(world);
    int matched = 0;
    q.ForEachChunk([&](auto& view) {
        auto hp = view.template Write<HP>();
        for (uint32_t i = 0; i < view.Count(); ++i)
        {
            hp[i].Value -= 10.f;
            ++matched;
        }
    });
    EXPECT_EQ(matched, 1);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<HP>(e1)->Value, 90.f);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<HP>(e2)->Value, 50.f);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<HP>(e3)->Value, 80.f);

    // New matching archetype created after query construction must be picked up.
    EntityId e4 = world.CreateEntity();
    world.AddComponent<HP>(e4, { 40.f });
    world.AddComponent<TagPlayer>(e4);
    world.AddComponent<Mass>(e4, { 2.f });

    matched = 0;
    q.ForEachChunk([&](auto& view) { matched += static_cast<int>(view.Count()); });
    EXPECT_EQ(matched, 2);
}

TEST_F(EcsTest, ChangedMatchesFreshEntitiesOnInitialFrameAndTracksPerChunkViaPublicApi)
{
    std::vector<EntityId> entities;
    entities.reserve(1400);
    for (int i = 0; i < 1400; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, { static_cast<float>(i), 0.f, 0.f });
        entities.push_back(e);
    }

    // Fresh entities written on initial frame (frame 1) must be visible with default referenceFrame=0.
    Query<Read<Pos>, Changed<Pos>> changed(world);
    uint32_t seenInitial = 0;
    changed.ForEachChunk([&](auto& view) { seenInitial += view.Count(); });
    EXPECT_EQ(seenInitial, 1400u);

    const uint32_t initialFrame = world.CurrentFrame();
    world.AdvanceFrame();

    // Const TryGet must NOT bump the chunk's column version.
    ASSERT_NE(std::as_const(world).TryGet<Pos>(entities.back()), nullptr);
    uint32_t seenAfterConstRead = 0;
    changed.ForEachChunk([&](auto& view) { seenAfterConstRead += view.Count(); }, initialFrame);
    EXPECT_EQ(seenAfterConstRead, 0u);

    // Mutable TryGet on entity 0 must dirty ONLY chunk 0, not chunk 1.
    const Archetype& posArch = *world.GetArchetypes()[world.ArchetypeOf(entities[0])];
    ASSERT_GE(posArch.Chunks.size(), 2u);
    const uint32_t firstChunkCount = posArch.Chunks[0]->RowCount;

    world.TryGet<Pos>(entities[0])->X = 999.f;
    uint32_t seenAfterWrite = 0;
    changed.ForEachChunk([&](auto& view) { seenAfterWrite += view.Count(); }, initialFrame);
    EXPECT_EQ(seenAfterWrite, firstChunkCount);
}

TEST_F(EcsTest, MultipleChangedAccessorsRequireAllToHaveChanged)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    world.AddComponent<Vel>(e, {});
    const uint32_t initialFrame = world.CurrentFrame();
    world.AdvanceFrame();

    world.TryGet<Pos>(e)->X = 5.f;

    Query<Changed<Pos>, Changed<Vel>> bothChanged(world);
    int seen = 0;
    bothChanged.ForEachChunk([&](auto& view) { seen += static_cast<int>(view.Count()); }, initialFrame);
    EXPECT_EQ(seen, 0);

    world.TryGet<Vel>(e)->X = 1.f;
    bothChanged.ForEachChunk([&](auto& view) { seen += static_cast<int>(view.Count()); }, initialFrame);
    EXPECT_EQ(seen, 1);
}

TEST_F(EcsTest, WriteAccessBumpsColumnVersionConservatively)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    const uint32_t initialFrame = world.CurrentFrame();
    world.AdvanceFrame();
    const uint32_t writeFrame = world.CurrentFrame();

    Query<Write<Pos>> q(world);
    q.ForEachChunk([](auto&) {});

    const Archetype& arch = *world.GetArchetypes()[world.ArchetypeOf(e)];
    const uint32_t col = arch.Chunks[0]->FindColumn(world.GetComponentId<Pos>());
    ASSERT_NE(col, UINT32_MAX);
    EXPECT_EQ(arch.Chunks[0]->ColumnLastWrittenFrame(col), writeFrame);
    EXPECT_GT(writeFrame, initialFrame);
}

#ifndef NDEBUG
TEST_F(EcsTest, NonZeroReferenceFrameWithoutChangedAccessorAsserts)
{
    Query<Read<Pos>> q(world);
    EXPECT_DEATH(q.ForEachChunk([](auto&) {}, 1), "no Changed<T> accessor");
}
#endif

TEST_F(EcsTest, ForEachComponentConstDoesNotBumpAndMutableDoes)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<Pos>(e1, { 1.f, 0.f, 0.f });
    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e2, { 2.f, 0.f, 0.f });
    world.AddComponent<Vel>(e2, {});

    const uint32_t initialFrame = world.CurrentFrame();
    world.AdvanceFrame();

    float sum = 0.f;
    std::as_const(world).ForEachComponent<Pos>([&](EntityId id, const Pos& p) {
        EXPECT_TRUE(world.IsAlive(id));
        sum += p.X;
    });
    EXPECT_FLOAT_EQ(sum, 3.f);

    Query<Changed<Pos>> changed(world);
    int seen = 0;
    changed.ForEachChunk([&](auto& view) { seen += static_cast<int>(view.Count()); }, initialFrame);
    EXPECT_EQ(seen, 0) << "const ForEachComponent must not bump versions";

    world.ForEachComponent<Pos>([](EntityId, Pos& p) { p.X *= 10.f; });
    changed.ForEachChunk([&](auto& view) { seen += static_cast<int>(view.Count()); }, initialFrame);
    EXPECT_EQ(seen, 2);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<Pos>(e1)->X, 10.f);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<Pos>(e2)->X, 20.f);
}

TEST_F(EcsTest, EmptyChunkCountReflectsEmptiedChunks)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    const size_t beforeEmpty = world.EmptyChunkCount();
    world.DestroyEntity(e);
    EXPECT_GT(world.EmptyChunkCount(), beforeEmpty);
}

TEST_F(EcsTest, CommandBufferBasicOperationsOrderClearAndDeadSkip)
{
    EntityId e = world.CreateEntity();
    EntityId doomed = world.CreateEntity();

    CommandBuffer cmds(world);
    cmds.AddComponent<Pos>(e, { 5.f, 6.f, 7.f });
    cmds.AddComponent<Vel>(e, { 0.f, 1.f, 0.f });
    cmds.RemoveComponent<Pos>(e);
    cmds.AddComponent<Pos>(doomed, { 9.f, 0.f, 0.f });
    cmds.CreateEntity();
    EXPECT_EQ(cmds.Count(), 5u);

    world.DestroyEntity(doomed);
    cmds.Flush();

    EXPECT_TRUE(cmds.IsEmpty());
    EXPECT_FALSE(world.HasComponent<Pos>(e));
    EXPECT_TRUE(world.HasComponent<Vel>(e));
    EXPECT_FALSE(world.IsAlive(doomed));
    EXPECT_EQ(world.EntityCount(), 2u);

    // Clear discards queued work without executing it.
    cmds.DestroyEntity(e);
    cmds.CreateEntity();
    cmds.Clear();
    EXPECT_TRUE(cmds.IsEmpty());
    cmds.Flush();
    EXPECT_TRUE(world.IsAlive(e));
    EXPECT_EQ(world.EntityCount(), 2u);
}

TEST_F(EcsTest, CommandBufferFlushThrowingHookDoesNotReplayPriorCommands)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.CreateEntity();
    cmds.AddComponent<ThrowOnAdd>(e, { 1 });

    EXPECT_THROW(cmds.Flush(), std::runtime_error);
    EXPECT_TRUE(cmds.IsEmpty());
    EXPECT_EQ(world.EntityCount(), 2u);

    // Second flush must be a no-op, not replay CreateEntity or ThrowOnAdd.
    EXPECT_NO_THROW(cmds.Flush());
    EXPECT_EQ(world.EntityCount(), 2u);
}

TEST_F(EcsTest, CommandBuffer_FlushDuringActiveQueryAssertsInDebug)
{
    CommandBuffer cmds(world);
    world.PushQueryScope();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(cmds.Flush(), "CommandBuffer::Flush called while a query is active");
#endif
    world.PopQueryScope();
}

#ifndef NDEBUG
TEST_F(EcsTest, StalePendingEntityAcrossFlushOrClearAsserts)
{
    EXPECT_DEATH(
        {
            CommandBuffer cmds(world);
            const PendingEntity stale = cmds.CreateEntity();
            cmds.Flush();
            (void)cmds.CreateEntity();
            cmds.AddComponent<Pos>(stale, {});
        },
        "earlier recording");

    EXPECT_DEATH(
        {
            CommandBuffer cmds(world);
            const PendingEntity stale = cmds.CreateEntity();
            cmds.Clear();
            (void)cmds.CreateEntity();
            cmds.AddComponent<Pos>(stale, {});
        },
        "earlier recording");
}
#endif

TEST_F(EcsTest, LifecycleHooksFireOnDirectAndBufferedPaths)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Tracked>(e, { 42 });
    EXPECT_EQ(g_OnAddCount, 1);
    world.RemoveComponent<Tracked>(e);
    EXPECT_EQ(g_OnRemoveCount, 1);

    CommandBuffer cmds(world);
    cmds.AddComponent<Tracked>(e, { 7 });
    cmds.RemoveComponent<Tracked>(e);
    cmds.Flush();
    EXPECT_EQ(g_OnAddCount, 2);
    EXPECT_EQ(g_OnRemoveCount, 2);
}

TEST_F(EcsTest, LifecycleHook_StructuralMutationAssertsInDebug)
{
    [[maybe_unused]] EntityId e = world.CreateEntity();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(world.AddComponent<HookAddsMass>(e, { 1 }),
                 "lifecycle hook is active");
#endif
}

struct GameConfig    { int MaxEnemies = 100; };
struct AudioSettings { float Volume = 0.8f; };

TEST_F(EcsTest, ResourcesAddSetGetAndReverseTeardownWithoutUaf)
{
    EXPECT_FALSE(world.HasResource<GameConfig>());
    EXPECT_EQ(world.TryGetResource<AudioSettings>(), nullptr);

    world.AddResource<GameConfig>(GameConfig{ 50 });
    EXPECT_EQ(world.GetResource<GameConfig>().MaxEnemies, 50);

    // SetResource updates in place, preserving address.
    const GameConfig* addr = &world.GetResource<GameConfig>();
    world.SetResource<GameConfig>(GameConfig{ 75 });
    EXPECT_EQ(&world.GetResource<GameConfig>(), addr);
    EXPECT_EQ(world.GetResource<GameConfig>().MaxEnemies, 75);

    // SetResource inserts when absent.
    world.SetResource<AudioSettings>(AudioSettings{ 0.5f });
    EXPECT_FLOAT_EQ(std::as_const(world).TryGetResource<AudioSettings>()->Volume, 0.5f);

    // Reverse-insertion teardown: second destroyed before first; neither observes a dangling pointer.
    std::vector<int> order;
    struct GuardResB;
    struct GuardResA
    {
        World* W;
        std::vector<int>* Order;
        ~GuardResA()
        {
            EXPECT_EQ(W->TryGetResource<GuardResB>(), nullptr);
            EXPECT_EQ(W->TryGetResource<GuardResA>(), nullptr);
            Order->push_back(1);
        }
    };
    struct GuardResB
    {
        World* W;
        std::vector<int>* Order;
        ~GuardResB()
        {
            EXPECT_NE(W->TryGetResource<GuardResA>(), nullptr);
            EXPECT_EQ(W->TryGetResource<GuardResB>(), nullptr);
            Order->push_back(2);
        }
    };
    {
        World teardownWorld;
        teardownWorld.AddResource<GuardResA>(&teardownWorld, &order);
        teardownWorld.AddResource<GuardResB>(&teardownWorld, &order);
    }
    EXPECT_EQ(order, (std::vector<int>{ 2, 1 }));
}

TEST_F(EcsTest, Invariant_QueryScopeGuardNests)
{
    world.PushQueryScope();
    world.PushQueryScope();
    EXPECT_TRUE(world.InQueryScope());
    world.PopQueryScope();
    EXPECT_TRUE(world.InQueryScope());
    world.PopQueryScope();
    EXPECT_FALSE(world.InQueryScope());
}

TEST_F(EcsTest, EntityIdOrderingAndHashDistribution)
{
    const EntityId a{ 1, 1 };
    const EntityId b{ 1, 2 };
    const EntityId c{ 2, 1 };
    EXPECT_LT(a, b);
    EXPECT_LT(b, c);

    // Consecutive never-recycled entities must spread across power-of-two low-bit buckets.
    constexpr std::size_t kBuckets = 64;
    std::unordered_set<std::size_t> lowBuckets;
    const EntityIdHash hasher;
    for (EntityIndex idx = 0; idx < 256; ++idx)
        lowBuckets.insert(hasher(EntityId{ idx, 1 }) & (kBuckets - 1));
    EXPECT_GT(lowBuckets.size(), 48u);
}

TEST_F(EcsTest, Stress_CommandBufferBatchedNonContiguousAddRemovePreservesData)
{
    std::vector<EntityId> entities;
    entities.reserve(2000);
    for (int i = 0; i < 2000; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, { static_cast<float>(i), 0.f, 0.f });
        world.AddComponent<Vel>(e, { static_cast<float>(i * 2), 0.f, 0.f });
        entities.push_back(e);
    }

    CommandBuffer add(world);
    for (int i = 1999; i >= 0; i -= 3)
        add.AddComponent<Mass>(entities[i], { static_cast<float>(i * 3) });
    add.Flush();

    for (int i = 0; i < 2000; ++i)
    {
        ASSERT_TRUE(world.HasComponent<Pos>(entities[i]));
        ASSERT_TRUE(world.HasComponent<Vel>(entities[i]));
        EXPECT_EQ(std::as_const(world).TryGet<Pos>(entities[i])->X, static_cast<float>(i));
        EXPECT_EQ(std::as_const(world).TryGet<Vel>(entities[i])->X, static_cast<float>(i * 2));
        EXPECT_EQ(world.HasComponent<Mass>(entities[i]), i % 3 == 1);
        if (i % 3 == 1)
        {
            EXPECT_EQ(std::as_const(world).TryGet<Mass>(entities[i])->Value, static_cast<float>(i * 3));
        }
    }

    CommandBuffer remove(world);
    for (int i = 1; i < 2000; i += 6)
        remove.RemoveComponent<Mass>(entities[i]);
    remove.Flush();

    for (int i = 0; i < 2000; ++i)
    {
        const bool shouldHaveMass = (i % 3 == 1) && (i % 6 != 1);
        EXPECT_EQ(world.HasComponent<Mass>(entities[i]), shouldHaveMass);
        EXPECT_EQ(std::as_const(world).TryGet<Pos>(entities[i])->X, static_cast<float>(i));
        EXPECT_EQ(std::as_const(world).TryGet<Vel>(entities[i])->X, static_cast<float>(i * 2));
    }
}

TEST_F(EcsTest, CommandBuffer_RepeatedAddInOneRunKeepsOneRowAndTheLastValue)
{
    EntityId first  = world.CreateEntity();
    EntityId second = world.CreateEntity();
    world.AddComponent<Pos>(first, { 1.f, 0.f, 0.f });
    world.AddComponent<Pos>(second, { 2.f, 0.f, 0.f });

    CommandBuffer cmds(world);
    cmds.AddComponent<Vel>(first, { 10.f, 0.f, 0.f });
    cmds.AddComponent<Vel>(first, { 20.f, 0.f, 0.f });
    cmds.AddComponent<Vel>(second, { 30.f, 0.f, 0.f });
    cmds.Flush();

    int rows = 0;
    Query<Read<Pos>, Read<Vel>> q(world);
    q.ForEachChunk([&rows](auto& view) { rows += static_cast<int>(view.Count()); });
    EXPECT_EQ(rows, 2);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(first)->X, 1.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(second)->X, 2.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(first)->X, 20.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(second)->X, 30.f);
}

TEST_F(EcsTest, CommandBuffer_AddingAComponentAnEntityHasOverwritesAndBumpsChanged)
{
    EntityId held  = world.CreateEntity();
    EntityId fresh = world.CreateEntity();
    world.AddComponent<Vel>(held, { 1.f, 0.f, 0.f });
    world.AddComponent<Pos>(held, { 5.f, 0.f, 0.f });
    world.AddComponent<Pos>(fresh, { 6.f, 0.f, 0.f });

    const uint32_t priorFrame = world.CurrentFrame();
    world.AdvanceFrame();

    CommandBuffer cmds(world);
    cmds.AddComponent<Vel>(held, { 2.f, 0.f, 0.f });
    cmds.AddComponent<Vel>(fresh, { 3.f, 0.f, 0.f });
    cmds.Flush();

    EXPECT_EQ(std::as_const(world).TryGet<Vel>(held)->X, 2.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(fresh)->X, 3.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(held)->X, 5.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(fresh)->X, 6.f);

    Query<Changed<Vel>> changed(world);
    int seen = 0;
    changed.ForEachChunk([&](auto& view) { seen += static_cast<int>(view.Count()); }, priorFrame);
    EXPECT_EQ(seen, 2);
}

TEST_F(EcsTest, CommandBuffer_RepeatedRemoveAndMissingRemoveAreSafe)
{
    EntityId first  = world.CreateEntity();
    EntityId second = world.CreateEntity();
    for (EntityId entity : { first, second })
    {
        world.AddComponent<Pos>(entity, { entity == first ? 1.f : 2.f, 0.f, 0.f });
        world.AddComponent<Vel>(entity, {});
    }

    CommandBuffer cmds(world);
    cmds.RemoveComponent<Vel>(first);
    cmds.RemoveComponent<Vel>(first);
    cmds.RemoveComponent<Vel>(second);
    cmds.RemoveComponent<Mass>(first);
    cmds.Flush();

    EXPECT_FALSE(world.HasComponent<Vel>(first));
    EXPECT_FALSE(world.HasComponent<Vel>(second));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(first)->X, 1.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(second)->X, 2.f);
}
