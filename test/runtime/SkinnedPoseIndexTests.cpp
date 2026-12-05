#include <render/SkinnedPoseFrameData.h>

#include <gtest/gtest.h>

namespace
{
RenderEntityKey KeyOf(std::uint32_t entity)
{
    return RenderEntityKey{ .Entity = EntityId{ entity, 1 } };
}
} // namespace

// An entity both the main view and a linked view extract is posed once: the
// later view finds the earlier view's slot by key.
TEST(SkinnedPoseIndex, ALaterViewFindsTheSlotAnEarlierViewRegistered)
{
    SkinnedPoseFrameData poses;
    const std::uint32_t seenByMain = poses.AppendInstance(SkinnedMeshHandle{}, KeyOf(7), 4);
    const std::uint32_t alsoMain = poses.AppendInstance(SkinnedMeshHandle{}, KeyOf(3), 4);
    EXPECT_EQ(poses.FindInstance(KeyOf(7)), UINT32_MAX) << "nothing is found before the index is built";

    poses.IndexInstances();
    EXPECT_EQ(poses.FindInstance(KeyOf(7)), seenByMain);
    EXPECT_EQ(poses.FindInstance(KeyOf(3)), alsoMain);
    EXPECT_EQ(poses.FindInstance(KeyOf(9)), UINT32_MAX);

    const std::uint32_t linkedOnly = poses.AppendInstance(SkinnedMeshHandle{}, KeyOf(9), 4);
    poses.IndexInstances();
    EXPECT_EQ(poses.FindInstance(KeyOf(9)), linkedOnly);
    EXPECT_EQ(poses.Instances.size(), 3u);

    poses.Reset();
    EXPECT_EQ(poses.FindInstance(KeyOf(7)), UINT32_MAX);
}
