#pragma once

#include <core/assets/AssetCatalog.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRef.h>

#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The asset `ref` names, read and decoded, for a kind that no cache holds. Absent when it cannot be, with
// the asset and the reason in `fault`. Any thread.
template <typename T>
[[nodiscard]] std::optional<T> ReadDecodedAsset(const AssetRef& ref, const AssetCatalog& catalog,
                                                bool (*decode)(std::span<const std::byte>, T&, std::string*),
                                                std::string& fault)
{
    const auto refuse = [&](std::string_view reason) {
        fault = std::format("'{}' was not loaded: {}", ref.Path, reason);
        return std::nullopt;
    };
    const AssetRecord* record = catalog.Find(ref);
    if (record == nullptr)
        return refuse("no mounted content root has it");
    if (record->Type != ref.Type)
        return refuse(std::format("it is a {}, not a {}", AssetTypeToString(record->Type), AssetTypeToString(ref.Type)));
    std::vector<std::byte> bytes;
    if (!ReadAssetBytes(*record, bytes))
        return refuse("it cannot be read");
    T decoded;
    std::string error;
    if (!decode(bytes, decoded, &error))
        return refuse(error);
    return decoded;
}
