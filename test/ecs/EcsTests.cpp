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

// float and double stand in for "some unregistered type".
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

    int CountChanged(auto& query, uint32_t referenceFrame)
    {
        int seen = 0;
        query.ForEachChunk([&seen](auto& view) { seen += static_cast<int>(view.Count()); }, referenceFrame);
        return seen;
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

TEST_F(EcsTest, CreateEntityReturnsValidId)
{
    EntityId e = world.CreateEntity();
    EXPECT_TRUE(e.IsValid());
    EXPECT_TRUE(world.IsAlive(e));
}

TEST_F(EcsTest, DestroyEntityMakesItDead)
{
    EntityId e = world.CreateEntity();
    world.DestroyEntity(e);
    EXPECT_FALSE(world.IsAlive(e));
}

TEST_F(EcsTest, RecycledIndexHasDifferentGeneration)
{
    EntityId first = world.CreateEntity();
    const EntityIndex idx = first.Index;
    world.DestroyEntity(first);

    EntityId second = world.CreateEntity();
    EXPECT_EQ(second.Index, idx);
    EXPECT_NE(second.Generation, first.Generation);
    EXPECT_FALSE(world.IsAlive(first));
    EXPECT_TRUE(world.IsAlive(second));
}

TEST_F(EcsTest, EntityCountTracksLiveEntities)
{
    EXPECT_EQ(world.EntityCount(), 0u);
    EntityId e1 = world.CreateEntity();
    EntityId e2 = world.CreateEntity();
    EXPECT_EQ(world.EntityCount(), 2u);
    world.DestroyEntity(e1);
    EXPECT_EQ(world.EntityCount(), 1u);
    world.DestroyEntity(e2);
    EXPECT_EQ(world.EntityCount(), 0u);
    world.CreateEntity();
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

TEST_F(EcsTest, AddComponentMakesItVisible)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 1.f, 2.f, 3.f });
    EXPECT_TRUE(world.HasComponent<Pos>(e));
    const Pos* p = std::as_const(world).TryGet<Pos>(e);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->X, 1.f);
    EXPECT_EQ(p->Y, 2.f);
    EXPECT_EQ(p->Z, 3.f);
}

TEST_F(EcsTest, RemoveComponentMakesItInvisible)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 1.f, 0.f, 0.f });
    world.RemoveComponent<Pos>(e);
    EXPECT_FALSE(world.HasComponent<Pos>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e), nullptr);
}

TEST_F(EcsTest, AddMultipleComponentsIndependently)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 1.f, 0.f, 0.f });
    world.AddComponent<Vel>(e, { 0.f, 1.f, 0.f });
    world.AddComponent<HP>(e, { 50.f });

    EXPECT_TRUE(world.HasComponent<Pos>(e));
    EXPECT_TRUE(world.HasComponent<Vel>(e));
    EXPECT_TRUE(world.HasComponent<HP>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e)->X, 1.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(e)->Y, 1.f);
    EXPECT_EQ(std::as_const(world).TryGet<HP>(e)->Value, 50.f);
}

TEST_F(EcsTest, RemoveOneOfMultipleComponentsPreservesOthers)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 3.f, 0.f, 0.f });
    world.AddComponent<Vel>(e, { 0.f, 0.f, 2.f });
    world.RemoveComponent<Pos>(e);

    EXPECT_FALSE(world.HasComponent<Pos>(e));
    EXPECT_TRUE(world.HasComponent<Vel>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(e)->Z, 2.f);
}

TEST_F(EcsTest, TryGetReturnsNullForDeadEntity)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    world.DestroyEntity(e);
    EXPECT_EQ(world.TryGet<Pos>(e), nullptr);
    EXPECT_EQ(world.ArchetypeOf(e), UINT32_MAX);
}

TEST_F(EcsTest, TryGetReturnsNullForUnregisteredType)
{
    EntityId e = world.CreateEntity();
    EXPECT_EQ(world.TryGet<float>(e), nullptr);
    EXPECT_EQ(std::as_const(world).TryGet<float>(e), nullptr);
}

