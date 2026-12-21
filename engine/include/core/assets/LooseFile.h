#pragma once

#include <core/assets/AssetContent.h>

#include <filesystem>
#include <memory>

struct AssetRecord;

// Asset content that is a file of its own, read whole each time it is asked for,
// so a record made once reads what the file says now.
[[nodiscard]] std::shared_ptr<const IAssetContent> LooseFile(std::filesystem::path file);

// The file behind a record, for tools that edit or watch sources. Empty when its
// content is not a file of its own; a loader has no use for it.
[[nodiscard]] std::filesystem::path LooseFileOf(const AssetRecord& record);
