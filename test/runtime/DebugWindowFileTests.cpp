#include <gtest/gtest.h>

#include "CapturedLog.h"

#include <core/config/AppConfig.h>
#include <core/console/CVarArchive.h>
#include <core/io/FileBytes.h>
#include <core/logging/LoggingProvider.h>
#include <debug/DebugWindowFile.h>
#include <debug/DebugWindowSet.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
const EngineAppConfig kApp{ .Name = "Window File Test" };

// Keeps every file in a temporary folder of the test's own.
class DebugWindowFileTest : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::string test = testing::UnitTest::GetInstance()->current_test_info()->name();
        Root = std::filesystem::temp_directory_path() / ("sencha_debug_window_file_" + test);
        std::filesystem::remove_all(Root);
    }
    void TearDown() override
    {
        std::filesystem::current_path(FolderBefore);
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    [[nodiscard]] std::filesystem::path Path() const
    {
        return CVarArchive::FileFor(Root, kApp).parent_path() / "debug_windows.json";
    }

    [[nodiscard]] std::string TextOnDisk() const
    {
        std::ifstream in(Path(), std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    [[nodiscard]] DebugWindowFile OpenFile()
    {
        return DebugWindowFile(Root, kApp, Logging.GetLogger<DebugWindowFile>());
    }

    static void PutWindow(DebugWindowSet& windows, const std::string& id)
    {
        windows.LayoutOf(id) = { .Open = true, .Pinned = true, .Rect = Rect2d(8.0f, 37.0f, 200.0f, 100.0f) };
    }

    const std::filesystem::path FolderBefore = std::filesystem::current_path();
    std::filesystem::path Root;
    LoggingProvider Logging;
    CapturedLog& Log = Logging.AddSink<CapturedLog>();
};
}

TEST_F(DebugWindowFileTest, TheNextRunReadsWhatThisOneSavedBesideTheSettings)
{
    DebugWindowSet windows;
    DebugWindowFile file = OpenFile();
    file.Load(windows);
    PutWindow(windows, "timing");
    EXPECT_TRUE(file.Save(windows));
    EXPECT_TRUE(std::filesystem::exists(Path()));

    DebugWindowSet next;
    OpenFile().Load(next);
    EXPECT_TRUE(next.LayoutOf("timing").Pinned);
    EXPECT_EQ(next.LayoutOf("timing").Rect, Rect2d(8.0f, 37.0f, 200.0f, 100.0f));
    EXPECT_TRUE(Log.Lines.empty());
}

TEST_F(DebugWindowFileTest, NothingIsWrittenUntilSomethingChanges)
{
    DebugWindowSet windows;
    windows.AddWindow("console", true);
    DebugWindowFile file = OpenFile();
    file.Load(windows);
    windows.AddWindow("added after loading", false);
    EXPECT_FALSE(file.Save(windows));
    EXPECT_FALSE(std::filesystem::exists(Root));

    PutWindow(windows, "console");
    ASSERT_TRUE(file.Save(windows));
    std::filesystem::remove(Path());
    EXPECT_FALSE(file.Save(windows));
    EXPECT_FALSE(std::filesystem::exists(Path())) << "written again with nothing changed";

    windows.LayoutOf("console").Open = false;
    EXPECT_TRUE(file.Save(windows));
}

TEST_F(DebugWindowFileTest, LoadingAloneIsNoReasonToWrite)
{
    ASSERT_TRUE(WriteFileTextMakingFolders(
        Path(), R"({"windows":{"a":{"height":100,"width":200,"y":30,"x":8,"pinned":false,"open":true}}})"));
    const std::string before = TextOnDisk();
    DebugWindowSet windows;
    DebugWindowFile file = OpenFile();
    file.Load(windows);
    ASSERT_TRUE(windows.LayoutOf("a").Open);
    EXPECT_FALSE(file.Save(windows));
    EXPECT_EQ(TextOnDisk(), before);
}

TEST_F(DebugWindowFileTest, ABrokenFileIsReportedOnceAndLeavesTheDefaults)
{
    for (const char* broken : { "", "{\"windows\": {\"console\": {\"op", "[Window][###console]\nPos=1,2\n", "{}", "\x01\xff" })
    {
        ASSERT_TRUE(WriteFileTextMakingFolders(Path(), broken));
        Log.Lines.clear();
        DebugWindowSet windows;
        windows.AddWindow("console", true);
        DebugWindowFile file = OpenFile();
        file.Load(windows);
        EXPECT_EQ(Log.Lines.size(), 1u) << broken;
        EXPECT_EQ(Log.Count(LogLevel::Warning, "debug_windows.json"), 1u) << broken;
        EXPECT_TRUE(windows.LayoutOf("console").Open) << broken;
        EXPECT_FALSE(file.Save(windows)) << broken;
        EXPECT_EQ(TextOnDisk(), broken) << "overwritten with nothing new to say";

        PutWindow(windows, "console");
        EXPECT_TRUE(file.Save(windows)) << broken;
    }
}

TEST_F(DebugWindowFileTest, WithoutASettingsRootNothingIsReadOrWritten)
{
    // Where the file would be if an empty root were taken for the current folder.
    ASSERT_TRUE(std::filesystem::create_directories(Root));
    std::filesystem::current_path(Root);
    const std::filesystem::path stray = CVarArchive::FileFor("", kApp).parent_path() / "debug_windows.json";
    EXPECT_TRUE(WriteFileTextMakingFolders(
        stray, R"({"windows":{"a":{"open":true,"pinned":true,"x":8,"y":30,"width":200,"height":100}}})"));
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(stray);

    DebugWindowSet windows;
    DebugWindowFile file("", kApp, Logging.GetLogger<DebugWindowFile>());
    file.Load(windows);
    EXPECT_TRUE(windows.Layouts().empty());
    PutWindow(windows, "timing");
    EXPECT_FALSE(file.Save(windows));
    EXPECT_EQ(std::filesystem::last_write_time(stray), written);
    EXPECT_TRUE(Log.Lines.empty());
}

TEST_F(DebugWindowFileTest, AFailedWriteIsReportedAndTriedAgain)
{
    // A folder cannot be made where a file is.
    ASSERT_TRUE(WriteFileTextMakingFolders(Root, "in the way"));
    DebugWindowSet windows;
    DebugWindowFile file = OpenFile();
    file.Load(windows);
    PutWindow(windows, "timing");
    EXPECT_FALSE(file.Save(windows));
    EXPECT_EQ(Log.Count(LogLevel::Warning, "debug_windows.json"), 1u);

    std::filesystem::remove(Root);
    EXPECT_TRUE(file.Save(windows));
}
