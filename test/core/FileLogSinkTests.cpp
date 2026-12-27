#include <core/logging/FileLogSink.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{
	class FileLogSinkTest : public ::testing::Test
	{
	protected:
		FileLogSinkTest()
			: Root(fs::temp_directory_path() / std::format("sencha_file_log_{}", std::random_device{}()))
		{
		}
		~FileLogSinkTest() override
		{
			std::error_code ignored;
			fs::permissions(Root, fs::perms::owner_all, ignored);
			fs::remove_all(Root, ignored);
		}

		static void Say(FileLogSink& sink, std::string_view message)
		{
			sink.Write({ .Time = std::chrono::system_clock::now(), .Category = "Test", .Message = message });
		}

		static std::string Read(const fs::path& file)
		{
			std::ifstream stream(file, std::ios::binary);
			return { std::istreambuf_iterator<char>(stream), {} };
		}

		[[nodiscard]] std::vector<fs::path> Files() const
		{
			std::vector<fs::path> files(fs::directory_iterator(Root), fs::directory_iterator{});
			std::ranges::sort(files);
			return files;
		}

		// A file an earlier run left, `age` hours old.
		void Leave(const std::string& name, int age) const
		{
			fs::create_directories(Root);
			std::ofstream(Root / name) << "old";
			fs::last_write_time(Root / name, fs::file_time_type::clock::now() - std::chrono::hours(age));
		}

		fs::path Root;
		std::string Error;
	};
}

TEST_F(FileLogSinkTest, ALineIsOnDiskOnceItIsWritten)
{
	const auto sink = FileLogSink::Open({ .Directory = Root / "logs", .Name = "game" }, Error);
	ASSERT_NE(sink, nullptr) << Error;
	Say(*sink, "hello\nworld");
	EXPECT_NE(Read(sink->File()).find("[INFO] Test: hello\n    world\n"), std::string::npos);
#ifndef _WIN32
	EXPECT_EQ(fs::status(Root / "logs").permissions(), fs::perms::owner_all);
#endif
}

TEST_F(FileLogSinkTest, AFileThatCannotBeOpenedSaysWhy)
{
	fs::create_directories(Root);
	std::ofstream(Root / "taken") << "a file, not a folder";
	EXPECT_EQ(FileLogSink::Open({ .Directory = Root / "taken", .Name = "game" }, Error), nullptr);
	EXPECT_NE(Error.find("taken"), std::string::npos) << Error;
}

TEST_F(FileLogSinkTest, TwoRunsAtOnceKeepSeparateFiles)
{
	const auto game = FileLogSink::Open({ .Directory = Root, .Name = "game" }, Error);
	const auto server = FileLogSink::Open({ .Directory = Root, .Name = "game-server" }, Error);
	ASSERT_NE(game, nullptr);
	ASSERT_NE(server, nullptr);
	EXPECT_NE(game->File(), server->File());
}

TEST_F(FileLogSinkTest, AFullFileIsFollowedByAnotherAndNothingIsLost)
{
	const auto sink = FileLogSink::Open({ .Directory = Root, .Name = "game", .MaxFileBytes = 200 }, Error);
	ASSERT_NE(sink, nullptr) << Error;
	for (int i = 0; i < 8; ++i)
		Say(*sink, std::format("message {}", i));

	ASSERT_GT(Files().size(), 1u);
	std::string all;
	for (const fs::path& file : Files())
	{
		EXPECT_LE(fs::file_size(file), 200u);
		all += Read(file);
	}
	for (int i = 0; i < 8; ++i)
		EXPECT_NE(all.find(std::format("message {}\n", i)), std::string::npos);
}

TEST_F(FileLogSinkTest, ALineLongerThanAFileIsStillWrittenWhole)
{
	const auto sink = FileLogSink::Open({ .Directory = Root, .Name = "game", .MaxFileBytes = 64 }, Error);
	ASSERT_NE(sink, nullptr) << Error;
	const std::string message(300, 'x');
	Say(*sink, message);
	EXPECT_NE(Read(sink->File()).find(message), std::string::npos);
}

TEST_F(FileLogSinkTest, TheOldestOfTheSeriesGoAndNothingElseDoes)
{
	Leave("game-20260101-000000-1-1.log", 3);
	Leave("game-20260102-000000-2-1.log", 2);
	Leave("game-20260103-000000-3-1.log", 1);
	Leave("game-server-20250101-000000-1-1.log", 9);
	Leave("game-2-20250101-000000-1-1.log", 9);
	Leave("game-notes.log", 9);
	Leave("game-20250101-000000-1-1.txt", 9);

	const auto sink = FileLogSink::Open({ .Directory = Root, .Name = "game", .MaxFiles = 3 }, Error);
	ASSERT_NE(sink, nullptr) << Error;

	EXPECT_FALSE(fs::exists(Root / "game-20260101-000000-1-1.log"));
	EXPECT_TRUE(fs::exists(Root / "game-20260102-000000-2-1.log"));
	EXPECT_TRUE(fs::exists(Root / "game-20260103-000000-3-1.log"));
	EXPECT_TRUE(fs::exists(Root / "game-server-20250101-000000-1-1.log"));
	EXPECT_TRUE(fs::exists(Root / "game-notes.log"));
	EXPECT_TRUE(fs::exists(Root / "game-20250101-000000-1-1.txt"));
	EXPECT_TRUE(fs::exists(sink->File()));
}

#ifndef _WIN32
TEST_F(FileLogSinkTest, LinesThatCouldNotBeWrittenAreCountedOnceTheyCanBe)
{
	if (geteuid() == 0)
		GTEST_SKIP() << "root writes to a read-only folder";
	const auto sink = FileLogSink::Open({ .Directory = Root, .Name = "game", .MaxFileBytes = 60 }, Error);
	ASSERT_NE(sink, nullptr) << Error;
	Say(*sink, "kept");
	fs::permissions(Root, fs::perms::owner_read | fs::perms::owner_exec);
	testing::internal::CaptureStderr();
	Say(*sink, "lost 1");
	Say(*sink, "lost 2");
	const std::string said = testing::internal::GetCapturedStderr();
	EXPECT_EQ(std::ranges::count(said, '\n'), 1) << "said once, not once a line: " << said;

	fs::permissions(Root, fs::perms::owner_all);
	Say(*sink, "back");
	std::string all;
	for (const fs::path& file : Files())
		all += Read(file);
	EXPECT_NE(all.find("Test: back\n"), std::string::npos) << all;
	EXPECT_NE(all.find("2 line(s) before this one could not be written"), std::string::npos) << all;
}
#endif
