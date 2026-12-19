#include <gtest/gtest.h>

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <debug/DebugWindowJson.h>
#include <debug/DebugWindowSet.h>

#include <optional>
#include <string>

namespace
{
constexpr const char* kWholeEntry = R"({"open": true, "pinned": true, "x": 8, "y": 30, "width": 200, "height": 100})";

bool ReadText(const std::string& text, DebugWindowSet& windows)
{
    const std::optional<JsonValue> json = JsonParse(text);
    EXPECT_TRUE(json.has_value()) << text;
    return json.has_value() && ReadDebugWindowsJson(*json, windows);
}

std::string ListOf(const std::string& id, const std::string& entry)
{
    return R"({"windows": {")" + id + R"(": )" + entry + "}}";
}
}

TEST(DebugWindowJson, EveryWindowComesBackFromTextAsItWas)
{
    DebugWindowSet saved;
    saved.LayoutOf("console") = { .Open = true, .Pinned = false, .Rect = Rect2d(8.0f, 37.0f, 616.0f, 400.0f) };
    saved.LayoutOf("timing") = { .Open = true, .Pinned = true, .Rect = Rect2d(632.5f, 37.0f, 420.0f, 360.25f) };
    saved.LayoutOf("closed") = { .Open = false, .Pinned = true, .Rect = Rect2d(-20.0f, 4.0f, 90.0f, 80.0f) };

    DebugWindowSet loaded;
    ASSERT_TRUE(ReadText(JsonStringify(DebugWindowsToJson(saved), /*pretty*/ true), loaded));
    ASSERT_EQ(loaded.Layouts().size(), 3u);
    for (const auto& [id, layout] : saved.Layouts())
    {
        EXPECT_EQ(loaded.LayoutOf(id).Open, layout.Open) << id;
        EXPECT_EQ(loaded.LayoutOf(id).Pinned, layout.Pinned) << id;
        EXPECT_EQ(loaded.LayoutOf(id).Rect, layout.Rect) << id;
    }
}

TEST(DebugWindowJson, AWindowThatWasNeverOpenIsLeftOut)
{
    DebugWindowSet windows;
    windows.AddWindow("console", true);
    windows.AddWindow("timing", false);
    const JsonValue json = DebugWindowsToJson(windows);
    ASSERT_NE(json.Find("windows"), nullptr);
    EXPECT_EQ(json.Find("windows")->Size(), 0u);
}

TEST(DebugWindowJson, AWindowTheTextDoesNotNameStaysAsItIs)
{
    DebugWindowSet windows;
    windows.AddWindow("new", true);
    ASSERT_TRUE(ReadText(ListOf("known", kWholeEntry), windows));
    EXPECT_TRUE(windows.LayoutOf("new").Open);
    EXPECT_TRUE(windows.LayoutOf("known").Pinned);
}

TEST(DebugWindowJson, AWindowClosedInTheTextIsClosedThoughItOpensByDefault)
{
    DebugWindowSet windows;
    windows.AddWindow("console", true);
    ASSERT_TRUE(ReadText(
        ListOf("console", R"({"open": false, "pinned": false, "x": 8, "y": 30, "width": 200, "height": 100})"), windows));
    EXPECT_FALSE(windows.LayoutOf("console").Open);
}

TEST(DebugWindowJson, ABrokenEntryIsSkippedAndTheOthersAreRead)
{
    for (const std::string broken : {
             R"(null)",
             R"([1, 2])",
             R"({})",
             R"({"open": "yes", "pinned": true, "x": 8, "y": 30, "width": 200, "height": 100})",
             R"({"open": false, "pinned": true, "y": 30, "width": 200, "height": 100})",
             R"({"open": false, "pinned": true, "x": "8", "y": 30, "width": 200, "height": 100})",
             R"({"open": false, "pinned": true, "x": 8, "y": 30, "width": 0, "height": 100})",
             R"({"open": false, "pinned": true, "x": 8, "y": 30, "width": 200, "height": -5})",
             R"({"open": false, "pinned": true, "x": 1e300, "y": 30, "width": 200, "height": 100})",
         })
    {
        DebugWindowSet windows;
        windows.AddWindow("console", true);
        EXPECT_TRUE(ReadText(R"({"windows": {"console": )" + broken + R"(, "timing": )" + kWholeEntry + "}}", windows));
        EXPECT_TRUE(windows.LayoutOf("console").Open) << broken;
        EXPECT_FALSE(windows.LayoutOf("console").Pinned) << broken;
        EXPECT_FALSE(windows.LayoutOf("console").Rect.has_value()) << broken;
        EXPECT_TRUE(windows.LayoutOf("timing").Pinned) << "after " << broken;
    }
}

TEST(DebugWindowJson, WhatItDoesNotKnowIsIgnored)
{
    DebugWindowSet windows;
    ASSERT_TRUE(ReadText(R"({"theme": "dark", "windows": {"a": {"colour": 3, "open": true, "pinned": true,
                             "x": 8, "y": 30, "width": 200, "height": 100}}})",
                         windows));
    EXPECT_EQ(windows.LayoutOf("a").Rect, Rect2d(8.0f, 30.0f, 200.0f, 100.0f));
}

TEST(DebugWindowJson, SomethingElsesJsonIsRefused)
{
    for (const char* foreign : { "null", "3", "[]", "{}", R"({"cvars": {"debug.ui.scale": 2}})", R"({"windows": []})" })
    {
        DebugWindowSet windows;
        EXPECT_FALSE(ReadText(foreign, windows)) << foreign;
        EXPECT_TRUE(windows.Layouts().empty()) << foreign;
    }
}
