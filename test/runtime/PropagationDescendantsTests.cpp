// The propagation order answers which entries hang below an unparented root, so a
// caller with a few roots reads their descendants and nothing else in the World.

#include <ecs/World.h>
#include <world/transform/PropagationOrderCache.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformPropagation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
struct Hierarchy
{
    World Entities;

    Hierarchy()
    {
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<Parent>();
    }

    EntityId Root()
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent(entity, LocalTransform{});
        Entities.AddComponent(entity, WorldTransform{});
        return entity;
    }

    EntityId Child(EntityId parent)
    {
        const EntityId entity = Root();
        Entities.AddComponent(entity, Parent{ parent });
        return entity;
    }

    // The edit is seen by the sweep that follows a frame advance.
    void Settle()
    {
        Entities.AdvanceFrame();
        PropagateTransforms(Entities);
    }

    std::vector<EntityId> Below(EntityId root)
    {
        const PropagationOrderCache& order = Entities.GetResource<PropagationOrderCache>();
        std::vector<std::uint32_t> indices;
        order.AppendDescendantsOfRoot(root, indices);
        std::vector<EntityId> found;
        for (const std::uint32_t index : indices)
            found.push_back(order.GetOrder()[index].Child);
        return found;
    }
};

bool Holds(const std::vector<EntityId>& entities, EntityId entity)
{
    return std::ranges::find(entities, entity) != entities.end();
}

std::size_t PositionOf(const std::vector<EntityId>& entities, EntityId entity)
{
    return static_cast<std::size_t>(std::ranges::find(entities, entity) - entities.begin());
}
} // namespace

TEST(PropagationDescendants, TheChildrenOfAnUnparentedRootAreFoundThoughTheRootIsNotInTheOrder)
{
    Hierarchy scene;
    const EntityId root = scene.Root();
    const EntityId first = scene.Child(root);
    const EntityId second = scene.Child(root);
    PropagateTransforms(scene.Entities);

    const std::vector<EntityId> below = scene.Below(root);
    ASSERT_EQ(below.size(), 2u);
    EXPECT_TRUE(Holds(below, first));
    EXPECT_TRUE(Holds(below, second));
}

TEST(PropagationDescendants, ANestedChildFollowsItsParentAndEveryDepthIsReached)
{
    Hierarchy scene;
    const EntityId root = scene.Root();
    const EntityId arm = scene.Child(root);
    const EntityId head = scene.Child(root);
    const EntityId hand = scene.Child(arm);
    const EntityId finger = scene.Child(hand);
    PropagateTransforms(scene.Entities);

    const std::vector<EntityId> below = scene.Below(root);
    ASSERT_EQ(below.size(), 4u);
    EXPECT_LT(PositionOf(below, arm), PositionOf(below, hand));
    EXPECT_LT(PositionOf(below, hand), PositionOf(below, finger));
    EXPECT_TRUE(Holds(below, head));
}

TEST(PropagationDescendants, ADeepChainIsReachedWhole)
{
    Hierarchy scene;
    const EntityId root = scene.Root();
    EntityId tip = root;
    for (int depth = 0; depth < 500; ++depth)
        tip = scene.Child(tip);
    PropagateTransforms(scene.Entities);

    const std::vector<EntityId> below = scene.Below(root);
    ASSERT_EQ(below.size(), 500u);
    EXPECT_EQ(below.back(), tip);
}

TEST(PropagationDescendants, TheResultIsTheSameEveryTimeAskedAndAppendsToWhatIsThere)
{
    Hierarchy scene;
    const EntityId root = scene.Root();
    for (int child = 0; child < 5; ++child)
        scene.Child(root);
    PropagateTransforms(scene.Entities);

    const PropagationOrderCache& order = scene.Entities.GetResource<PropagationOrderCache>();
    std::vector<std::uint32_t> once;
    std::vector<std::uint32_t> twice{ 99u };
    order.AppendDescendantsOfRoot(root, once);
    order.AppendDescendantsOfRoot(root, twice);
    ASSERT_EQ(twice.size(), once.size() + 1);
    EXPECT_EQ(twice.front(), 99u);
    EXPECT_TRUE(std::equal(once.begin(), once.end(), twice.begin() + 1));
}

TEST(PropagationDescendants, OtherRootsHierarchiesAreNotReturned)
{
    Hierarchy scene;
    const EntityId near = scene.Root();
    const EntityId mine = scene.Child(near);
    const EntityId far = scene.Root();
    const EntityId theirs = scene.Child(far);
    scene.Child(theirs);
    PropagateTransforms(scene.Entities);

    const std::vector<EntityId> below = scene.Below(near);
    ASSERT_EQ(below.size(), 1u);
    EXPECT_EQ(below[0], mine);
}

TEST(PropagationDescendants, ARootWithNoChildrenAndAnEntityThatIsNoParentAppendNothing)
{
    Hierarchy scene;
    const EntityId alone = scene.Root();
    scene.Child(scene.Root());
    PropagateTransforms(scene.Entities);

    EXPECT_TRUE(scene.Below(alone).empty());
    EXPECT_TRUE(scene.Below(EntityId{}).empty());
}

TEST(PropagationDescendants, AChildMovedToAnotherRootBetweenSweepsIsFoundUnderTheNewOne)
{
    Hierarchy scene;
    const EntityId from = scene.Root();
    const EntityId to = scene.Root();
    const EntityId child = scene.Child(from);
    PropagateTransforms(scene.Entities);
    ASSERT_TRUE(Holds(scene.Below(from), child));

    scene.Entities.AdvanceFrame();
    scene.Entities.TryGet<Parent>(child)->Entity = to;
    PropagateTransforms(scene.Entities);

    EXPECT_FALSE(Holds(scene.Below(from), child));
    EXPECT_TRUE(Holds(scene.Below(to), child));
}

TEST(PropagationDescendants, ADespawnedChildIsGoneAfterTheNextSweep)
{
    Hierarchy scene;
    const EntityId root = scene.Root();
    const EntityId stays = scene.Child(root);
    const EntityId goes = scene.Child(root);
    scene.Child(goes);
    PropagateTransforms(scene.Entities);
    ASSERT_EQ(scene.Below(root).size(), 3u);

    scene.Entities.DestroyEntity(goes);
    scene.Settle();

    const std::vector<EntityId> below = scene.Below(root);
    EXPECT_TRUE(Holds(below, stays));
    EXPECT_FALSE(Holds(below, goes));
}

TEST(PropagationDescendants, AParentCycleStaysOutOfEveryRootsDescendants)
{
    Hierarchy scene;
    const EntityId root = scene.Root();
    const EntityId stays = scene.Child(root);
    const EntityId first = scene.Child(root);
    const EntityId second = scene.Child(first);
    PropagateTransforms(scene.Entities);

    scene.Entities.AdvanceFrame();
    scene.Entities.TryGet<Parent>(first)->Entity = second;
    PropagateTransforms(scene.Entities);

    const std::vector<EntityId> below = scene.Below(root);
    ASSERT_EQ(below.size(), 1u);
    EXPECT_EQ(below[0], stays);
}
