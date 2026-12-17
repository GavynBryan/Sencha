#include <core/logging/LogHistory.h>
#include <debug/ConsoleFeed.h>

#include <gtest/gtest.h>

#include <array>
#include <format>
#include <string>
#include <vector>

namespace
{
	void Say(LogHistory& history, std::uint64_t sequence, std::string_view message)
	{
		history.Write({ .Time = {}, .Sequence = sequence, .Category = "Test", .Message = message });
	}

	std::vector<std::string> Texts(const ConsoleFeed& feed)
	{
		std::vector<std::string> texts;
		feed.ForEach([&](const ConsoleFeed::Line& line) { texts.push_back(line.Text); });
		return texts;
	}
}

TEST(LogHistory, AFullHistoryDropsItsOldestAndTheGapShows)
{
	LogHistory history(3);
	for (std::uint64_t sequence = 1; sequence <= 5; ++sequence)
		Say(history, sequence, std::format("m{}", sequence));

	const std::vector<LogHistory::Entry> kept = history.Since(0);
	ASSERT_EQ(kept.size(), 3u);
	EXPECT_EQ(kept.front().Sequence, 3u);
	EXPECT_EQ(kept.back().Message, "m5");
	EXPECT_EQ(history.Since(4).size(), 1u);
	EXPECT_TRUE(history.Since(5).empty());
}

TEST(ConsoleFeed, LogLinesAndCommandOutputStayInTheOrderTheyHappened)
{
	LogHistory history;
	ConsoleFeed feed;
	Say(history, 1, "before");
	feed.Pull(history);
	feed.AppendInput("help");
	feed.Append(std::array{ ConsoleOutputEntry{ .Severity = ConsoleOutputSeverity::Info, .Text = "output" } });
	Say(history, 2, "after");
	feed.Pull(history);
	feed.Pull(history);

	EXPECT_EQ(Texts(feed), (std::vector<std::string>{ "[Test] before", "> help", "output", "[Test] after" }));
}

TEST(ConsoleFeed, ClearingForgetsWhatWasShownAndDoesNotBringItBack)
{
	LogHistory history;
	ConsoleFeed feed;
	Say(history, 1, "old");
	feed.Pull(history);
	feed.Clear();
	feed.Pull(history);
	EXPECT_TRUE(Texts(feed).empty());
}

TEST(ConsoleFeed, KeepsTheNewestLinesWhenFull)
{
	ConsoleFeed feed;
	for (std::size_t i = 0; i <= ConsoleFeed::kCapacity; ++i)
		feed.AppendInput(std::to_string(i));
	const std::vector<std::string> texts = Texts(feed);
	ASSERT_EQ(texts.size(), ConsoleFeed::kCapacity);
	EXPECT_EQ(texts.front(), "> 1");
}
