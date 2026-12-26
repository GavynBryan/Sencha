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

TEST(PictureLabels, OneThatWouldRunUnderTheCardEndsAtItsPoint)
{
    const Rect2d clear(0.0f, 0.0f, 600.0f, 400.0f);
    const PictureLabel fits{ .At = { 100.0f, 100.0f }, .Text = "The shin" };
    const PictureLabel runsUnder{ .At = { 500.0f, 200.0f }, .Text = "Keep the left and right shin, and what joins them" };
    const PictureLabel longerThanEither{ .At = { 300.0f, 300.0f }, .Text = std::string(80, 'a') };
    const std::vector<PictureLabel> placed = LabelsWithin({ fits, runsUnder, longerThanEither }, clear);
    EXPECT_EQ(placed[0], fits);
    EXPECT_LT(placed[1].At.X, 200.0f);
    EXPECT_GT(placed[1].At.X, 100.0f);
    EXPECT_NEAR(placed[2].At.X, 0.0f, 20.0f);
}

TEST(PictureLabels, OneMeasuresWhatItsLettersTakeOnScreen)
{
    // 49 letters, 343 pixels as they are drawn, in a room of 360 with the 22 a label has around it and beside its point.
    const PictureLabel label{ .At = { 0.0f, 50.0f }, .Text = "Keep the left and right shin, and what joins them" };
    EXPECT_NE(LabelsWithin({ label }, Rect2d(0.0f, 0.0f, 360.0f, 100.0f)).front().At.X, 0.0f);
    EXPECT_EQ(LabelsWithin({ label }, Rect2d(0.0f, 0.0f, 366.0f, 100.0f)).front().At.X, 0.0f);
}

TEST(PictureLabels, OnesSideBySideAllShowInTheOrderTheyCame)
{
    const std::vector<PictureLabel> beside{ { .At = { 0.0f, 0.0f }, .Text = "20\xC2\xB0" },
                                            { .At = { 90.0f, 0.0f }, .Text = "30\xC2\xB0", .Warns = true },
                                            { .At = { 0.0f, 40.0f }, .Text = "a long way under both of them" } };
    EXPECT_EQ(LabelsApart(beside), beside);
}
