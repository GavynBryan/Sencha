#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class CookedCacheIndex;
struct CookedArtifact;
struct CookedSourceEntry;

// Deleting what a cook wrote and nothing uses any more. Only a file an index
// entry named is ever deleted, never one found lying in the cooked folder: a
// person may have put it there.

// Drops the entry of every target of each source whose file is gone from
// `assetsRoot`, and returns them.
[[nodiscard]] std::vector<CookedSourceEntry> DropGoneSources(CookedCacheIndex& index,
                                                             const std::filesystem::path& assetsRoot);

// What `dropped` named and nothing needs: not what `index` still names, nor what
// a published world may still load (IsInWorldGeneration).
[[nodiscard]] std::vector<CookedArtifact> UnneededArtifacts(std::span<const CookedSourceEntry> dropped,
                                                            const CookedCacheIndex& index);

// Deletes the files of UnneededArtifacts and says how many. Call it once the index without them is
// saved, so a process that dies in between leaves files too many and never an
// entry whose files are gone.
std::size_t DeleteDroppedArtifacts(std::span<const CookedSourceEntry> dropped, const CookedCacheIndex& index,
                                   const std::filesystem::path& assetsRoot);
