#include <ecs/Ecs.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>

struct SchemaPosition
{
    float X = 3.0f;
    float Y = 4.0f;
};

struct SchemaVelocity
{
    float X = 0.0f;
    float Y = 0.0f;
};

struct SchemaTag
{
};

struct SchemaCollisionA
{
    std::uint32_t Value = 0;
};

struct SchemaCollisionB
{
    std::uint64_t Value = 0;
};

struct SchemaHookCounts
{
    static inline int Added = 0;
    static inline int Removed = 0;
};

struct SchemaHooked
{
    int Value = 0;
};

struct SchemaCycleA { int V = 0; };
struct SchemaCycleB { int V = 0; };

template <>
struct ComponentTraits<SchemaHooked>
{
    static void OnAdd(SchemaHooked&, World&, EntityId) { ++SchemaHookCounts::Added; }
    static void OnRemove(const SchemaHooked&, World&, EntityId) { ++SchemaHookCounts::Removed; }
};

template <>
struct ComponentTraits<SchemaCycleA>
{
    using DerivedComponents = std::tuple<SchemaCycleB>;
};

template <>
struct ComponentTraits<SchemaCycleB>
{
    using DerivedComponents = std::tuple<SchemaCycleA>;
};

SENCHA_DECLARE_COMPONENT_TYPE(SchemaHooked,     "test.schema_hooked");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaPosition,   "test.schema_position");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaVelocity,   "test.schema_velocity");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaTag,        "test.schema_tag");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaCollisionA, "test.schema_collision");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaCollisionB, "test.schema_collision");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaCycleA,     "test.schema_cycle_a");
SENCHA_DECLARE_COMPONENT_TYPE(SchemaCycleB,     "test.schema_cycle_b");

namespace
{
std::span<const std::byte> BytesOf(const auto& value)
{
    return { reinterpret_cast<const std::byte*>(&value), sizeof(value) };
}

WorldComponentSchema SealedSchema()
{
    WorldComponentSchema schema;
    schema.Add<SchemaPosition>();
    schema.Add<SchemaVelocity>();
    schema.Add<SchemaTag>();
    schema.Add<SchemaHooked>();
    schema.Seal();
    return schema;
}
} // namespace

TEST(WorldComponentSchema, AddRecordsOrderedStorageContracts)
{
    WorldComponentSchema schema;

    EXPECT_TRUE(schema.Add<SchemaPosition>());
    EXPECT_TRUE(schema.Add<SchemaTag>());
    EXPECT_FALSE(schema.Add<SchemaPosition>());

    ASSERT_EQ(schema.Size(), 2u);
    ASSERT_EQ(schema.Entries().size(), 2u);

    EXPECT_EQ(schema.Entries()[0].Type, ResolveComponentTypeId<SchemaPosition>());
    EXPECT_EQ(schema.Entries()[0].Name, "test.schema_position");
    EXPECT_EQ(schema.Entries()[0].Size, sizeof(SchemaPosition));
    EXPECT_EQ(schema.Entries()[0].Alignment, alignof(SchemaPosition));
    EXPECT_FALSE(schema.Entries()[0].IsTag);

    EXPECT_EQ(schema.Entries()[1].Type, ResolveComponentTypeId<SchemaTag>());
    EXPECT_EQ(schema.Entries()[1].Name, "test.schema_tag");
    EXPECT_EQ(schema.Entries()[1].Size, 0u);
    EXPECT_EQ(schema.Entries()[1].Alignment, 1u);
    EXPECT_TRUE(schema.Entries()[1].IsTag);

    EXPECT_TRUE(schema.Contains(ResolveComponentTypeId<SchemaPosition>()));
    EXPECT_FALSE(schema.Contains(ResolveComponentTypeId<SchemaVelocity>()));
    EXPECT_EQ(schema.RemainingCapacity(), MaxComponents - 2u);
}

