#pragma once

#include <core/assets/AssetRecord.h>

#include <string_view>

// What the text of an .sdata document declares of itself, read without the
// subtype being registered or the document being valid. Empty when the text is
// not a data asset envelope.
[[nodiscard]] DataAssetHeader ReadDataAssetHeader(std::string_view json);
