#include <gtest/gtest.h>

#include <core/logging/RepeatedFailureLog.h>

#include <cstddef>
#include <cstdint>
#include <iterator>

TEST(RepeatedFailureLog, OnlyTheFirstFailureOfAnEpisodeAsksToBeLogged)
{
    RepeatedFailureLog log;

    EXPECT_TRUE(log.Record());
    EXPECT_FALSE(log.Record());
    EXPECT_FALSE(log.EndPeriod().has_value());
    EXPECT_FALSE(log.Record());
}

TEST(RepeatedFailureLog, AnEpisodeEndsAfterACleanPeriodAndReportsItsSize)
{
    RepeatedFailureLog log;

    (void)log.Record();
    (void)log.Record();
    EXPECT_FALSE(log.EndPeriod().has_value());
    (void)log.Record();
    EXPECT_FALSE(log.EndPeriod().has_value());

    const auto ended = log.EndPeriod();
    ASSERT_TRUE(ended.has_value());
    EXPECT_EQ(ended->Failures, 3u);
    EXPECT_EQ(ended->Periods, 2u);
}

TEST(RepeatedFailureLog, AFailureAfterAnEpisodeEndedOpensANewOne)
{
    RepeatedFailureLog log;

    (void)log.Record();
    (void)log.EndPeriod();
    (void)log.EndPeriod();

    EXPECT_TRUE(log.Record());
    (void)log.EndPeriod();
    const auto ended = log.EndPeriod();
    ASSERT_TRUE(ended.has_value());
    EXPECT_EQ(ended->Failures, 1u);
    EXPECT_EQ(ended->Periods, 1u);
}

TEST(RepeatedFailureLog, PeriodsWithoutFailuresReportNothing)
{
    RepeatedFailureLog log;

    EXPECT_FALSE(log.EndPeriod().has_value());
    EXPECT_FALSE(log.EndPeriod().has_value());
}

TEST(RepeatedFailureLog, ARecordedPeriodReportsItsStartOnceAndItsEndAfterACleanPeriod)
{
    RepeatedFailureLog log;
    const std::uint64_t failuresPerPeriod[] = { 0, 3, 2, 0, 0, 1, 0 };
    struct Expected
    {
        bool Started;
        bool Ended;
        std::uint64_t EndedFailures;
    };
    const Expected expected[] = { { false, false, 0 }, { true, false, 0 }, { false, false, 0 }, { false, true, 5 },
                                  { false, false, 0 }, { true, false, 0 },  { false, true, 1 } };
    for (std::size_t period = 0; period < std::size(failuresPerPeriod); ++period)
    {
        const RepeatedFailureLog::Report report = log.EndPeriod(failuresPerPeriod[period]);
        EXPECT_EQ(report.Started, expected[period].Started) << period;
        EXPECT_EQ(report.Ended.has_value(), expected[period].Ended) << period;
        if (report.Ended.has_value())
        {
            EXPECT_EQ(report.Ended->Failures, expected[period].EndedFailures) << period;
        }
    }
}

TEST(RepeatedFailureLog, AFailureThatComesAndGoesIsOneEpisodeUntilItStaysAway)
{
    RepeatedFailureLog log(3);

    EXPECT_TRUE(log.Record());
    (void)log.EndPeriod();
    EXPECT_FALSE(log.EndPeriod().has_value());
    EXPECT_FALSE(log.EndPeriod().has_value());
    EXPECT_FALSE(log.Record()) << "two quiet periods are not enough to end it";
    (void)log.EndPeriod();

    EXPECT_FALSE(log.EndPeriod().has_value());
    EXPECT_FALSE(log.EndPeriod().has_value());
    const auto ended = log.EndPeriod();
    ASSERT_TRUE(ended.has_value());
    EXPECT_EQ(ended->Failures, 2u);
    EXPECT_EQ(ended->Periods, 2u);
}
