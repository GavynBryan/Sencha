#pragma once

#include <cstdint>
#include <limits>

// Which format an asset's bytes are in: the version its kind numbers them by and,
// where a library's own binary form is inside, that library's. Zero when they state none.
struct AssetFormatVersion
{
    std::uint32_t Version = 0;
    std::uint32_t Library = 0;

    bool operator==(const AssetFormatVersion&) const = default;
};

// The formats a build reads of one kind. By default every version, for the kinds whose bytes state none.
struct AssetFormatRange
{
    std::uint32_t Oldest = 0;
    std::uint32_t Newest = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t Library = 0;

    // The one format a build both writes and reads.
    [[nodiscard]] static constexpr AssetFormatRange Only(std::uint32_t version, std::uint32_t library = 0)
    {
        return { .Oldest = version, .Newest = version, .Library = library };
    }

    // Bytes that state no version are left for their loader to judge.
    [[nodiscard]] constexpr bool Reads(AssetFormatVersion format) const
    {
        return format.Version == 0
            || (format.Version >= Oldest && format.Version <= Newest && format.Library == Library);
    }
};
