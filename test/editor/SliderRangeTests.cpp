#include "data/SliderRange.h"

#include <authored/AuthoredValueTraits.h>

#include <gtest/gtest.h>

TEST(SliderRange, IsTheAuthorsWhenBothEndsAreGiven)
{
    const SliderRange range = SliderRangeOf({ .Minimum = 1.0, .Maximum = 64.0, .Step = {} });
    EXPECT_EQ(range.Min, 1.0);
    EXPECT_EQ(range.Max, 64.0);
}

TEST(SliderRange, IsNoneWithAnEndMissing)
{
    const SliderRange range = SliderRangeOf({ .Minimum = 3.0, .Maximum = {}, .Step = {} });
    EXPECT_LT(range.Max, range.Min);
}

TEST(SliderRange, IsNoneForAWholeNumberWithOnlyItsTypesLimits)
{
    DataFieldSchema count;
    AuthoredValueTraits<std::int32_t>::Describe(count);
    ASSERT_TRUE(count.Numeric.Maximum.has_value());
    const SliderRange whole = SliderRangeOf(count.Numeric);
    EXPECT_LT(whole.Max, whole.Min);

    count.Numeric.Minimum = 0.0;
    const SliderRange fromNought = SliderRangeOf(count.Numeric);
    EXPECT_LT(fromNought.Max, fromNought.Min);
}
