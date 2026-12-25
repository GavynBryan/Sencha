#include "presenters/PlotLine.h"
#include "ui/DocumentLengths.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

TEST(PlotLine, RunsThroughEverySampleBetweenTheLowestAndTheHighest)
{
    const std::vector<TimelineSample> samples = { { 0.0, 0.0 }, { 5.0, 3.0 }, { 10.0, -1.0 } };
    const std::vector<Vec2d> line = PlotLine(samples, 0.0, 10.0);
    ASSERT_EQ(line.size(), 3u);
    EXPECT_EQ(LinePoints(line), "0,0.75 0.5,0 1,1");
}

TEST(PlotLine, ZeroIsAlwaysInsideIt)
{
    const std::vector<TimelineSample> steady = { { 0.0, 4.0 }, { 1.0, 4.0 } };
    EXPECT_EQ(LinePoints(PlotLine(steady, 0.0, 1.0)), "0,0 1,0") << "a value that stays high is not a flat floor";
    const std::vector<TimelineSample> nothing = { { 0.0, 0.0 }, { 1.0, 0.0 } };
    EXPECT_EQ(LinePoints(PlotLine(nothing, 0.0, 1.0)), "0,1 1,1");
}

TEST(PlotLine, ALongClockKeepsItsSpikesInABoundedNumberOfPoints)
{
    std::vector<TimelineSample> samples;
    for (int tick = 0; tick < 100'000; ++tick)
        samples.push_back({ .Time = tick / 100.0, .Value = tick == 41'234 ? 8.0 : 1.0 });

    const std::vector<Vec2d> line = PlotLine(samples, 0.0, 1000.0);
    EXPECT_LE(line.size(), 2 * kPlotColumns);
    EXPECT_TRUE(std::ranges::is_sorted(line, {}, &Vec2d::X));
    EXPECT_EQ(std::ranges::count(line, 0.0f, &Vec2d::Y), 1) << "one tick's spike is still there";
}

TEST(PlotLine, OneSampleAloneIsHeldForAColumn)
{
    const std::vector<TimelineSample> samples = { { 0.0, 1.0 }, { 5.0, 1.0 }, { 10.0, 2.0 } };
    for (const double start : { 4.0, 3.0 })
    {
        const std::vector<Vec2d> line = PlotLine(samples, start, start + 2.0);
        ASSERT_EQ(line.size(), 2u) << start;
        EXPECT_NEAR(line[1].X - line[0].X, 1.0f / static_cast<float>(kPlotColumns), 1e-5f);
        EXPECT_EQ(line[0].Y, 0.5f);
        EXPECT_EQ(line[1].Y, 0.5f);
        EXPECT_LE(line[1].X, 1.0f);
    }
}

TEST(PlotLine, WhatIsOffTheClockIsNotDrawn)
{
    const std::vector<TimelineSample> samples = { { 0.0, 1.0 }, { 5.0, 1.0 }, { 10.0, 2.0 } };
    EXPECT_TRUE(PlotLine(samples, 20.0, 30.0).empty());
    EXPECT_TRUE(PlotLine({}, 0.0, 10.0).empty());
    EXPECT_TRUE(PlotLine(samples, 0.0, 0.0).empty());
}
