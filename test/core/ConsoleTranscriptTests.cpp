#include "../support/CapturedLog.h"

#include <core/console/ConsoleTranscript.h>
#include <core/logging/LoggingProvider.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
	ConsoleResult Answer()
	{
		ConsoleResult result;
		result.Info("log.level = warning");
		result.Error("no such thing");
		return result;
	}
}

TEST(ConsoleTranscript, WhatWasTypedAndAnsweredIsLoggedWhateverTheLevel)
{
	LoggingProvider logging;
	CapturedLog& captured = logging.AddSink<CapturedLog>();
	logging.SetMinLevel(LogLevel::Critical);
	const Logger& transcript = logging.GetLogger(kConsoleLogCategory);

	LogConsoleExchange(transcript, "get log.level", Answer());
	transcript.Info("an ordinary line at the same level is still dropped");

	ASSERT_EQ(captured.Lines.size(), 3u);
	EXPECT_EQ(captured.From(kConsoleLogCategory),
		(std::vector<std::string>{ "> get log.level", "log.level = warning", "no such thing" }));
	EXPECT_EQ(captured.Lines[1].Level, LogLevel::Info);
	EXPECT_EQ(captured.Lines[2].Level, LogLevel::Error);
}

TEST(ConsoleTranscript, AStartupScriptHasNoTypedLineToEcho)
{
	LoggingProvider logging;
	CapturedLog& captured = logging.AddSink<CapturedLog>();
	LogConsoleExchange(logging.GetLogger(kConsoleLogCategory), {}, Answer());
	EXPECT_EQ(captured.Count("> "), 0u);
	EXPECT_EQ(captured.Lines.size(), 2u);
}