TEST_F(EcsTest, InvalidComponentIdIsNeverPresent)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    EXPECT_FALSE(world.HasComponent(e, InvalidComponentId));
    EXPECT_EQ(world.GetComponentRaw(e, InvalidComponentId), nullptr);
    EXPECT_EQ(std::as_const(world).GetComponentRaw(e, InvalidComponentId), nullptr);
}

TEST_F(EcsTest, AddComponentDuringActiveQueryAssertsInDebug)
{
    [[maybe_unused]] EntityId e = world.CreateEntity();
    world.PushQueryScope();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(world.AddComponent<Pos>(e), "Structural change during active query/lifecycle hook");
#endif
    world.PopQueryScope();
}

TEST_F(EcsTest, TagComponentHasNoDataColumn)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<TagFrozen>(e);
    EXPECT_TRUE(world.HasComponent<TagFrozen>(e));

    const Archetype& arch = *world.GetArchetypes()[world.ArchetypeOf(e)];
    EXPECT_TRUE(arch.Columns.empty());
    ASSERT_FALSE(arch.Chunks.empty());
    EXPECT_EQ(arch.Chunks[0]->ColumnCount, 0u);
}

TEST_F(EcsTest, TagComponentsDoNotAffectRowSize)
{
    const EntityId plain = world.CreateEntity();
    world.AddComponent<Pos>(plain, {});
    const EntityId tagged = world.CreateEntity();
    world.AddComponent<Pos>(tagged, {});
    world.AddComponent<TagFrozen>(tagged);

    const auto& archetypes = world.GetArchetypes();
    ASSERT_NE(world.ArchetypeOf(plain), world.ArchetypeOf(tagged));
    EXPECT_EQ(archetypes[world.ArchetypeOf(plain)]->RowsPerChunk,
              archetypes[world.ArchetypeOf(tagged)]->RowsPerChunk);
}

TEST_F(EcsTest, TagOnlyChunksHoldAWholeChunkOfEntityIndices)
{
    std::vector<EntityId> entities;
    for (int i = 0; i < 100; ++i)
    {
        entities.push_back(world.CreateEntity());
        world.AddComponent<TagFrozen>(entities.back());
    }

    const Archetype& arch = *world.GetArchetypes()[world.ArchetypeOf(entities[0])];
    EXPECT_EQ(arch.RowsPerChunk, static_cast<uint32_t>(ChunkSizeBytes / sizeof(EntityIndex)));
    EXPECT_EQ(arch.Chunks.size(), 1u);
}

TEST_F(EcsTest, TagComponentRemoval)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<TagFrozen>(e);
    world.AddComponent<Pos>(e, { 1.f, 0.f, 0.f });
    world.RemoveComponent<TagFrozen>(e);
    EXPECT_FALSE(world.HasComponent<TagFrozen>(e));
    EXPECT_TRUE(world.HasComponent<Pos>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e)->X, 1.f);
}

TEST_F(EcsTest, EntitiesWithSameSignatureShareArchetype)
{
    EntityId e1 = world.CreateEntity();
    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e1, {});
    world.AddComponent<Vel>(e1, {});
    world.AddComponent<Pos>(e2, {});
    world.AddComponent<Vel>(e2, {});

    EXPECT_EQ(world.ArchetypeOf(e1), world.ArchetypeOf(e2));
}

TEST_F(EcsTest, CountComponentsCountsOnlyHolders)
{
    EntityId e1 = world.CreateEntity();
    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e1, {});
    world.AddComponent<Pos>(e2, {});
    world.AddComponent<Vel>(e2, {});

    EXPECT_EQ(world.CountComponents<Pos>(), 2u);
    EXPECT_EQ(world.CountComponents<Vel>(), 1u);
    EXPECT_EQ(world.CountComponents<Mass>(), 0u);
    EXPECT_EQ(world.CountComponents<float>(), 0u);
}

TEST_F(EcsTest, AnEmptyEntityTakesItsRowAtItsSignature)
{
    const EntityId first = world.CreateEntity();
    const EntityId second = world.CreateEntity();
    const EntityId third = world.CreateEntity();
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

TEST_F(EcsTest, DataPreservedAcrossArchetypeTransition)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 7.f, 8.f, 9.f });
    world.AddComponent<Vel>(e, { 1.f, 2.f, 3.f });

    const Pos* p = std::as_const(world).TryGet<Pos>(e);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->X, 7.f);
    EXPECT_EQ(p->Y, 8.f);
    EXPECT_EQ(p->Z, 9.f);
}

