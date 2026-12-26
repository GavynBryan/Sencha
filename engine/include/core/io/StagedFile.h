#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>

// A file written beside the one it is to replace. Until it is published, a reader sees
// what was there before; one dropped unpublished leaves nothing.
class StagedFile
{
public:
    // Nothing when no file can be made beside `target`.
    [[nodiscard]] static std::optional<StagedFile> Beside(std::filesystem::path target);

    StagedFile(StagedFile&& other) noexcept;
    StagedFile& operator=(StagedFile&&) = delete;
    ~StagedFile();

    // Once one has failed the file is closed: no more is written and it is not published.
    [[nodiscard]] bool Append(std::span<const std::byte> bytes);

    // Puts it in the target's place in one step, once its bytes are on the disk: a crash
    // or a power cut leaves the old file or the new one. False when it could not; what
    // was there is then intact.
    [[nodiscard]] bool Publish();

private:
    static constexpr int kClosed = -1;

    StagedFile(std::filesystem::path target, std::filesystem::path staged, int file);

    std::filesystem::path Target;
    std::filesystem::path Staged;
    int File = kClosed;
};
