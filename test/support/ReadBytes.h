#pragma once

#include <core/io/FileBytes.h>

#include <cstddef>
#include <filesystem>
#include <vector>

// The whole of a file a test wrote or cooked; empty when there is none.
[[nodiscard]] inline std::vector<std::byte> ReadBytes(const std::filesystem::path& path)
{
    std::vector<std::byte> bytes;
    if (!ReadFileBytes(path, bytes))
        bytes.clear();
    return bytes;
}