TEST_F(EcsTest, SwapAndPopUpdatesMovedEntityLocation)
{
    EntityId entities[10];
    for (int i = 0; i < 10; ++i)
    {
        entities[i] = world.CreateEntity();
        world.AddComponent<Pos>(entities[i], { static_cast<float>(i), 0.f, 0.f });
    }

    world.DestroyEntity(entities[4]);

    EXPECT_TRUE(world.IsAlive(entities[9]));
    const Pos* p = std::as_const(world).TryGet<Pos>(entities[9]);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->X, 9.f);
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

    for (int i = 0; i < kCount; i += 7)
        world.DestroyEntity(entities[i]);

    for (int i = 0; i < kCount; ++i)
    {
        if (i % 7 == 0)
        {
            EXPECT_FALSE(world.IsAlive(entities[i]));
            continue;
        }
        ASSERT_TRUE(world.IsAlive(entities[i]));
        EXPECT_FLOAT_EQ(std::as_const(world).TryGet<Pos>(entities[i])->X, static_cast<float>(i));
    }

    int visited = 0;
    Query<Read<Pos>> q(world);
    q.ForEachChunk([&](auto& view) {
        const auto pos = view.template Read<Pos>();
        for (uint32_t r = 0; r < view.Count(); ++r)
        {
            EXPECT_FLOAT_EQ(std::as_const(world).TryGet<Pos>(view.Entity(r))->X, pos[r].X);
            ++visited;
        }
    });
    EXPECT_EQ(visited, static_cast<int>(world.EntityCount()));
}

TEST_F(EcsTest, QueryReadWrite_IteratesAllMatchingEntities)
{
    for (int i = 0; i < 50; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, { 0.f, 0.f, 0.f });
        world.AddComponent<Vel>(e, { 1.f, 0.f, 0.f });
    }

    Query<Read<Vel>, Write<Pos>> q(world);
    q.ForEachChunk([](auto& view) {
        auto vel = view.template Read<Vel>();
        auto pos = view.template Write<Pos>();
        for (uint32_t i = 0; i < view.Count(); ++i)
            pos[i].X += vel[i].X;
    });

    Query<Read<Pos>> verify(world);
    int total = 0;
    verify.ForEachChunk([&total](auto& view) {
        total += static_cast<int>(view.Count());
        auto pos = view.template Read<Pos>();
        for (uint32_t i = 0; i < view.Count(); ++i)
            EXPECT_EQ(pos[i].X, 1.f);
    });
    EXPECT_EQ(total, 50);
}

TEST_F(EcsTest, QueryWith_OnlyMatchesEntitiesWithTag)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<HP>(e1, { 100.f });
    world.AddComponent<TagPlayer>(e1);

    EntityId e2 = world.CreateEntity();
    world.AddComponent<HP>(e2, { 80.f });

    Query<Read<HP>, With<TagPlayer>> q(world);
    int count = 0;
    q.ForEachChunk([&count](auto& view) { count += static_cast<int>(view.Count()); });
    EXPECT_EQ(count, 1);
}

TEST_F(EcsTest, QueryWithout_ExcludesTaggedEntities)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<HP>(e1, { 100.f });

    EntityId e2 = world.CreateEntity();
    world.AddComponent<HP>(e2, { 50.f });
    world.AddComponent<TagFrozen>(e2);

    Query<Read<HP>, Without<TagFrozen>> q(world);
    int count = 0;
    q.ForEachChunk([&count](auto& view) { count += static_cast<int>(view.Count()); });
    EXPECT_EQ(count, 1);
}

TEST_F(EcsTest, QueryWithAndWithout_WritesOnlyTheMatch)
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
    q.ForEachChunk([](auto& view) {
        auto hp = view.template Write<HP>();
        for (uint32_t i = 0; i < view.Count(); ++i)
            hp[i].Value -= 10.f;
    });

    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<HP>(e1)->Value, 90.f);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<HP>(e2)->Value, 50.f);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGet<HP>(e3)->Value, 80.f);
}

