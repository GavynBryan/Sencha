#include <assets/cook/AssetFiles.h>

#include <assets/audio_clip/AudioClipFormat.h>
#include <assets/data/DataAssetHeader.h>
#include <core/assets/AssetIdentity.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/hash/ContentHash.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <core/serialization/BinaryFormat.h>
#include <physics/CollisionFile.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    // Enough of a file of any binary kind to hold its version.
    constexpr std::size_t kVersionPrefixBytes =
        std::max({ sizeof(BinaryHeader), sizeof(SclipFileHeader), kCollisionBackendBytes });

    std::uint32_t DocumentVersion(std::string_view json)
    {
        const std::optional<JsonValue> root = JsonParse(json);
        const JsonValue* version = root && root->IsObject() ? root->Find("version") : nullptr;
        if (version == nullptr || !version->IsNumber())
            return 0;
        constexpr std::uint32_t kNoneReads = std::numeric_limits<std::uint32_t>::max();
        const double stated = version->AsNumber();
        return stated >= 0 && stated < kNoneReads ? static_cast<std::uint32_t>(stated) : kNoneReads;
    }

    std::uint32_t HeaderVersion(std::span<const std::byte> bytes)
    {
        BinaryHeader header;
        if (bytes.size() >= sizeof(header))
            std::memcpy(&header, bytes.data(), sizeof(header));
        return header.Version;
    }

    AssetFormatVersion FormatVersionIn(AssetType type, std::span<const std::byte> bytes)
    {
        switch (type)
        {
        case AssetType::Material:
            return { .Version = DocumentVersion(BytesAsText(bytes)) };
        case AssetType::Collision:
            return { .Version = HeaderVersion(bytes), .Library = CollisionBackendIn(bytes) };
        case AssetType::Audio: // a .sclip, or a .soggclip, which is an OGG and states no version
            return { .Version = LooksLikeSclip(bytes.data(), bytes.size()) ? HeaderVersion(bytes) : 0 };
        case AssetType::CompressedAudio: // a .sogg, an OGG too
        case AssetType::Data:            // versioned by each subtype
            return {};
        default:
            return { .Version = HeaderVersion(bytes) };
        }
    }
}

std::optional<DescribedAssetFile> DescribeAssetFile(std::string assetPath, const std::filesystem::path& file,
                                                    const AssetKindRegistry& kinds)
{
    const AssetType type = kinds.FindTypeByExtension(file.extension().generic_string());
    if (type == AssetType::Unknown)
        return std::nullopt;
    DescribedAssetFile described;
    AssetRecord& record = described.Record;
    record.Type = type;
    record.SourceKind = AssetSourceKind::File;
    record.Path = std::move(assetPath);
    record.Content = LooseFile(file);
    record.Id = ReadStatedAssetId(file).value_or(AssetId{});
    std::vector<std::byte> bytes;
    if (!ReadFileBytes(file, bytes))
        return described;
    record.ContentHash = HashBytes64(bytes);
    if (type == AssetType::Data)
        record.Data = ReadDataAssetHeader(BytesAsText(bytes));
    described.Format = FormatVersionIn(type, bytes);
    return described;
}

bool RegisterAssetFile(std::string_view assetPath, const std::filesystem::path& file, AssetRegistry& registry,
                       const AssetKindRegistry& kinds)
{
    std::optional<DescribedAssetFile> described = DescribeAssetFile(std::string(assetPath), file, kinds);
    if (!described.has_value() || described->Record.ContentHash == 0)
        return false;
    described->Record.Mount = registry.MountHolding(file);
    return registry.RegisterOrUpdate(described->Record);
}

AssetFormatVersion ReadFormatVersion(AssetType type, const std::filesystem::path& file)
{
    std::vector<std::byte> bytes;
    if (!ReadFilePrefix(file, [](std::span<const std::byte>) { return kVersionPrefixBytes; }, bytes))
        return {};
    return FormatVersionIn(type, bytes);
}
