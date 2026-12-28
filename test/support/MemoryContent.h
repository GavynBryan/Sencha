#pragma once

#include <core/assets/AssetContent.h>

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Asset content held in memory: a loader under test reads no filesystem.
[[nodiscard]] inline std::shared_ptr<const IAssetContent> MemoryContent(std::vector<std::byte> bytes)
{
    class HeldBytes final : public IAssetContent
    {
    public:
        explicit HeldBytes(std::vector<std::byte> bytes)
            : Bytes(std::move(bytes))
        {
        }

        [[nodiscard]] bool Read(std::vector<std::byte>& out, std::string&) const override
        {
            out = Bytes;
            return true;
        }

    private:
        std::vector<std::byte> Bytes;
    };
    return std::make_shared<HeldBytes>(std::move(bytes));
}

[[nodiscard]] inline std::shared_ptr<const IAssetContent> MemoryContent(std::string_view text)
{
    const std::span<const std::byte> bytes = std::as_bytes(std::span(text.data(), text.size()));
    return MemoryContent(std::vector<std::byte>(bytes.begin(), bytes.end()));
}