TEST_F(EcsTest, QueryMatchesMultipleArchetypes)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<Pos>(e1, { 1.f, 0.f, 0.f });

    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e2, { 2.f, 0.f, 0.f });
    world.AddComponent<Vel>(e2, {});

    Query<Read<Pos>> q(world);
    int count = 0;
    q.ForEachChunk([&count](auto& view) { count += static_cast<int>(view.Count()); });
    EXPECT_EQ(count, 2);
}

TEST_F(EcsTest, QueryCacheUpdatesWhenNewArchetypeCreated)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<Pos>(e1, { 1.f, 0.f, 0.f });

    Query<Read<Pos>> q(world);
    int count1 = 0;
    q.ForEachChunk([&count1](auto& view) { count1 += static_cast<int>(view.Count()); });
    EXPECT_EQ(count1, 1);

    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e2, { 2.f, 0.f, 0.f });
    world.AddComponent<Vel>(e2, {});

    int count2 = 0;
    q.ForEachChunk([&count2](auto& view) { count2 += static_cast<int>(view.Count()); });
    EXPECT_EQ(count2, 2);
}

TEST_F(EcsTest, FrameCounterStartsAtOneAndAdvances)
{
    EXPECT_EQ(world.CurrentFrame(), 1u);
    world.AdvanceFrame();
    EXPECT_EQ(world.CurrentFrame(), 2u);
}

TEST_F(EcsTest, Changed_MatchesEntitiesCreatedOnTheFirstFrame)
{
    for (int i = 0; i < 1400; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, {});
    }

    Query<Read<Pos>, Changed<Pos>> changed(world);
    EXPECT_EQ(CountChanged(changed, 0), 1400);
}

TEST_F(EcsTest, Changed_MatchesChunkWrittenThisFrame)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    Query<Write<Pos>> writer(world);
    writer.ForEachChunk([](auto& view) {
        auto pos = view.template Write<Pos>();
        for (uint32_t i = 0; i < view.Count(); ++i)
            pos[i].X = 99.f;
    });

    Query<Read<Pos>, Changed<Pos>> reader(world);
    EXPECT_EQ(CountChanged(reader, creationFrame), 1);
}

TEST_F(EcsTest, Changed_SkipsChunkNotWrittenSinceTheReferenceFrame)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();
    world.AdvanceFrame();

    Query<Read<Pos>, Changed<Pos>> q(world);
    EXPECT_EQ(CountChanged(q, creationFrame), 0);
}

TEST_F(EcsTest, Changed_ConstTryGetDoesNotMarkTheChunk)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    ASSERT_NE(std::as_const(world).TryGet<Pos>(e), nullptr);

    Query<Read<Pos>, Changed<Pos>> changed(world);
    EXPECT_EQ(CountChanged(changed, creationFrame), 0);
}

TEST_F(EcsTest, Changed_IsTrackedPerChunk)
{
    std::vector<EntityId> entities;
    entities.reserve(1400);
    for (int i = 0; i < 1400; ++i)
    {
        entities.push_back(world.CreateEntity());
        world.AddComponent<Pos>(entities.back(), { static_cast<float>(i), 0.f, 0.f });
    }

    const Archetype& posArch = *world.GetArchetypes()[world.ArchetypeOf(entities[0])];
    ASSERT_GE(posArch.Chunks.size(), 2u);
    const uint32_t firstChunkCount = posArch.Chunks[0]->RowCount;
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    world.TryGet<Pos>(entities[0])->X = 999.f;

    Query<Read<Pos>, Changed<Pos>> changed(world);
    EXPECT_EQ(CountChanged(changed, creationFrame), static_cast<int>(firstChunkCount));
}

TEST_F(EcsTest, MultipleChangedAccessorsRequireAllToHaveChanged)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    world.AddComponent<Vel>(e, {});
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    Query<Changed<Pos>, Changed<Vel>> bothChanged(world);
    world.TryGet<Pos>(e)->X = 5.f;
    EXPECT_EQ(CountChanged(bothChanged, creationFrame), 0);

    world.TryGet<Vel>(e)->X = 1.f;
    EXPECT_EQ(CountChanged(bothChanged, creationFrame), 1);
}

