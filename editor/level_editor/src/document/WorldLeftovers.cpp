#include "WorldLeftovers.h"

#include "FolderEntries.h"
#include "PublishedCook.h"

#include "project/ProjectFiles.h"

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

constexpr std::string_view kWorldExtension = ".sworld";
constexpr std::string_view kCookedWorldExtension = ".swmap";
// How worlds were published before .swmap. Nothing reads one.
constexpr std::string_view kRetiredWorldSuffix = ".sworld.json";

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

// Absent when a content root cannot be read, so a world that is not found may still be there.
std::optional<std::set<std::string>> WorldsOf(std::span<const fs::path> contentRoots)
{
    std::error_code ec;
    if (!std::ranges::all_of(contentRoots, [&](const fs::path& root) { return fs::is_directory(root, ec); }))
        return std::nullopt;
    std::set<std::string> worlds;
    for (const ProjectFile& file : ScanProjectFilesOfExtension(contentRoots, kWorldExtension))
        worlds.insert(file.FilePath.stem().string());
    return worlds;
}

// A cooked folder that none of its sources is beside belongs to a packaged game, or to content that is not here now.
bool HoldsSourcesOf(const CookedCacheIndex& index, std::span<const fs::path> contentRoots)
{
    return std::ranges::any_of(index.Entries(), [&](const auto& cooked) {
        return !IsSourceGone(contentRoots, cooked.first.Source);
    });
}

std::size_t DeleteFiles(std::span<const fs::path> files)
{
    std::error_code ec;
    return static_cast<std::size_t>(std::ranges::count_if(files, [&](const fs::path& file) { return fs::remove(file, ec); }));
}

// A world that is gone loses its .swmap first, and so loads nothing from then on.
std::size_t DeleteWorldsWithoutASource(const fs::path& cooked, const std::optional<std::set<std::string>>& worlds)
{
    std::vector<fs::path> unneeded;
    for (const fs::path& file : EntriesOf(cooked / "worlds"))
        if (file.filename().string().ends_with(kRetiredWorldSuffix)
            || (worlds && file.extension() == kCookedWorldExtension && !worlds->contains(file.stem().string())))
            unneeded.push_back(file);
    return DeleteFiles(unneeded);
}

// As asset paths, like the index names them.
std::map<std::string, fs::path> CopiesNoWorldLoads(const fs::path& root, const fs::path& cooked, Logger& log)
{
    std::map<std::string, fs::path> unneeded;
    for (const auto& [world, files] : FindZoneCopies(cooked))
    {
        const std::optional<std::set<std::string>> loaded = AssetsAPublishedWorldLoads(root, world, log);
        if (!loaded)
        {
            log.Warn("The cooked world '{}' cannot be read whole, so old copies of its zones stay. Cook it again", world);
            continue;
        }
        for (const fs::path& file : files)
            if (std::string asset = AssetPathOf(file.lexically_relative(cooked).generic_string()); !loaded->contains(asset))
                unneeded.emplace(std::move(asset), file);
    }
    return unneeded;
}

// A zone whose cook the world never came to load is cooked again.
bool ForgetCooksOf(const std::map<std::string, fs::path>& unneeded, CookedCacheIndex& index, const std::string& indexFile)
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
    if (!CookedCacheIndex::LoadFromFile(indexFile, index) || !HoldsSourcesOf(index, contentRoots))
        return 0;
    std::size_t deleted = DeleteWorldsWithoutASource(cooked, WorldsOf(contentRoots));
    const std::map<std::string, fs::path> unneeded = CopiesNoWorldLoads(root, cooked, log);
    if (!ForgetCooksOf(unneeded, index, indexFile))
        return deleted;
    for (const auto& [asset, file] : unneeded)
    {
        deleted += DeleteFiles({ &file, 1 });
        DeleteEmptyFoldersAbove(file);
    }
    return deleted;
}