TEST(WorldComponentSchema, SealAndApplyRegistersExactIds)
{
    WorldComponentSchema schema;
    schema.Add<SchemaPosition>();
    schema.Add<SchemaVelocity>();
    schema.Add<SchemaTag>();
    schema.Seal();

    ASSERT_TRUE(schema.IsSealed());

    World world;
    schema.Apply(world);

    EXPECT_EQ(world.GetComponentId<SchemaPosition>(), 0u);
    EXPECT_EQ(world.GetComponentId<SchemaVelocity>(), 1u);
    EXPECT_EQ(world.GetComponentId<SchemaTag>(), 2u);

    const EntityId entity = world.CreateEntity();
    world.AddComponent<SchemaPosition>(entity, { 4.0f, 5.0f });
    world.AddComponent<SchemaTag>(entity);

    EXPECT_TRUE(world.HasComponent<SchemaPosition>(entity));
    EXPECT_TRUE(world.HasComponent<SchemaTag>(entity));
}

TEST(WorldComponentSchema, SameSchemaProducesSameIdsInIndependentWorlds)
{
    WorldComponentSchema schema;
    schema.Add<SchemaPosition>();
    schema.Add<SchemaVelocity>();
    schema.Seal();

    World first;
    World second;
    schema.Apply(first);
    schema.Apply(second);

    EXPECT_EQ(first.GetComponentId<SchemaPosition>(), second.GetComponentId<SchemaPosition>());
    EXPECT_EQ(first.GetComponentId<SchemaVelocity>(), second.GetComponentId<SchemaVelocity>());
}

TEST(WorldComponentSchema, MatchingRegisteredPrefixIsAccepted)
{
    WorldComponentSchema schema;
    schema.Add<SchemaPosition>();
    schema.Add<SchemaVelocity>();
    schema.Seal();

    World world;
    EXPECT_EQ(world.RegisterComponent<SchemaPosition>(), 0u);

    schema.Apply(world);

    EXPECT_EQ(world.GetComponentId<SchemaPosition>(), 0u);
    EXPECT_EQ(world.GetComponentId<SchemaVelocity>(), 1u);
}

TEST(WorldComponentSchema, WriteDefaultBytesWritesMemberInitializers)
{
    const WorldComponentSchema schema = SealedSchema();
    std::array<std::byte, sizeof(SchemaPosition)> buf{};
    ASSERT_TRUE(schema.WriteDefaultBytes(ResolveComponentTypeId<SchemaPosition>(), buf));

    SchemaPosition decoded{};
    decoded.X = 0.0f;
    decoded.Y = 0.0f;
    std::memcpy(&decoded, buf.data(), sizeof(SchemaPosition));
    EXPECT_FLOAT_EQ(decoded.X, 3.0f);
    EXPECT_FLOAT_EQ(decoded.Y, 4.0f);

    EXPECT_TRUE(schema.WriteDefaultBytes(ResolveComponentTypeId<SchemaTag>(), {}));
    EXPECT_FALSE(schema.WriteDefaultBytes(ResolveComponentTypeId<SchemaTag>(), buf));
    EXPECT_FALSE(schema.WriteDefaultBytes(MakeComponentTypeId("test.missing"), buf));
}

