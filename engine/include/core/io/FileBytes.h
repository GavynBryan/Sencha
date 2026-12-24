#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

// Reads a whole file into `out` as bytes. False when the file cannot be
// opened or fully read; `out` is unspecified then. An empty file reads as
// true with an empty vector.
[[nodiscard]] bool ReadFileBytes(const std::filesystem::path& path,
                                 std::vector<std::byte>& out);

// Reads from the start until `wanted`, given what was read, asks no more; never past what it asked or the end.
[[nodiscard]] bool ReadFilePrefix(const std::filesystem::path& path,
                                  const std::function<std::size_t(std::span<const std::byte>)>& wanted,
                                  std::vector<std::byte>& out);

// The bytes of a text file, which `bytes` goes on holding.
[[nodiscard]] inline std::string_view BytesAsText(std::span<const std::byte> bytes)
{
    return { reinterpret_cast<const char*>(bytes.data()), bytes.size() };
}

// Writes `bytes` as the whole file, replacing what was there in one step: a
// reader, a crash or a power cut part way through sees the old file or the new
// one. False when it could not; what was there is then intact.
[[nodiscard]] bool WriteFileBytes(const std::filesystem::path& path,
                                  std::span<const std::byte> bytes);
[[nodiscard]] bool WriteFileText(const std::filesystem::path& path, std::string_view text);
// WriteFileText, first making the folders above the file that are not there yet.
[[nodiscard]] bool WriteFileTextMakingFolders(const std::filesystem::path& path, std::string_view text);
