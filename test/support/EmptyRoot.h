#pragma once

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <system_error>

// A content root with nothing in it, for as long as this lives. Named for the running test, in the folder
// TestMain.cpp gives each test program, so a test may have one at a time.
class EmptyRoot
{
public:
    EmptyRoot()
        : Path(std::filesystem::temp_directory_path()
               / (std::string("empty_root_") + testing::UnitTest::GetInstance()->current_test_info()->name()))
    {
        std::filesystem::create_directories(Path);
    }
    ~EmptyRoot()
    {
        std::error_code ignored;
        std::filesystem::remove_all(Path, ignored);
    }
    EmptyRoot(const EmptyRoot&) = delete;
    EmptyRoot& operator=(const EmptyRoot&) = delete;

    [[nodiscard]] std::string String() const { return Path.string(); }

private:
    std::filesystem::path Path;
};
