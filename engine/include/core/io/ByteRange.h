#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

// Bytes read by position, wherever they are kept: a file, a buffer, a platform's own store.
class IByteRange
{
public:
    virtual ~IByteRange() = default;

    [[nodiscard]] virtual std::uint64_t Size() const = 0;

    // Fills `out` with what starts at `offset`; false when it could not all be read, and
    // `out` is then unspecified. Called on any thread, and by several at once.
    [[nodiscard]] virtual bool ReadAt(std::uint64_t offset, std::span<std::byte> out) const = 0;
};

// Null when the file cannot be opened. Holds it open, with the size it had then.
[[nodiscard]] std::shared_ptr<const IByteRange> OpenFileRange(const std::filesystem::path& file);