TEST_F(EcsTest, WriteAccessBumpsColumnVersionConservatively)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    world.AdvanceFrame();

    Query<Write<Pos>> q(world);
    q.ForEachChunk([](auto&) {});

    const Archetype& arch = *world.GetArchetypes()[world.ArchetypeOf(e)];
    const uint32_t col = arch.Chunks[0]->FindColumn(world.GetComponentId<Pos>());
    ASSERT_NE(col, UINT32_MAX);
    EXPECT_EQ(arch.Chunks[0]->ColumnLastWrittenFrame(col), world.CurrentFrame());
}

#ifndef NDEBUG
TEST_F(EcsTest, NonZeroReferenceFrameWithoutChangedAccessorAsserts)
{
    Query<Read<Pos>> q(world);
    EXPECT_DEATH(q.ForEachChunk([](auto&) {}, 1), "no Changed<T> accessor");
}
#endif

TEST_F(EcsTest, ForEachComponentVisitsEveryHolder)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<Pos>(e1, { 1.f, 0.f, 0.f });
    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e2, { 2.f, 0.f, 0.f });
    world.AddComponent<Vel>(e2, {});

    float sum = 0.f;
    std::as_const(world).ForEachComponent<Pos>([&](EntityId id, const Pos& p) {
        EXPECT_TRUE(world.IsAlive(id));
        sum += p.X;
    });
    EXPECT_FLOAT_EQ(sum, 3.f);
}

TEST_F(EcsTest, ConstForEachComponentDoesNotMarkChanged)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, {});
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    std::as_const(world).ForEachComponent<Pos>([](EntityId, const Pos&) {});

    Query<Changed<Pos>> changed(world);
    EXPECT_EQ(CountChanged(changed, creationFrame), 0);
}

TEST_F(EcsTest, MutableForEachComponentWritesAndMarksChanged)
{
    EntityId e1 = world.CreateEntity();
    world.AddComponent<Pos>(e1, { 1.f, 0.f, 0.f });
    EntityId e2 = world.CreateEntity();
    world.AddComponent<Pos>(e2, { 2.f, 0.f, 0.f });
    world.AddComponent<Vel>(e2, {});
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    world.ForEachComponent<Pos>([](EntityId, Pos& p) { p.X *= 10.f; });

    Query<Changed<Pos>> changed(world);
    EXPECT_EQ(CountChanged(changed, creationFrame), 2);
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

TEST_F(EcsTest, CommandBuffer_AddComponent_FlushApplies)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.AddComponent<Pos>(e, { 5.f, 6.f, 7.f });
    EXPECT_FALSE(world.HasComponent<Pos>(e));
    cmds.Flush();
    ASSERT_TRUE(world.HasComponent<Pos>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e)->X, 5.f);
}

TEST_F(EcsTest, CommandBuffer_RemoveComponent_FlushApplies)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Pos>(e, { 1.f, 0.f, 0.f });

    CommandBuffer cmds(world);
    cmds.RemoveComponent<Pos>(e);
    EXPECT_TRUE(world.HasComponent<Pos>(e));
    cmds.Flush();
    EXPECT_FALSE(world.HasComponent<Pos>(e));
}

TEST_F(EcsTest, CommandBuffer_DestroyEntity_FlushApplies)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.DestroyEntity(e);
    EXPECT_TRUE(world.IsAlive(e));
    cmds.Flush();
    EXPECT_FALSE(world.IsAlive(e));
}

TEST_F(EcsTest, CommandBuffer_CreateEntity_FlushApplies)
{
    CommandBuffer cmds(world);
    cmds.CreateEntity();
    EXPECT_EQ(world.EntityCount(), 0u);
    cmds.Flush();
    EXPECT_EQ(world.EntityCount(), 1u);
}

