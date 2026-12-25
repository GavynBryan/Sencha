// Words marked on a picture stay readable: of two that would lie over each other only the later shows.

#include "presenters/ContentPicture.h"

#include <gtest/gtest.h>

TEST(PictureLabels, OfTwoOverEachOtherTheLaterShows)
{
    const PictureLabel under{ .At = { 100.0f, 100.0f }, .Text = "The left foot" };
    const PictureLabel over{ .At = { 120.0f, 105.0f }, .Text = "The right foot" };
    const PictureLabel below{ .At = { 100.0f, 180.0f }, .Text = "The shin" };
    EXPECT_EQ(LabelsApart(std::vector{ under, below, over }), (std::vector{ below, over }));
}

TEST(PictureLabels, OnesSideBySideAllShowInTheOrderTheyCame)
{
    const std::vector<PictureLabel> beside{ { .At = { 0.0f, 0.0f }, .Text = "20\xC2\xB0" },
                                            { .At = { 90.0f, 0.0f }, .Text = "30\xC2\xB0", .Warns = true },
                                            { .At = { 0.0f, 40.0f }, .Text = "a long way under both of them" } };
    EXPECT_EQ(LabelsApart(beside), beside);
}
