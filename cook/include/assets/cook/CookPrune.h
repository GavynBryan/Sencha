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

// Deleting what a cook published and nothing uses any more.

// Whether none of the project's content roots holds the source. False when one
// of them cannot be asked: its drive is away, or it cannot be read. False given no roots.
[[nodiscard]] bool IsSourceGone(std::span<const std::filesystem::path> contentRoots, std::string_view sourceRel);

// False for a cooked folder that none of its sources is beside: it belongs to a packaged game, or to content that is
// not here now, and nothing in it is cleared.
[[nodiscard]] bool MayHoldSourcesOf(const CookedCacheIndex& index, std::span<const std::filesystem::path> contentRoots);

// Drops the entry of every target of each gone source, and returns them.
[[nodiscard]] std::vector<CookedSourceEntry> DropGoneSources(CookedCacheIndex& index,
                                                             std::span<const std::filesystem::path> contentRoots);

// What `dropped` named and nothing needs: not what `index` still names, nor what
// a published world may still load (IsInWorldGeneration).
[[nodiscard]] std::vector<CookedArtifact> UnneededArtifacts(std::span<const CookedSourceEntry> dropped,
                                                            const CookedCacheIndex& index);

// Deletes the files of UnneededArtifacts and says how many. Call it once the index without them is
// saved, so a process that dies in between leaves files too many and never an
// entry whose files are gone.
std::size_t DeleteDroppedArtifacts(std::span<const CookedSourceEntry> dropped, const CookedCacheIndex& index,
                                   const std::filesystem::path& assetsRoot);
