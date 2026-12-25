// The nearest entity up a hierarchy, itself included, that a caller will take.

#include <world/transform/NearestAbove.h>

#include <gtest/gtest.h>

TEST(NearestAtOrAbove, IsTheEntityItselfThenEachThingItHangsFromAndNoneWhereTheChainBreaks)
{
    World world;
    world.RegisterComponent<Parent>();
    const EntityId top = world.CreateEntity();
    const EntityId middle = world.CreateEntity();
    const EntityId bottom = world.CreateEntity();
    world.AddComponent(middle, Parent{ top });
    world.AddComponent(bottom, Parent{ middle });

    const auto isNot = [](EntityId refused) { return [refused](EntityId at) { return at != refused; }; };
    const auto is = [](EntityId wanted) { return [wanted](EntityId at) { return at == wanted; }; };
    EXPECT_EQ(NearestAtOrAbove(world, bottom, is(bottom)), bottom);
    EXPECT_EQ(NearestAtOrAbove(world, bottom, isNot(bottom)), middle);
    EXPECT_EQ(NearestAtOrAbove(world, bottom, is(top)), top);
    EXPECT_FALSE(NearestAtOrAbove(world, top, is(bottom)).IsValid());

    world.DestroyEntity(middle);
    EXPECT_FALSE(NearestAtOrAbove(world, bottom, is(top)).IsValid());
    EXPECT_FALSE(NearestAtOrAbove(world, middle, is(middle)).IsValid());
}