TEST_F(EcsTest, CommandBuffer_FlushOrderMatchesRecordOrder)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.AddComponent<Pos>(e, { 1.f, 0.f, 0.f });
    cmds.AddComponent<Vel>(e, { 0.f, 1.f, 0.f });
    cmds.RemoveComponent<Pos>(e);
    cmds.Flush();

    EXPECT_FALSE(world.HasComponent<Pos>(e));
    ASSERT_TRUE(world.HasComponent<Vel>(e));
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(e)->Y, 1.f);
}

TEST_F(EcsTest, CommandBuffer_SkipsDeadEntityOnFlush)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.AddComponent<Pos>(e, {});
    world.DestroyEntity(e);
    cmds.Flush();
    EXPECT_FALSE(world.IsAlive(e));
    EXPECT_EQ(world.CountComponents<Pos>(), 0u);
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

TEST_F(EcsTest, CommandBuffer_MultipleFlushesWork)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.AddComponent<Pos>(e, { 1.f, 0.f, 0.f });
    cmds.Flush();
    cmds.AddComponent<Vel>(e, { 0.f, 2.f, 0.f });
    cmds.Flush();

    EXPECT_EQ(std::as_const(world).TryGet<Pos>(e)->X, 1.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(e)->Y, 2.f);
}

TEST_F(EcsTest, CommandBuffer_ClearDiscardsQueuedCommands)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.DestroyEntity(e);
    cmds.CreateEntity();
    cmds.Clear();
    EXPECT_TRUE(cmds.IsEmpty());

    cmds.Flush();
    EXPECT_TRUE(world.IsAlive(e));
    EXPECT_EQ(world.EntityCount(), 1u);
}

TEST_F(EcsTest, CommandBuffer_ThrowingHookDoesNotReplayEarlierCommands)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.CreateEntity();
    cmds.AddComponent<ThrowOnAdd>(e, { 1 });

    EXPECT_THROW(cmds.Flush(), std::runtime_error);
    EXPECT_TRUE(cmds.IsEmpty());
    EXPECT_EQ(world.EntityCount(), 2u);

    EXPECT_NO_THROW(cmds.Flush());
    EXPECT_EQ(world.EntityCount(), 2u);
}

#ifndef NDEBUG
TEST_F(EcsTest, CommandBuffer_PendingEntityFromBeforeAFlushAsserts)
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
}

TEST_F(EcsTest, CommandBuffer_PendingEntityFromBeforeAClearAsserts)
{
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

TEST_F(EcsTest, CommandBuffer_RepeatedAddInOneRunKeepsOneRowAndTheLastValue)
{
    EntityId first = world.CreateEntity();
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

TEST_F(EcsTest, CommandBuffer_AddingAComponentAnEntityHasOverwritesIt)
{
    EntityId held = world.CreateEntity();
    EntityId fresh = world.CreateEntity();
    world.AddComponent<Vel>(held, { 1.f, 0.f, 0.f });
    world.AddComponent<Pos>(held, { 5.f, 0.f, 0.f });
    world.AddComponent<Pos>(fresh, { 6.f, 0.f, 0.f });

    CommandBuffer cmds(world);
    cmds.AddComponent<Vel>(held, { 2.f, 0.f, 0.f });
    cmds.AddComponent<Vel>(fresh, { 3.f, 0.f, 0.f });
    cmds.Flush();

    EXPECT_EQ(std::as_const(world).TryGet<Vel>(held)->X, 2.f);
    EXPECT_EQ(std::as_const(world).TryGet<Vel>(fresh)->X, 3.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(held)->X, 5.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(fresh)->X, 6.f);
}

TEST_F(EcsTest, CommandBuffer_OverwriteMarksTheColumnChanged)
{
    EntityId held = world.CreateEntity();
    world.AddComponent<Vel>(held, { 1.f, 0.f, 0.f });
    const uint32_t creationFrame = world.CurrentFrame();
    world.AdvanceFrame();

    CommandBuffer cmds(world);
    cmds.AddComponent<Vel>(held, { 2.f, 0.f, 0.f });
    cmds.Flush();

    Query<Changed<Vel>> changed(world);
    EXPECT_EQ(CountChanged(changed, creationFrame), 1);
}

TEST_F(EcsTest, CommandBuffer_RepeatedRemoveInOneRunMovesTheEntityOnce)
{
    EntityId first = world.CreateEntity();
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
    cmds.Flush();

    EXPECT_FALSE(world.HasComponent<Vel>(first));
    EXPECT_FALSE(world.HasComponent<Vel>(second));
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(first)->X, 1.f);
    EXPECT_EQ(std::as_const(world).TryGet<Pos>(second)->X, 2.f);
}

TEST_F(EcsTest, CommandBuffer_RemovingAComponentAnEntityLacksIsNoOp)
{
    EntityId entity = world.CreateEntity();
    world.AddComponent<Pos>(entity, { 7.f, 0.f, 0.f });

    CommandBuffer cmds(world);
    cmds.RemoveComponent<Vel>(entity);
    cmds.Flush();

    EXPECT_EQ(std::as_const(world).TryGet<Pos>(entity)->X, 7.f);
}

TEST_F(EcsTest, OnAddHook_FiresOnDirectAddComponent)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Tracked>(e, { 42 });
    EXPECT_EQ(g_OnAddCount, 1);
}

