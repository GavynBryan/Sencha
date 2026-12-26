#include "workspaces/SelectionRevision.h"
#include "workspaces/facets/SelectionFacet.h"

#include <gtest/gtest.h>

// Whether a card is still about what it was, which is what keeps a drag on it alive.

TEST(SelectionRevision, IsOneNumberForEachThingSelected)
{
    SelectionRevision subjects;
    const std::uint64_t first = subjects.Of("dash#ops{lunge}");
    EXPECT_NE(first, 0u) << "which would tell it by its title";
    EXPECT_EQ(subjects.Of("dash#ops{lunge}"), first);
    const std::uint64_t second = subjects.Of("leap#ops{lunge}");
    EXPECT_NE(second, first);
    EXPECT_NE(subjects.Of("dash#ops{lunge}"), second);
}

TEST(SelectionRevision, ATitleThatChangesWithWhatItDescribesIsStillTheSameSelection)
{
    const WorkspaceSelectionFacet dragged{ .Title = "Wait 1.1 s", .Revision = 4 };
    EXPECT_TRUE(IsSameSelection(dragged, 4, "Wait 1 s"));
    EXPECT_FALSE(IsSameSelection(dragged, 3, "Wait 1.1 s"));
    const WorkspaceSelectionFacet told{ .Title = "dash.sdata" };
    EXPECT_TRUE(IsSameSelection(told, 0, "dash.sdata"));
    EXPECT_FALSE(IsSameSelection(told, 0, "leap.sdata"));
}
