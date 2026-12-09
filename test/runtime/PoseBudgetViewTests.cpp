#include <render/SkinnedPoseSelection.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
SkinnedPoseCandidate Candidate(std::uint32_t entity, float depth, bool neverPosed, bool linkedOnly)
{
    return SkinnedPoseCandidate{ .Key = RenderEntityKey{ .Entity = EntityId{ entity, 1 } },
                                 .CameraDepth = depth,
                                 .JointCount = 4,
                                 .FramesWaited = 1,
                                 .NeverPosed = neverPosed,
                                 .LinkedOnly = linkedOnly };
}
} // namespace

// A crowd first seen through a link is never posed, and never-posed instances are
// served first; the main view's instances still come ahead of every one of them.
TEST(PoseBudgetByView, LinkedOnlyInstancesComeAfterEveryMainViewInstance)
{
    const std::vector<SkinnedPoseCandidate> candidates{
        Candidate(1, 2.0f, true, true),
        Candidate(2, 3.0f, true, true),
        Candidate(3, 30.0f, false, false),
        Candidate(4, 40.0f, false, false),
    };
    std::vector<std::uint32_t> chosen;
    SelectSkinnedPoses(candidates, SkinnedPoseBudget{ .Dispatches = 2, .PaletteBytes = 1u << 20 }, chosen);
    ASSERT_EQ(chosen.size(), 2u);
    EXPECT_FALSE(candidates[chosen[0]].LinkedOnly);
    EXPECT_FALSE(candidates[chosen[1]].LinkedOnly);

    SelectSkinnedPoses(candidates, SkinnedPoseBudget{ .Dispatches = 3, .PaletteBytes = 1u << 20 }, chosen);
    ASSERT_EQ(chosen.size(), 3u);
    EXPECT_EQ(candidates[chosen[2]].Key.Entity.Index, 1u) << "then the nearest linked-only one";
}
