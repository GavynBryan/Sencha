#include "LifecycleBlindUnit.h"

#include <ecs/CommandBuffer.h>
#include <ecs/Ecs.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
int g_BlindAdds    = 0;
int g_BlindRemoves = 0;
std::vector<int> g_BlindAddedValues;
} // namespace

template <>
struct ComponentTraits<BlindHooked>
{
    static void OnAdd(BlindHooked& component, World&, EntityId)
    {
        ++g_BlindAdds;
        g_BlindAddedValues.push_back(component.Value);
    }

    static void OnRemove(const BlindHooked&, World&, EntityId)
    {
        ++g_BlindRemoves;
    }
};

namespace
{
class RegisteredLifecycleTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        g_BlindAdds = 0;
        g_BlindRemoves = 0;
        g_BlindAddedValues.clear();
        world.RegisterComponent<BlindHooked>();
    }

    World world;
};
} // namespace

TEST_F(RegisteredLifecycleTest, TypedAddFromABlindUnitFiresTheRegisteredHook)
{
    const EntityId entity = world.CreateEntity();
    AddBlindHookedFromBlindUnit(world, entity, 7);

    EXPECT_EQ(g_BlindAdds, 1);
    ASSERT_EQ(g_BlindAddedValues.size(), 1u);
    EXPECT_EQ(g_BlindAddedValues[0], 7);
}

TEST_F(RegisteredLifecycleTest, TypedRemoveFromABlindUnitFiresTheRegisteredHook)
{
    const EntityId entity = world.CreateEntity();
    AddBlindHookedFromBlindUnit(world, entity, 3);
    RemoveBlindHookedFromBlindUnit(world, entity);

    EXPECT_EQ(g_BlindRemoves, 1);
}

TEST_F(RegisteredLifecycleTest, ReplaceFromABlindUnitFiresAddAndRemoveHooks)
{
    const EntityId entity = world.CreateEntity();
    AddBlindHookedFromBlindUnit(world, entity, 4);
    ASSERT_TRUE(ReplaceBlindHookedFromBlindUnit(world, entity, 8));

    EXPECT_EQ(g_BlindAdds, 2);
    EXPECT_EQ(g_BlindRemoves, 1);
    EXPECT_EQ(g_BlindAddedValues, (std::vector<int>{ 4, 8 }));
}

TEST_F(RegisteredLifecycleTest, CommandBufferAddFromABlindUnitFiresTheRegisteredHook)
{
    const EntityId entity = world.CreateEntity();
    AddBlindHookedViaCommandBufferFromBlindUnit(world, entity, 11);

    EXPECT_EQ(g_BlindAdds, 1);
    ASSERT_EQ(g_BlindAddedValues.size(), 1u);
    EXPECT_EQ(g_BlindAddedValues[0], 11);
}

TEST_F(RegisteredLifecycleTest, CommandBufferRemoveFromABlindUnitFiresTheRegisteredHook)
{
    const EntityId entity = world.CreateEntity();
    AddBlindHookedFromBlindUnit(world, entity, 5);
    RemoveBlindHookedViaCommandBufferFromBlindUnit(world, entity);

    EXPECT_EQ(g_BlindRemoves, 1);
}

TEST_F(RegisteredLifecycleTest, ABufferedRunOfHookedAddsFiresEveryHook)
{
    std::vector<EntityId> entities;
    for (int i = 0; i < 4; ++i)
        entities.push_back(world.CreateEntity());

    AddBlindHookedRunViaCommandBufferFromBlindUnit(world, entities);

    EXPECT_EQ(g_BlindAdds, 4);
    EXPECT_EQ(g_BlindAddedValues, (std::vector<int>{ 0, 1, 2, 3 }));
}

TEST_F(RegisteredLifecycleTest, ABufferedRunOfHookedRemovesFiresEveryHook)
{
    std::vector<EntityId> entities;
    for (int i = 0; i < 4; ++i)
    {
        entities.push_back(world.CreateEntity());
        AddBlindHookedFromBlindUnit(world, entities.back(), i);
    }

    RemoveBlindHookedRunViaCommandBufferFromBlindUnit(world, entities);

    EXPECT_EQ(g_BlindRemoves, 4);
}

TEST_F(RegisteredLifecycleTest, InitializeFromABlindUnitFiresTheRegisteredHook)
{
    ArchetypeSignature signature;
    signature.set(world.GetComponentId<BlindHooked>());
    const EntityId entity = world.CreateEntityWithSignature(signature);

    InitializeBlindHookedFromBlindUnit(world, entity, 9);

    EXPECT_EQ(g_BlindAdds, 1);
    ASSERT_EQ(g_BlindAddedValues.size(), 1u);
    EXPECT_EQ(g_BlindAddedValues[0], 9);
}

TEST_F(RegisteredLifecycleTest, TheTypeErasedAddFiresTheRegisteredHook)
{
    const EntityId entity = world.CreateEntity();
    const BlindHooked value{ 21 };
    const ComponentMeta* meta = world.GetMeta(world.GetComponentId<BlindHooked>());
    ASSERT_NE(meta, nullptr);

    world.AddComponentRaw(entity, meta->Id, &value, meta->Size, meta->Alignment);

    EXPECT_EQ(g_BlindAdds, 1);
    ASSERT_EQ(g_BlindAddedValues.size(), 1u);
    EXPECT_EQ(g_BlindAddedValues[0], 21);

    world.RemoveComponentRaw(entity, meta->Id);
    EXPECT_EQ(g_BlindRemoves, 1);
}
