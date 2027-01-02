#include <gtest/gtest.h>

#include <app/HostArguments.h>
#include <core/console/CommandLineFlags.h>

#include <DevelopmentLaunch.h>

#include "../support/TemporaryFolder.h"

#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

// What a game process takes from its command line, and that no two flags depend on the order
// they were typed in.

namespace
{
    struct Argv
    {
        std::vector<std::string> Storage;
        std::vector<char*> Pointers;
        int Count = 0;

        explicit Argv(std::initializer_list<const char*> args)
        {
            Storage.emplace_back("app");
            for (const char* arg : args)
                Storage.emplace_back(arg);
            for (std::string& s : Storage)
                Pointers.push_back(s.data());
            Pointers.push_back(nullptr);
            Count = static_cast<int>(Storage.size());
        }

        [[nodiscard]] std::vector<std::string> Remaining() const
        {
            std::vector<std::string> out;
            for (int i = 1; i < Count; ++i)
                out.emplace_back(Pointers[static_cast<std::size_t>(i)]);
            return out;
        }
    };

    constexpr const char* kPlatformRoot = "/home/somebody/.config/sencha";
}

TEST(HostArguments, ADesktopLaunchPersistsUnderThePlatformRoot)
{
    Argv argv{ "+map", "levels/foo" };
    const HostArguments args = TakeHostArguments(argv.Count, argv.Pointers.data());
    EXPECT_FALSE(args.Headless);
    EXPECT_EQ(ResolveSettingsRoot(args, kPlatformRoot), kPlatformRoot);
    EXPECT_EQ(argv.Remaining(), (std::vector<std::string>{ "+map", "levels/foo" }));
}

TEST(HostArguments, HeadlessKeepsNoSettingsByDefault)
{
    Argv argv{ "--headless", "+map", "levels/foo" };
    const HostArguments args = TakeHostArguments(argv.Count, argv.Pointers.data());
    EXPECT_TRUE(args.Headless);
    EXPECT_TRUE(ResolveSettingsRoot(args, kPlatformRoot).empty());
}

TEST(HostArguments, SettingsNoneKeepsNoSettingsOnADesktop)
{
    Argv argv{ "--settings", "none" };
    const HostArguments args = TakeHostArguments(argv.Count, argv.Pointers.data());
    EXPECT_FALSE(args.Headless);
    EXPECT_TRUE(ResolveSettingsRoot(args, kPlatformRoot).empty());
}

TEST(HostArguments, AnExplicitDirectoryWinsWhateverThePosture)
{
    Argv desktop{ "--settings", "/tmp/x" };
    const HostArguments a = TakeHostArguments(desktop.Count, desktop.Pointers.data());
    EXPECT_EQ(ResolveSettingsRoot(a, kPlatformRoot), "/tmp/x");

    Argv headless{ "--headless", "--settings", "/tmp/x" };
    const HostArguments b = TakeHostArguments(headless.Count, headless.Pointers.data());
    EXPECT_TRUE(b.Headless);
    EXPECT_EQ(ResolveSettingsRoot(b, kPlatformRoot), "/tmp/x");
}

TEST(HostArguments, FlagOrderDoesNotChangeTheLaunch)
{
    Argv one{ "--headless", "--settings", "/tmp/x", "+map", "m" };
    Argv two{ "+map", "m", "--settings", "/tmp/x", "--headless" };
    const HostArguments a = TakeHostArguments(one.Count, one.Pointers.data());
    const HostArguments b = TakeHostArguments(two.Count, two.Pointers.data());

    EXPECT_EQ(a.Headless, b.Headless);
    EXPECT_EQ(a.Settings, b.Settings);
    EXPECT_EQ(one.Remaining(), (std::vector<std::string>{ "+map", "m" }));
    EXPECT_EQ(two.Remaining(), (std::vector<std::string>{ "+map", "m" }));
}

TEST(HostArguments, TheLastOfAFlagGivenTwiceWins)
{
    Argv argv{ "--logs", "/tmp/x", "--headless", "--logs", "none", "--headless" };
    const HostArguments args = TakeHostArguments(argv.Count, argv.Pointers.data());
    EXPECT_TRUE(args.Headless);
    EXPECT_TRUE(ResolveLogRoot(args, kPlatformRoot).empty());
    EXPECT_TRUE(argv.Remaining().empty());
}

TEST(HostArguments, EveryPostureKeepsLogsUnlessToldNotTo)
{
    Argv headless{ "--headless" };
    EXPECT_EQ(ResolveLogRoot(TakeHostArguments(headless.Count, headless.Pointers.data()), kPlatformRoot),
              kPlatformRoot);

    Argv none{ "--logs", "none" };
    EXPECT_TRUE(ResolveLogRoot(TakeHostArguments(none.Count, none.Pointers.data()), kPlatformRoot).empty());

    Argv named{ "--headless", "--logs", "/tmp/x" };
    EXPECT_EQ(ResolveLogRoot(TakeHostArguments(named.Count, named.Pointers.data()), kPlatformRoot), "/tmp/x");
    EXPECT_TRUE(named.Remaining().empty());
}

TEST(CommandLineFlags, ValuesKeepTheirOrderAndAFlagWithNoneIsLeftAlone)
{
    Argv argv{ "--root", "a", "+map", "--root", "b", "--root" };
    EXPECT_EQ(TakeFlagValues(argv.Count, argv.Pointers.data(), "--root"), (std::vector<std::string>{ "a", "b" }));
    EXPECT_EQ(argv.Remaining(), (std::vector<std::string>{ "+map", "--root" }));
    EXPECT_EQ(argv.Pointers[static_cast<std::size_t>(argv.Count)], nullptr);
}

