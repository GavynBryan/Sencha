#include "../support/TemporaryFolder.h"

#include <app/LaunchDescriptor.h>
#include <core/json/JsonParser.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace
{
    std::optional<LaunchDescriptor> Parse(const std::string& text, std::string& error)
    {
        const std::optional<JsonValue> json = JsonParse(text);
        EXPECT_TRUE(json.has_value()) << text;
        return json.has_value() ? ParseLaunchDescriptor(*json, "/games/tea/bin", error) : std::nullopt;
    }
}

TEST(LaunchDescriptor, PathsAreFromItsFolder)
{
    std::string error;
    const std::optional<LaunchDescriptor> launch = Parse(R"({
        "id": "tea", "name": "Tea House", "version": "1.2", "build": "9f3c", "module": "./game.so",
        "content": [ "../shared.spak", "client.spak", "/opt/extra" ], "mods": true })", error);
    ASSERT_TRUE(launch.has_value()) << error;
    EXPECT_EQ(launch->App->Id, "tea");
    EXPECT_EQ(launch->App->Name, "Tea House");
    EXPECT_EQ(launch->App->Version, "1.2");
    EXPECT_EQ(launch->App->Build, "9f3c");
    EXPECT_EQ(launch->Module, "/games/tea/bin/game.so");
    EXPECT_EQ(launch->ContentRoots,
              (std::vector<std::string>{ "/games/tea/shared.spak", "/games/tea/bin/client.spak", "/opt/extra" }));
    EXPECT_TRUE(launch->Mods);
}

TEST(LaunchDescriptor, VersionBuildAndModsMayBeLeftOutAndContentMayBeNone)
{
    std::string error;
    const std::optional<LaunchDescriptor> launch =
        Parse(R"({ "id": "tea", "name": "Tea", "module": "game.so", "content": [] })", error);
    ASSERT_TRUE(launch.has_value()) << error;
    EXPECT_TRUE(launch->App->Version.empty());
    EXPECT_TRUE(launch->App->Build.empty());
    EXPECT_TRUE(launch->ContentRoots.empty());
    EXPECT_FALSE(launch->Mods);
}

TEST(LaunchDescriptor, WhatIsWrongIsNamed)
{
    struct Case
    {
        const char* Text;
        const char* Named;
    };
    const Case cases[] = {
        { R"({ "name": "Tea", "module": "g", "content": [] })", "id" },
        { R"({ "id": "tea", "module": "g", "content": [] })", "name" },
        { R"({ "id": "tea", "name": "Tea", "content": [] })", "module" },
        { R"({ "id": "tea", "name": "Tea", "module": "g" })", "content" },
        { R"({ "id": "", "name": "Tea", "module": "g", "content": [] })", "id" },
        { R"({ "id": "tea", "name": "", "module": "g", "content": [] })", "name" },
        { R"({ "id": "tea", "name": "Tea", "module": "", "content": [] })", "module" },
        { R"({ "id": "tea", "name": "Tea", "module": "g", "content": [ "" ] })", "content" },
        { R"({ "id": "../tea", "name": "Tea", "module": "g", "content": [] })", "id" },
        { R"({ "id": "tea", "name": "Tea", "module": "g", "content": "assets" })", "content" },
        { R"({ "id": "tea", "name": "Tea", "module": "g", "content": [], "version": 2 })", "version" },
        { R"({ "id": "tea", "name": "Tea", "module": "g", "content": [], "build": null })", "build" },
        { R"({ "id": "tea", "name": "Tea", "module": "g", "content": [], "mods": "yes" })", "mods" },
        { R"({ "id": "tea", "name": "Tea", "module": "g", "content": [], "contents": [] })", "contents" },
        { R"([])", "" },
    };
    for (const Case& each : cases)
    {
        std::string error;
        EXPECT_FALSE(Parse(each.Text, error).has_value()) << each.Text;
        EXPECT_FALSE(error.empty()) << each.Text;
        EXPECT_NE(error.find(each.Named), std::string::npos) << each.Text << "\n" << error;
    }
}

TEST(LaunchDescriptor, AFilesPathsAreFromTheFolderItIsInAndNotTheWorkingDirectory)
{
    const TemporaryFolder folder;
    folder.Write("bin/launch.json", R"({ "id": "tea", "name": "Tea", "module": "game.so", "content": [ "../assets" ] })");
    std::string error;
    const std::optional<LaunchDescriptor> launch = ReadLaunchDescriptor(folder.Folder / "bin/launch.json", error);
    ASSERT_TRUE(launch.has_value()) << error;
    EXPECT_EQ(launch->Module, folder.Folder / "bin/game.so");
    EXPECT_EQ(launch->ContentRoots, std::vector<std::string>{ (folder.Folder / "assets").string() });
}

TEST(LaunchDescriptor, AFileThatIsNotJsonIsRefused)
{
    const TemporaryFolder folder;
    folder.Write("launch.json", "{ \"id\": ");
    std::string error;
    EXPECT_FALSE(ReadLaunchDescriptor(folder.Folder / "launch.json", error).has_value());
    EXPECT_FALSE(error.empty());
}
