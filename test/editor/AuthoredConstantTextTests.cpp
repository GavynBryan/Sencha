#include "vocabulary/AuthoredConstantText.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace
{
std::string StartingNumber(std::optional<double> minimum, std::optional<double> maximum)
{
    DataFieldSchema field;
    field.Kind = DataFieldKind::Float;
    field.Numeric.Minimum = minimum;
    field.Numeric.Maximum = maximum;
    return AuthoredConstantText(DefaultAuthoredConstant(field));
}

std::string StartingVector(std::string widget, std::uint32_t length)
{
    DataFieldSchema field;
    field.Kind = DataFieldKind::Vector;
    field.VectorLength = length;
    field.Editor.Widget = std::move(widget);
    return AuthoredConstantText(DefaultAuthoredConstant(field));
}
} // namespace

TEST(AuthoredConstantText, ANewNumberStartsAsNearZeroAsItsLimitsAllow)
{
    EXPECT_EQ(StartingNumber(std::nullopt, std::nullopt), "0");
    EXPECT_EQ(StartingNumber(-2.0, 5.0), "0");
    EXPECT_EQ(StartingNumber(1.0, std::nullopt), "1");
    EXPECT_EQ(StartingNumber(std::nullopt, -3.0), "-3");
}

TEST(AuthoredConstantText, ANewVectorHasAsManyPartsAsItsFieldAndStartsUsable)
{
    EXPECT_EQ(StartingVector("", 2), "0, 0");
    EXPECT_EQ(StartingVector("", 4), "0, 0, 0, 0");
    EXPECT_EQ(StartingVector("direction", 3), "0, 0, 1");
    EXPECT_EQ(StartingVector("color", 3), "1, 1, 1");
}