TEST(CommandLineFlags, AnotherFlagIsNotAValue)
{
    Argv argv{ "--saves", "--headless", "--saves", "/tmp/x" };
    const HostArguments args = TakeHostArguments(argv.Count, argv.Pointers.data());
    EXPECT_TRUE(args.Headless);
    EXPECT_EQ(args.Saves, "/tmp/x");
    EXPECT_EQ(argv.Remaining(), std::vector<std::string>{ "--saves" });
}

namespace
{
    constexpr const char* kLaunch =
        R"({ "app": { "id": "tea", "name": "Tea" }, "module": "game.so", "content": [ "shared.spak", "client.spak" ] })";

    std::optional<LaunchDescriptor> Describe(const std::filesystem::path& file, Argv argv, std::string& error)
    {
        return DescribeDevelopmentLaunch(file, argv.Count, argv.Pointers.data(), error);
    }
}

TEST(DevelopmentLaunch, WithNoDescriptorTheFlagsAreTheWholeLaunch)
{
    const TemporaryFolder folder;
    std::string error;
    Argv argv{ "--game", "g.so", "--content-root", "a", "+map", "m", "--content-root", "b.spak" };
    const std::optional<LaunchDescriptor> launch =
        DescribeDevelopmentLaunch(folder.Folder / "launch.json", argv.Count, argv.Pointers.data(), error);
    ASSERT_TRUE(launch.has_value()) << error;
    EXPECT_FALSE(launch->App.has_value()) << "the game names itself";
    EXPECT_EQ(launch->Module, "g.so");
    EXPECT_EQ(launch->ContentRoots, (std::vector<std::string>{ "a", "b.spak" }));
    EXPECT_EQ(argv.Remaining(), (std::vector<std::string>{ "+map", "m" }));
}

TEST(DevelopmentLaunch, WithNeitherItSaysWhatToPass)
{
    const TemporaryFolder folder;
    std::string error;
    EXPECT_FALSE(Describe(folder.Folder / "launch.json", Argv{ "+map", "m" }, error).has_value());
    EXPECT_NE(error.find("--game"), std::string::npos) << error;
    EXPECT_NE(error.find("launch.json"), std::string::npos) << error;
}

TEST(DevelopmentLaunch, AFlagReplacesOnlyWhatItNames)
{
    const TemporaryFolder folder;
    folder.Write("launch.json", kLaunch);
    const std::filesystem::path file = folder.Folder / "launch.json";
    std::string error;

    const std::optional<LaunchDescriptor> own = Describe(file, Argv{}, error);
    ASSERT_TRUE(own.has_value()) << error;
    EXPECT_EQ(own->Module, folder.Folder / "game.so");

    const std::optional<LaunchDescriptor> module = Describe(file, Argv{ "--game", "/other.so" }, error);
    ASSERT_TRUE(module.has_value()) << error;
    EXPECT_EQ(module->Module, "/other.so");
    EXPECT_EQ(module->ContentRoots, own->ContentRoots);

    const std::optional<LaunchDescriptor> content = Describe(file, Argv{ "--content-root", "/assets" }, error);
    ASSERT_TRUE(content.has_value()) << error;
    EXPECT_EQ(content->Module, own->Module);
    EXPECT_EQ(content->ContentRoots, std::vector<std::string>{ "/assets" });
    EXPECT_EQ(content->App->Id, "tea");
}

TEST(DevelopmentLaunch, ABrokenDescriptorIsRefusedWhateverTheFlagsReplace)
{
    const TemporaryFolder folder;
    folder.Write("launch.json", R"({ "content": [] })");
    std::string error;
    EXPECT_FALSE(
        Describe(folder.Folder / "launch.json", Argv{ "--game", "g.so", "--content-root", "a" }, error).has_value());
    EXPECT_NE(error.find("launch.json"), std::string::npos) << error;
    EXPECT_NE(error.find("module"), std::string::npos) << error;
}

TEST(DevelopmentLaunch, AnIdSaysWhatTheGameIsAndANameAloneDoesNot)
{
    const TemporaryFolder folder;
    const std::filesystem::path none = folder.Folder / "launch.json";
    std::string error;
    Argv argv{ "--game", "g.so", "--app-id", "tea", "--app-name", "Tea", "--app-version", "1.2", "+map", "m" };
    const std::optional<LaunchDescriptor> launch =
        DescribeDevelopmentLaunch(none, argv.Count, argv.Pointers.data(), error);
    ASSERT_TRUE(launch.has_value() && launch->App.has_value()) << error;
    EXPECT_EQ(launch->App->Id, "tea");
    EXPECT_EQ(launch->App->Name, "Tea");
    EXPECT_EQ(launch->App->Version, "1.2");
    EXPECT_EQ(argv.Remaining(), (std::vector<std::string>{ "+map", "m" }));

    const std::optional<LaunchDescriptor> nameless = Describe(none, Argv{ "--game", "g.so", "--app-name", "Tea" }, error);
    ASSERT_TRUE(nameless.has_value()) << error;
    EXPECT_FALSE(nameless->App.has_value());

    EXPECT_FALSE(Describe(none, Argv{ "--game", "g.so", "--app-id", "../tea" }, error).has_value());
    EXPECT_NE(error.find("../tea"), std::string::npos) << error;
}
