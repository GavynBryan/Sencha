#include "ScopedEnv.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <random>
#include <string>

namespace
{
    // Tests of several checkouts run at once on one machine, and many name their files the same.
    class PrivateTempFolder
    {
    public:
        PrivateTempFolder()
            : Root(std::filesystem::temp_directory_path() / ("sencha_test_" + std::to_string(std::random_device{}())))
        {
            std::filesystem::create_directory(Root);
        }

        ~PrivateTempFolder()
        {
            std::error_code ignored;
            std::filesystem::remove_all(Root, ignored);
        }

        PrivateTempFolder(const PrivateTempFolder&) = delete;
        PrivateTempFolder& operator=(const PrivateTempFolder&) = delete;

        [[nodiscard]] std::string Path() const { return Root.string(); }

    private:
        std::filesystem::path Root;
    };
}

int main(int argc, char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    const PrivateTempFolder folder;
    // What std::filesystem::temp_directory_path reads: the first on POSIX, the other two on Windows.
    const std::string path = folder.Path();
    const ScopedEnv posix("TMPDIR", path.c_str());
    const ScopedEnv windowsFirst("TMP", path.c_str());
    const ScopedEnv windowsSecond("TEMP", path.c_str());
    return RUN_ALL_TESTS();
}
