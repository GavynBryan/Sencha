#include <ecs/Ecs.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

template <int N>
struct WideComponent
{
    int Value = N;
};

namespace
{
template <int N>
constexpr std::array<char, 13> WideName()
{
    std::array<char, 13> name{ 't', 'e', 's', 't', '.', 'w', 'i', 'd', 'e', '_', '0', '0', '0' };
    name[10] = static_cast<char>('0' + N / 100);
    name[11] = static_cast<char>('0' + (N / 10) % 10);
    name[12] = static_cast<char>('0' + N % 10);
    return name;
}
} // namespace

template <int N>
struct ComponentTypeKey<WideComponent<N>>
{
    static constexpr std::array<char, 13> Storage = WideName<N>();
    static constexpr std::string_view Name{ Storage.data(), Storage.size() };
    static constexpr ComponentTypeId Id = MakeComponentTypeId(Name);
};

namespace
{
template <int... N>
void RegisterWide(World& world, std::integer_sequence<int, N...>)
{
    (world.RegisterComponent<WideComponent<N>>(), ...);
}
} // namespace

TEST(WideSignature, All256ComponentSlotsWorkAcrossEveryBitsetWord)
{
    World world;
    RegisterWide(world, std::make_integer_sequence<int, static_cast<int>(MaxComponents)>{});
    ASSERT_EQ(world.RegisteredComponentCount(), MaxComponents);

    const EntityId high = world.CreateEntity();
    world.AddComponent(high, WideComponent<255>{});

    const EntityId spanning = world.CreateEntity();
    world.AddComponent(spanning, WideComponent<0>{});
    world.AddComponent(spanning, WideComponent<64>{});
    world.AddComponent(spanning, WideComponent<128>{});
    world.AddComponent(spanning, WideComponent<192>{});
    world.AddComponent(spanning, WideComponent<255>{});

    EXPECT_EQ(std::as_const(world).TryGet<WideComponent<255>>(high)->Value, 255);
    EXPECT_EQ(std::as_const(world).TryGet<WideComponent<64>>(spanning)->Value, 64);
    EXPECT_EQ(std::as_const(world).TryGet<WideComponent<128>>(spanning)->Value, 128);
    EXPECT_EQ(std::as_const(world).TryGet<WideComponent<192>>(spanning)->Value, 192);
    EXPECT_EQ(std::as_const(world).TryGet<WideComponent<255>>(spanning)->Value, 255);

    int matched = 0;
    Query<Read<WideComponent<255>>> query(world);
    query.ForEachChunk([&](auto& view) { matched += static_cast<int>(view.Count()); });
    EXPECT_EQ(matched, 2);

    world.RemoveComponent<WideComponent<128>>(spanning);
    EXPECT_EQ(std::as_const(world).TryGet<WideComponent<128>>(spanning), nullptr);
    EXPECT_NE(std::as_const(world).TryGet<WideComponent<192>>(spanning), nullptr);
}

#ifndef NDEBUG
TEST(WideSignatureDeath, RegisteringPastMaxComponentsAsserts)
{
    EXPECT_DEATH(
        {
            World world;
            RegisterWide(world, std::make_integer_sequence<int, static_cast<int>(MaxComponents)>{});
            world.RegisterComponent<WideComponent<256>>();
        },
        "Component budget");
}
#endif
