#include "text/WrapWords.h"

#include <gtest/gtest.h>

using Lines = std::vector<std::string>;

TEST(WrapWords, BreaksBetweenWordsAndLosesNone)
{
    EXPECT_EQ(WrapWords("when it is over", 20.0f, 3), (Lines{ "when it is over" }));
    EXPECT_EQ(WrapWords("one ten three", 7.0f, 3), (Lines{ "one ten", "three" }));
    EXPECT_EQ(WrapWords("  one   ten ", 3.0f, 3), (Lines{ "one", "ten" }));
    EXPECT_EQ(WrapWords("", 10.0f, 3), Lines{});
    EXPECT_EQ(WrapWords("   ", 10.0f, 3), Lines{});
}

TEST(WrapWords, WhatHasNoRoomIsSaidToBeMissing)
{
    EXPECT_EQ(WrapWords("one ten three four", 7.0f, 2), (Lines{ "one ten", "three\u2026" }));
    EXPECT_EQ(WrapWords("one ten three", 7.0f, 1), (Lines{ "one\u2026" })) << "with room for the ellipsis itself";
}

TEST(WrapWords, AWordLongerThanALineIsBrokenBetweenLetters)
{
    EXPECT_EQ(WrapWords("abcdefgh ij", 5.0f, 3), (Lines{ "abcde", "fgh", "ij" }));
    EXPECT_EQ(WrapWords("\u00e9\u00e9\u00e9", 3.5f, 3), (Lines{ "\u00e9\u00e9", "\u00e9" })) << "and never inside one";
    EXPECT_EQ(WrapWords("WW", 0.5f, 3), (Lines{ "W", "W" })) << "a line holds a letter however short it is";
}

TEST(WrapWords, ANumberStaysWithItsUnitsAndWithWhatItIsComparedBy)
{
    EXPECT_EQ(WrapWords("since then \u2264 3 s", 14.0f, 3), (Lines{ "since then", "\u2264 3 s" }));
    EXPECT_EQ(WrapWords("within 20 m of it", 9.0f, 3), (Lines{ "within", "20 m of", "it" }));
    EXPECT_EQ(WrapWords("20 metres", 5.0f, 3), (Lines{ "20 m", "etres" })) << "unless it has a line to itself";
    EXPECT_EQ(WrapWords("to room3 is shut", 9.0f, 3), (Lines{ "to room3", "is shut" })) << "a name is no number";
}

TEST(WrapWords, WiderLettersFillALineSooner)
{
    EXPECT_EQ(WrapWords("no wave", 7.8f, 2).size(), 1u);
    EXPECT_EQ(WrapWords("NO WAVE", 7.8f, 2).size(), 2u);
    EXPECT_GT(LettersAcross("DOOR OPEN"), LettersAcross("door open"));
}
