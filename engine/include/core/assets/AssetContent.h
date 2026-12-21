#pragma once

#include <cstddef>
#include <vector>

struct AssetRecord;

// The bytes behind one asset, wherever its mount keeps them. A record carries
// its own, so reading one asks nothing of the registry or the mount.
class IAssetContent
{
public:
    virtual ~IAssetContent() = default;

    // Called from asset-loader work stages, on any thread, and by several at
    // once. False when the bytes cannot be read; `out` is then unspecified.
    [[nodiscard]] virtual bool Read(std::vector<std::byte>& out) const = 0;
};

// False for a record with nothing to read, such as a procedural asset's.
[[nodiscard]] bool ReadAssetBytes(const AssetRecord& record, std::vector<std::byte>& out);
