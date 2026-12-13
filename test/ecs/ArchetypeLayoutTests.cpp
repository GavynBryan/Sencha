#include <ecs/World.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace
{
struct OneByte
{
    char Value = 0;
};

struct WideA
{
    std::int64_t Value = 0;
};

struct SevenBytes
{
    char Value[7] = {};
};

struct WideB
{
    std::int64_t Value = 0;
};

struct alignas(16) Align16
{
    float Data[4] = {};
};

struct alignas(32) Align32
{
    float Data[8] = {};
};

struct alignas(64) Align64
{
    float Data[16] = {};
};

struct TooWide
{
    char Value[ChunkSizeBytes] = {};
};

struct NearlyFull
{
    char Value[ChunkSizeBytes - 8] = {};
};

struct EightMoreBytes
{
    std::int64_t Value = 0;
};
} // namespace

SENCHA_DECLARE_COMPONENT_TYPE(OneByte, "test.layout.one_byte");
SENCHA_DECLARE_COMPONENT_TYPE(WideA, "test.layout.wide_a");
SENCHA_DECLARE_COMPONENT_TYPE(SevenBytes, "test.layout.seven_bytes");
SENCHA_DECLARE_COMPONENT_TYPE(WideB, "test.layout.wide_b");
SENCHA_DECLARE_COMPONENT_TYPE(Align16, "test.layout.align16");
SENCHA_DECLARE_COMPONENT_TYPE(Align32, "test.layout.align32");
SENCHA_DECLARE_COMPONENT_TYPE(Align64, "test.layout.align64");
SENCHA_DECLARE_COMPONENT_TYPE(TooWide, "test.layout.too_wide");
SENCHA_DECLARE_COMPONENT_TYPE(NearlyFull, "test.layout.nearly_full");
SENCHA_DECLARE_COMPONENT_TYPE(EightMoreBytes, "test.layout.eight_more");

TEST(ArchetypeLayout, PaddingBetweenColumnsIsCountedWhenSizingAChunk)
{
    World world;
    world.RegisterComponent<OneByte>();
    world.RegisterComponent<WideA>();
    world.RegisterComponent<SevenBytes>();
    world.RegisterComponent<WideB>();

    std::vector<EntityId> entities;
    for (int i = 0; i < 1200; ++i)
    {
        const EntityId entity = world.CreateEntity();
        world.AddComponent<OneByte>(entity, OneByte{ static_cast<char>(i) });
        world.AddComponent<WideA>(entity, WideA{ i * 3 });
        world.AddComponent<SevenBytes>(entity, SevenBytes{ { static_cast<char>(i), 0, 0, 0, 0, 0, static_cast<char>(i + 1) } });
        world.AddComponent<WideB>(entity, WideB{ -i });
        entities.push_back(entity);
    }
    for (int i = 0; i < 1200; ++i)
    {
        const EntityId entity = entities[static_cast<std::size_t>(i)];
        EXPECT_EQ(world.TryGet<OneByte>(entity)->Value, static_cast<char>(i));
        EXPECT_EQ(world.TryGet<WideA>(entity)->Value, i * 3);
        EXPECT_EQ(world.TryGet<SevenBytes>(entity)->Value[6], static_cast<char>(i + 1));
        EXPECT_EQ(world.TryGet<WideB>(entity)->Value, -i);
    }
}

TEST(ArchetypeLayout, OverAlignedColumnsRespect16_32_And64ByteAlignment)
{
    World world;
    world.RegisterComponent<OneByte>();
    world.RegisterComponent<Align16>();
    world.RegisterComponent<Align32>();
    world.RegisterComponent<Align64>();

    std::vector<EntityId> entities;
    for (int i = 0; i < 200; ++i)
    {
        const EntityId e = world.CreateEntity();
        world.AddComponent<OneByte>(e, OneByte{ static_cast<char>(i) });
        world.AddComponent<Align16>(e, Align16{ { static_cast<float>(i), 0.f, 0.f, 0.f } });
        world.AddComponent<Align32>(e, Align32{ { static_cast<float>(i * 2) } });
        world.AddComponent<Align64>(e, Align64{ { static_cast<float>(i * 3) } });
        entities.push_back(e);
    }

    for (int i = 0; i < 200; ++i)
    {
        const EntityId e = entities[static_cast<std::size_t>(i)];
        const Align16* a16 = std::as_const(world).TryGet<Align16>(e);
        const Align32* a32 = std::as_const(world).TryGet<Align32>(e);
        const Align64* a64 = std::as_const(world).TryGet<Align64>(e);
        ASSERT_NE(a16, nullptr);
        ASSERT_NE(a32, nullptr);
        ASSERT_NE(a64, nullptr);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(a16) % alignof(Align16), 0u);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(a32) % alignof(Align32), 0u);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(a64) % alignof(Align64), 0u);
        EXPECT_FLOAT_EQ(a16->Data[0], static_cast<float>(i));
        EXPECT_FLOAT_EQ(a32->Data[0], static_cast<float>(i * 2));
        EXPECT_FLOAT_EQ(a64->Data[0], static_cast<float>(i * 3));
    }
}

TEST(ArchetypeLayoutDeath, ARowLargerThanAChunkDiesNamingItsComponents)
{
    EXPECT_DEATH(
        {
            World world;
            world.RegisterComponent<TooWide>();
            world.AddComponent<TooWide>(world.CreateEntity());
        },
        "test\\.layout\\.too_wide");
}

TEST(ArchetypeLayoutDeath, PaddingAndTheEntityIdCountTowardTheRow)
{
    EXPECT_DEATH(
        {
            World world;
            world.RegisterComponent<NearlyFull>();
            world.RegisterComponent<EightMoreBytes>();
            const EntityId entity = world.CreateEntity();
            world.AddComponent<NearlyFull>(entity);
            world.AddComponent<EightMoreBytes>(entity);
        },
        "more than one");
}

TEST(ArchetypeLayout, TheLargestRowThatFitsIsAccepted)
{
    World world;
    world.RegisterComponent<NearlyFull>();
    const EntityId entity = world.CreateEntity();
    world.AddComponent<NearlyFull>(entity);
    EXPECT_TRUE(world.HasComponent<NearlyFull>(entity));
}
