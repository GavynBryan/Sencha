#pragma once

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <system_error>

// A folder of its own for each object, gone with it.
class TemporaryFolder
{
public:
    TemporaryFolder()
        : Folder(std::filesystem::temp_directory_path() / ("sencha_folder_" + std::to_string(std::random_device{}())))
    {
        std::filesystem::create_directories(Folder);
    }
    ~TemporaryFolder()
    {
        std::error_code ec;
        std::filesystem::remove_all(Folder, ec);
    }
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;

    void Write(std::string_view relative, std::string_view text) const
    {
        const std::filesystem::path file = Folder / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
    }

    const std::filesystem::path Folder;
};