TEST_F(EcsTest, OnRemoveHook_FiresOnDirectRemoveComponent)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Tracked>(e, { 1 });
    world.RemoveComponent<Tracked>(e);
    EXPECT_EQ(g_OnRemoveCount, 1);
}

TEST_F(EcsTest, OnAddHook_FiresOnCommandBufferFlush)
{
    EntityId e = world.CreateEntity();
    CommandBuffer cmds(world);
    cmds.AddComponent<Tracked>(e, { 7 });
    EXPECT_EQ(g_OnAddCount, 0);
    cmds.Flush();
    EXPECT_EQ(g_OnAddCount, 1);
}

TEST_F(EcsTest, OnRemoveHook_FiresOnCommandBufferFlush)
{
    EntityId e = world.CreateEntity();
    world.AddComponent<Tracked>(e, { 3 });
    CommandBuffer cmds(world);
    cmds.RemoveComponent<Tracked>(e);
    cmds.Flush();
    EXPECT_EQ(g_OnRemoveCount, 1);
}

TEST_F(EcsTest, LifecycleHook_StructuralMutationAssertsInDebug)
{
    [[maybe_unused]] EntityId e = world.CreateEntity();
#ifdef NDEBUG
    GTEST_SKIP() << "Assertion only fires in debug builds.";
#else
    EXPECT_DEATH(world.AddComponent<HookAddsMass>(e, { 1 }),
                 "Structural change during active query/lifecycle hook");
#endif
}

struct GameConfig    { int MaxEnemies = 100; };
struct AudioSettings { float Volume = 0.8f; };

TEST_F(EcsTest, AddAndGetResource)
{
    world.AddResource<GameConfig>();
    GameConfig& cfg = world.GetResource<GameConfig>();
    EXPECT_EQ(cfg.MaxEnemies, 100);
    cfg.MaxEnemies = 200;
    EXPECT_EQ(world.GetResource<GameConfig>().MaxEnemies, 200);
}

TEST_F(EcsTest, HasResourceReturnsFalseBeforeAdd)
{
    EXPECT_FALSE(world.HasResource<GameConfig>());
    world.AddResource<GameConfig>();
    EXPECT_TRUE(world.HasResource<GameConfig>());
}

TEST_F(EcsTest, TryGetResourceReturnsNullWhenMissing)
{
    EXPECT_EQ(world.TryGetResource<AudioSettings>(), nullptr);
}

TEST_F(EcsTest, MultipleResourceTypes)
{
    world.AddResource<GameConfig>(GameConfig{ 50 });
    world.AddResource<AudioSettings>(AudioSettings{ 0.5f });
    EXPECT_EQ(world.GetResource<GameConfig>().MaxEnemies, 50);
    EXPECT_EQ(world.GetResource<AudioSettings>().Volume, 0.5f);
}

TEST_F(EcsTest, SetResourceUpdatesInPlace)
{
    world.AddResource<GameConfig>(GameConfig{ 50 });
    const GameConfig* address = &world.GetResource<GameConfig>();

    world.SetResource<GameConfig>(GameConfig{ 75 });

    EXPECT_EQ(&world.GetResource<GameConfig>(), address);
    EXPECT_EQ(world.GetResource<GameConfig>().MaxEnemies, 75);
}

