#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>

// A lock on a file that processes agree on by its path, made when it is not
// there. It goes when the holder does, killed or not, so a file left behind
// locks nothing.
class FileLock
{
public:
    // Waits for a holder that has it alone; any number share it.
    [[nodiscard]] static std::optional<FileLock> Share(const std::filesystem::path& file);
    // Nothing when anyone holds it, in this process or another.
    [[nodiscard]] static std::optional<FileLock> TryExclusive(const std::filesystem::path& file);

    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(FileLock&& other) noexcept;
    ~FileLock();

private:
    explicit FileLock(std::intptr_t handle) : Handle(handle) {}

    static constexpr std::intptr_t kNone = -1;
    std::intptr_t Handle = kNone;
};