TEST(WorldComponentSchema, ImportInitializeAndRemoveRoundTripWithHooks)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    SchemaHookCounts::Added = 0;
    SchemaHookCounts::Removed = 0;

    const EntityId imported = world.CreateEntity();
    const SchemaHooked h{ 15 };
    EXPECT_TRUE(schema.ImportComponent(world, imported, ResolveComponentTypeId<SchemaHooked>(), BytesOf(h)));
    EXPECT_FALSE(schema.ImportComponent(world, imported, ResolveComponentTypeId<SchemaHooked>(), BytesOf(h)));
    EXPECT_TRUE(schema.ImportComponent(world, imported, ResolveComponentTypeId<SchemaTag>(), {}));
    EXPECT_EQ(SchemaHookCounts::Added, 1);
    EXPECT_EQ(std::as_const(world).TryGet<SchemaHooked>(imported)->Value, 15);

    EXPECT_TRUE(schema.RemoveComponent(world, imported, ResolveComponentTypeId<SchemaHooked>()));
    EXPECT_FALSE(schema.RemoveComponent(world, imported, ResolveComponentTypeId<SchemaHooked>()));
    EXPECT_EQ(SchemaHookCounts::Removed, 1);
    EXPECT_FALSE(world.HasComponent<SchemaHooked>(imported));

    ArchetypeSignature sig;
    sig.set(world.GetComponentId<SchemaHooked>());
    sig.set(world.GetComponentId<SchemaTag>());
    const EntityId prebuilt = world.CreateEntityWithSignature(sig);
    const SchemaHooked h2{ 27 };
    EXPECT_TRUE(schema.InitializeComponent(world, prebuilt, ResolveComponentTypeId<SchemaHooked>(), BytesOf(h2)));
    EXPECT_TRUE(schema.InitializeComponent(world, prebuilt, ResolveComponentTypeId<SchemaTag>(), {}));
    EXPECT_FALSE(schema.InitializeComponent(world, prebuilt, ResolveComponentTypeId<SchemaPosition>(),
                                            BytesOf(SchemaPosition{})));
    EXPECT_EQ(SchemaHookCounts::Added, 2);
    EXPECT_EQ(std::as_const(world).TryGet<SchemaHooked>(prebuilt)->Value, 27);
}

TEST(WorldComponentSchemaWrite, OverwritesAComponentThatIsAlreadyThere)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    const EntityId entity = world.CreateEntity();
    world.AddComponent<SchemaPosition>(entity, { 1.0f, 2.0f });

    const SchemaPosition incoming{ 7.0f, 8.0f };
    EXPECT_TRUE(schema.SetComponentBytes(
        world, entity, ResolveComponentTypeId<SchemaPosition>(), BytesOf(incoming)));

    const SchemaPosition* stored = std::as_const(world).TryGet<SchemaPosition>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_FLOAT_EQ(stored->X, 7.0f);
    EXPECT_FLOAT_EQ(stored->Y, 8.0f);
}

TEST(WorldComponentSchemaWrite, RefusesToAddAComponentThatIsMissing)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    const EntityId entity = world.CreateEntity();
    const SchemaPosition incoming{ 7.0f, 8.0f };

    EXPECT_FALSE(schema.SetComponentBytes(
        world, entity, ResolveComponentTypeId<SchemaPosition>(), BytesOf(incoming)));
    EXPECT_FALSE(world.HasComponent<SchemaPosition>(entity));
}

TEST(WorldComponentSchemaWrite, RefusesTheWrongNumberOfBytes)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    const EntityId entity = world.CreateEntity();
    world.AddComponent<SchemaPosition>(entity, { 1.0f, 2.0f });

    const float truncated = 5.0f;
    EXPECT_FALSE(schema.SetComponentBytes(
        world, entity, ResolveComponentTypeId<SchemaPosition>(), BytesOf(truncated)));

    const SchemaPosition* stored = std::as_const(world).TryGet<SchemaPosition>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_FLOAT_EQ(stored->X, 1.0f);
}

TEST(WorldComponentSchemaWrite, RefusesAnUnknownComponentType)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    const EntityId entity = world.CreateEntity();
    const SchemaPosition incoming{ 7.0f, 8.0f };
    EXPECT_FALSE(schema.SetComponentBytes(
        world, entity, MakeComponentTypeId("test.not_in_this_schema"), BytesOf(incoming)));
}

