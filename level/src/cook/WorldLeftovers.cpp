#include "WorldLeftovers.h"

#include "document/FolderEntries.h"
#include "PublishedCook.h"

#include <assets/cook/CookPrune.h>
#include <assets/cook/CookedCache.h>
#include <assets/runtime/ContentMount.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/Logger.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace
{
namespace fs = std::filesystem;

using FilesByWorld = std::map<std::string, std::vector<fs::path>>;

FilesByWorld FindZoneCopies(const fs::path& cooked)
{
    FilesByWorld copies;
    std::error_code ec;
    for (const fs::path& path : EntriesUnder(cooked))
        if (path.filename() == fs::path(kWorldGenerationsFolder) && fs::is_directory(path, ec))
            for (const fs::path& world : EntriesOf(path))
                std::ranges::copy_if(EntriesUnder(world),
                                     std::back_inserter(copies[world.filename().string()]),
                                     [&ec](const fs::path& file) { return fs::is_regular_file(file, ec); });
    return copies;
}

// A cooked folder that none of its sources is beside belongs to a packaged game, or to content that is not here now.
bool MayHoldSourcesOf(const CookedCacheIndex& index, std::span<const fs::path> contentRoots)
{
    return std::ranges::any_of(index.Entries(), [&](const auto& cooked) {
        return !IsSourceGone(contentRoots, cooked.first.Source);
    });
}

// As asset paths, like the index names them.
std::map<std::string, fs::path> CopiesNoWorldLoads(const fs::path& root, const fs::path& cooked, Logger& log)
{
    std::map<std::string, fs::path> unneeded;
    for (const auto& [world, files] : FindZoneCopies(cooked))
    {
        const std::optional<std::set<fs::path>> loaded = FilesAPublishedWorldLoads(root, world, log);
        if (!loaded)
        {
            log.Warn("The cooked world '{}' cannot be read whole, so old copies of its zones stay. Cook it again", world);
            continue;
        }
        for (const fs::path& file : files)
        {
            std::error_code ec;
            const fs::path canonical = fs::weakly_canonical(file, ec);
            if (!ec && !loaded->contains(canonical))
                unneeded.emplace(AssetPathOf(file.lexically_relative(cooked).generic_string()), file);
        }
    }
    return unneeded;
}

// A zone whose cook the world never came to load is cooked again. True once no saved entry names an unneeded file.
bool DropEntriesNaming(const std::map<std::string, fs::path>& unneeded, CookedCacheIndex& index, const std::string& indexFile)
{
    std::vector<CookedEntryKey> forgotten;
    for (const auto& [key, entry] : index.Entries())
        if (std::ranges::any_of(entry.Artifacts, [&](const CookedArtifact& artifact) { return unneeded.contains(artifact.Path); }))
            forgotten.push_back(key);
    for (const CookedEntryKey& key : forgotten)
        index.Erase(key);
    return forgotten.empty() || index.SaveToFile(indexFile);
}

void DeleteEmptyFoldersAbove(const fs::path& file)
{
    std::error_code ec;
    for (fs::path folder = file.parent_path(); IsInWorldGeneration(folder.generic_string()); folder = folder.parent_path())
        if (!fs::is_empty(folder, ec) || ec || !fs::remove(folder, ec))
            return;
}
} // namespace

std::size_t ClearOldWorldCopies(const fs::path& root, std::span<const fs::path> contentRoots, Logger& log)
{
    const fs::path cooked = ResolveContentRoot(root).Cooked;
    const std::string indexFile = (cooked / kCookedCacheIndexFileName).generic_string();
    CookedCacheIndex index;
    if (!CookedCacheIndex::LoadFromFile(indexFile, index) || !MayHoldSourcesOf(index, contentRoots))
        return 0;
    const std::map<std::string, fs::path> unneeded = CopiesNoWorldLoads(root, cooked, log);
    if (!DropEntriesNaming(unneeded, index, indexFile))
        return 0;
    std::size_t deleted = 0;
    std::error_code ec;
    for (const auto& [asset, file] : unneeded)
    {
        deleted += fs::remove(file, ec) ? 1 : 0;
        DeleteEmptyFoldersAbove(file);
    }
    return deleted;
}