TEST_F(EcsTest, SetResourceInsertsWhenAbsent)
{
    world.SetResource<AudioSettings>(AudioSettings{ 0.5f });
    ASSERT_NE(std::as_const(world).TryGetResource<AudioSettings>(), nullptr);
    EXPECT_FLOAT_EQ(std::as_const(world).TryGetResource<AudioSettings>()->Volume, 0.5f);
}

TEST_F(EcsTest, ResourcesTearDownInReverseInsertionOrder)
{
    std::vector<int> order;
    struct LaterResource;
    struct EarlierResource
    {
        World* W;
        std::vector<int>* Order;
        ~EarlierResource()
        {
            EXPECT_EQ(W->TryGetResource<LaterResource>(), nullptr);
            EXPECT_EQ(W->TryGetResource<EarlierResource>(), nullptr);
            Order->push_back(1);
        }
    };
    struct LaterResource
    {
        World* W;
        std::vector<int>* Order;
        ~LaterResource()
        {
            EXPECT_NE(W->TryGetResource<EarlierResource>(), nullptr);
            EXPECT_EQ(W->TryGetResource<LaterResource>(), nullptr);
            Order->push_back(2);
        }
    };
    {
        World teardownWorld;
        teardownWorld.AddResource<EarlierResource>(&teardownWorld, &order);
        teardownWorld.AddResource<LaterResource>(&teardownWorld, &order);
    }
    EXPECT_EQ(order, (std::vector<int>{ 2, 1 }));
}

TEST_F(EcsTest, QueryScopeGuardNests)
{
    world.PushQueryScope();
    world.PushQueryScope();
    EXPECT_TRUE(world.InQueryScope());
    world.PopQueryScope();
    EXPECT_TRUE(world.InQueryScope());
    world.PopQueryScope();
    EXPECT_FALSE(world.InQueryScope());
}

TEST_F(EcsTest, EntityIdOrdersByIndexThenGeneration)
{
    const EntityId a{ 1, 1 };
    const EntityId b{ 1, 2 };
    const EntityId c{ 2, 1 };
    EXPECT_LT(a, b);
    EXPECT_LT(b, c);
}

TEST_F(EcsTest, EntityIdHashSpreadsFreshEntitiesAcrossLowBits)
{
    constexpr std::size_t kBuckets = 64;
    std::unordered_set<std::size_t> lowBuckets;
    const EntityIdHash hasher;
    for (EntityIndex idx = 0; idx < 256; ++idx)
        lowBuckets.insert(hasher(EntityId{ idx, 1 }) & (kBuckets - 1));
    EXPECT_GT(lowBuckets.size(), 48u);
}

TEST_F(EcsTest, Stress_1000EntitiesCreateAndQuery)
{
    for (int i = 0; i < 1000; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, { static_cast<float>(i), 0.f, 0.f });
        world.AddComponent<Vel>(e, { 0.f, 0.f, 1.f });
    }

    int count = 0;
    Query<Read<Pos>, Write<Vel>> q(world);
    q.ForEachChunk([&count](auto& view) { count += static_cast<int>(view.Count()); });
    EXPECT_EQ(count, 1000);
}

TEST_F(EcsTest, Stress_CommandBufferBulkAddRemove)
{
    std::vector<EntityId> entities;
    entities.reserve(500);
    for (int i = 0; i < 500; ++i)
    {
        EntityId e = world.CreateEntity();
        world.AddComponent<Pos>(e, {});
        entities.push_back(e);
    }

    CommandBuffer cmds(world);
    for (auto e : entities)
        cmds.AddComponent<Vel>(e, { 1.f, 0.f, 0.f });
    cmds.Flush();

    int withBoth = 0;
    Query<Read<Pos>, Read<Vel>> q(world);
    q.ForEachChunk([&withBoth](auto& view) { withBoth += static_cast<int>(view.Count()); });
    EXPECT_EQ(withBoth, 500);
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