TEST(WorldComponentSchemaWrite, RunsLifecycleHooksAsAReplace)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    SchemaHookCounts::Added = 0;
    SchemaHookCounts::Removed = 0;

    const EntityId entity = world.CreateEntity();
    world.AddComponent<SchemaHooked>(entity, { 1 });
    ASSERT_EQ(SchemaHookCounts::Added, 1);

    const SchemaHooked incoming{ 99 };
    EXPECT_TRUE(schema.SetComponentBytes(
        world, entity, ResolveComponentTypeId<SchemaHooked>(), BytesOf(incoming)));

    EXPECT_EQ(std::as_const(world).TryGet<SchemaHooked>(entity)->Value, 99);
    EXPECT_EQ(SchemaHookCounts::Added, 2);
    EXPECT_EQ(SchemaHookCounts::Removed, 1);
}

TEST(WorldComponentSchemaWrite, PublishesTheWriteToChangeDetection)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    const EntityId entity = world.CreateEntity();
    world.AddComponent<SchemaPosition>(entity, { 1.0f, 2.0f });

    const std::uint32_t reference = world.CurrentFrame();
    world.AdvanceFrame();

    const SchemaPosition incoming{ 7.0f, 8.0f };
    ASSERT_TRUE(schema.SetComponentBytes(
        world, entity, ResolveComponentTypeId<SchemaPosition>(), BytesOf(incoming)));

    Query<Changed<SchemaPosition>> changed(world);
    int seen = 0;
    changed.ForEachChunk([&](auto& view) { seen += static_cast<int>(view.Count()); }, reference);
    EXPECT_EQ(seen, 1);
}

TEST(WorldComponentSchemaWrite, ATagIsWritableOnlyAsANoOp)
{
    const WorldComponentSchema schema = SealedSchema();
    World world;
    schema.Apply(world);

    const EntityId entity = world.CreateEntity();
    const ComponentTypeId tag = ResolveComponentTypeId<SchemaTag>();

    EXPECT_FALSE(schema.SetComponentBytes(world, entity, tag, {}));

    world.AddComponent<SchemaTag>(entity);
    EXPECT_TRUE(schema.SetComponentBytes(world, entity, tag, {}));

    const SchemaPosition stray{};
    EXPECT_FALSE(schema.SetComponentBytes(world, entity, tag, BytesOf(stray)));
}

#ifndef NDEBUG
TEST(WorldComponentSchema, ApplyingBeforeSealAsserts)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Add<SchemaPosition>();
            World world;
            schema.Apply(world);
        },
        "sealed WorldComponentSchema");
}

TEST(WorldComponentSchema, AddingAfterSealAsserts)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Add<SchemaPosition>();
            schema.Seal();
            (void)schema.Add<SchemaVelocity>();
        },
        "after WorldComponentSchema::Seal");
}

TEST(WorldComponentSchema, DivergentRegistrationOrderAsserts)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Add<SchemaPosition>();
            schema.Add<SchemaVelocity>();
            schema.Seal();

            World world;
            world.RegisterComponent<SchemaVelocity>();
            schema.Apply(world);
        },
        "registration order differs");
}

TEST(WorldComponentSchema, ApplyingAfterEntityCreationAsserts)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Add<SchemaPosition>();
            schema.Seal();

            World world;
            world.CreateEntity();
            schema.Apply(world);
        },
        "registration after entity creation");
}

TEST(WorldComponentSchema, StableIdentityWithDifferentLayoutAsserts)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Add<SchemaCollisionA>();
            (void)schema.Add<SchemaCollisionB>();
        },
        "ComponentTypeId collision");
}

TEST(WorldComponentSchema, DoubleSealAsserts)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Seal();
            schema.Seal();
        },
        "already sealed");
}

TEST(WorldComponentSchema, MutualDerivedCycleAssertsAtSeal)
{
    EXPECT_DEATH(
        {
            WorldComponentSchema schema;
            schema.Add<SchemaCycleA>();
            schema.Add<SchemaCycleB>();
            schema.Seal();
        },
        "DerivedComponents closure includes itself");
}
#endif
