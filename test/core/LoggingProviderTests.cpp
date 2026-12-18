#include "support/CapturedLog.h"

#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <atomic>
#include <format>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class AlphaSystem;

namespace logging_tests
{
	struct Qualified;
	template <typename T>
	struct Holder;
}

namespace
{
	class Hidden;

	// Counts how often it is formatted.
	struct Costly
	{
		int* Formatted;
	};
}

template <>
struct std::formatter<Costly> : std::formatter<int>
{
	auto format(const Costly& value, std::format_context& context) const
	{
		return std::formatter<int>::format(++*value.Formatted, context);
	}
};

TEST(LogCategory, NamesATypeByItsQualifiedName)
{
	EXPECT_EQ(LogCategoryOf<AlphaSystem>(), "AlphaSystem");
	EXPECT_EQ(LogCategoryOf<logging_tests::Qualified>(), "logging_tests::Qualified");
	EXPECT_EQ(LogCategoryOf<Hidden>(), "Hidden");
	EXPECT_TRUE(LogCategoryOf<logging_tests::Holder<Hidden>>().starts_with("logging_tests::Holder<"));
}

TEST(LoggingProvider, OneLoggerPerCategoryHoweverItIsAskedFor)
{
	LoggingProvider provider;
	const Logger& byType = provider.GetLogger<AlphaSystem>();
	const std::string name = "AlphaSystem";

	EXPECT_EQ(&byType, &provider.GetLogger(name));
	EXPECT_NE(&byType, &provider.GetLogger<logging_tests::Qualified>());
	EXPECT_EQ(byType.GetCategory(), "AlphaSystem");
}

TEST(LoggingProvider, ASinkAddedLateHearsLoggersHandedOutBefore)
{
	LoggingProvider provider;
	const Logger& log = provider.GetLogger("Early");
	log.Info("to nobody");
	const CapturedLog& sink = provider.AddSink<CapturedLog>();
	log.Info("heard {}", 1);

	ASSERT_EQ(sink.Lines.size(), 1u);
	EXPECT_EQ(sink.Lines[0].Category, "Early");
	EXPECT_EQ(sink.Lines[0].Message, "heard 1");
	EXPECT_EQ(sink.Lines[0].Level, LogLevel::Info);
}

TEST(LoggingProvider, EverySinkHearsEveryLevel)
{
	LoggingProvider provider;
	const CapturedLog& first = provider.AddSink<CapturedLog>();
	const CapturedLog& second = provider.AddSink<CapturedLog>();
	const Logger& log = provider.GetLogger("All");
	log.Debug("m");
	log.Info("m");
	log.Warn("m");
	log.Error("m");
	log.Critical("m");

	for (const CapturedLog* sink : { &first, &second })
	{
		ASSERT_EQ(sink->Lines.size(), 5u);
		for (int level = 0; level < 5; ++level)
			EXPECT_EQ(sink->Lines[level].Level, static_cast<LogLevel>(level));
	}
}

TEST(LoggingProvider, AMessageNobodyHearsIsNeverFormatted)
{
	LoggingProvider provider;
	const Logger& log = provider.GetLogger("Level");
	int formatted = 0;
	log.Error("{}", Costly{ &formatted });
	EXPECT_EQ(formatted, 0) << "there is no sink";

	const CapturedLog& sink = provider.AddSink<CapturedLog>();
	provider.SetMinLevel(LogLevel::Warning);
	EXPECT_FALSE(log.IsEnabled(LogLevel::Info));
	log.Info("{}", Costly{ &formatted });
	EXPECT_EQ(formatted, 0) << "it is below the level";

	log.Warn("{}", Costly{ &formatted });
	EXPECT_EQ(formatted, 1);
	EXPECT_EQ(sink.Lines.size(), 1u);
}

TEST(LoggingProvider, ALoggerOutlivesTheSinks)
{
	LoggingProvider provider;
	provider.AddSink<CapturedLog>();
	const Logger& log = provider.GetLogger("Teardown");
	provider.RemoveSinks();
	log.Error("to nobody");

	const CapturedLog& next = provider.AddSink<CapturedLog>();
	log.Error("heard");
	EXPECT_EQ(next.Lines.size(), 1u);
}

TEST(LoggingProvider, ThreadsLogWhileSinksAndLevelsChange)
{
	constexpr int kThreads = 8;
	constexpr int kMessages = 2000;
	LoggingProvider provider;
	const CapturedLog& sink = provider.AddSink<CapturedLog>();
	std::atomic<bool> done = false;
	{
		std::vector<std::jthread> writers;
		for (int thread = 0; thread < kThreads; ++thread)
			writers.emplace_back([&provider, thread] {
				const Logger& log = provider.GetLogger(std::format("Worker{}", thread % 3));
				for (int i = 0; i < kMessages; ++i)
					log.Info("thread {} message {}", thread, i);
			});
		std::jthread changes([&] {
			for (int i = 0; i < 50; ++i)
			{
				provider.AddSink<CapturedLog>();
				provider.SetMinLevel(i % 2 == 0 ? LogLevel::Debug : LogLevel::Info);
			}
			done = true;
		});
	}
	EXPECT_TRUE(done);
	EXPECT_EQ(sink.Lines.size(), static_cast<std::size_t>(kThreads * kMessages));
}
