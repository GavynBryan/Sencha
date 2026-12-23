#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class CookedCacheIndex;
struct CookedSourceEntry;

// Deleting what a cook wrote and nothing uses any more. Only a file an index
// entry named is ever deleted, never one found lying in the cooked folder: a
// person may have put it there.

// Drops the entry of every target of each source whose file is gone from
// `assetsRoot`, and returns them.
[[nodiscard]] std::vector<CookedSourceEntry> DropGoneSources(CookedCacheIndex& index,
                                                             const std::filesystem::path& assetsRoot);

// Deletes the files `dropped` named, except those `index` still names and those
// a published world may still load (IsWorldGenerationFile). Call it once the
// index without them is saved, so a process that dies in between leaves files
// too many and never an entry whose files are gone.
void DeleteDroppedArtifacts(std::span<const CookedSourceEntry> dropped, const CookedCacheIndex& index,
                            const std::filesystem::path& assetsRoot);
