#include <core/logging/ConsoleLogSink.h>
#include <core/logging/LogText.h>

#include <gtest/gtest.h>

#include <sstream>
#include <string>

TEST(LogText, OrdinaryTextIsLeftAlone)
{
	EXPECT_EQ(EscapeLogText("a\tb caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"),
	          "a\tb caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80");
}

TEST(LogText, ALineBreakCannotStartALineOfItsOwn)
{
	EXPECT_EQ(EscapeLogText("one\ntwo\r\nthree\n\n"), "one\n    two\n    three");
}

TEST(LogText, WhatATerminalWouldObeyIsSpelledOut)
{
	EXPECT_EQ(EscapeLogText("\x1b[2J"), "\\x1b[2J");
	EXPECT_EQ(EscapeLogText(std::string_view("a\0b", 3)), "a\\x00b");
	EXPECT_EQ(EscapeLogText("a\rb\x7f"), "a\\x0db\\x7f");
	EXPECT_EQ(EscapeLogText("\xC2\x9B" "2J"), "\\xc2\\x9b2J") << "the one-character form of ESC [";
}

TEST(LogText, MalformedUtf8IsSpelledOut)
{
	EXPECT_EQ(EscapeLogText("\xC0\x8A"), "\\xc0\\x8a") << "an overlong line break";
	EXPECT_EQ(EscapeLogText("\xE0\x80\x8A"), "\\xe0\\x80\\x8a");
	EXPECT_EQ(EscapeLogText("\xED\xA0\x80"), "\\xed\\xa0\\x80") << "a surrogate";
	EXPECT_EQ(EscapeLogText("\xF4\x90\x80\x80"), "\\xf4\\x90\\x80\\x80") << "past the last code point";
	EXPECT_EQ(EscapeLogText("cut \xE2\x82"), "cut \\xe2\\x82");
}

TEST(ConsoleLogSink, ErrorsGoToOneStreamAndTheRestToTheOther)
{
	std::ostringstream lines;
	std::ostringstream errors;
	ConsoleLogSink sink(lines, errors);
	sink.Write({ .Time = {}, .Level = LogLevel::Warning, .Category = "Net", .Message = "joined as x\n[ERROR] Net: forged" });
	sink.Write({ .Time = {}, .Level = LogLevel::Error, .Category = "Net", .Message = "lost" });

	EXPECT_NE(lines.str().find("] [WARN] Net: joined as x\n    [ERROR] Net: forged\n"), std::string::npos)
		<< lines.str();
	EXPECT_NE(errors.str().find("] [ERROR] Net: lost\n"), std::string::npos) << errors.str();
	EXPECT_EQ(lines.str().find("lost"), std::string::npos);
}
