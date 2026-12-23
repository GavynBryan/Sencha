#include "CookedLeftovers.h"

#include "CookStepCache.h"
#include "project/ProjectFiles.h"

#include <assets/cook/CookPrune.h>
#include <assets/cook/CookedCache.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/Logger.h>

#include <cstddef>
#include <optional>
#include <set>
#include <system_error>

namespace
{
namespace fs = std::filesystem;

constexpr std::string_view kLockFileName = ".lock";

std::vector<fs::path> EntriesOf(const fs::path& folder)
{
    std::vector<fs::path> entries;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        entries.push_back(it->path());
    return entries;
}

std::size_t DeleteAll(const fs::path& path)
{
    std::error_code ec;
    const std::uintmax_t deleted = fs::remove_all(path, ec);
    return ec ? 0 : static_cast<std::size_t>(deleted);
}

// An index this build cannot read says nothing about which files are needed.
std::size_t ClearGoneSources(const fs::path& root)
{
    const fs::path file = root / kCookedCacheDirName / kCookedCacheIndexFileName;
    CookedCacheIndex index;
    if (!CookedCacheIndex::LoadFromFile(file.generic_string(), index))
        return 0;
    const std::vector<CookedSourceEntry> dropped = DropGoneSources(index, root);
    if (dropped.empty() || !index.SaveToFile(file.generic_string()))
        return 0;
    return DeleteDroppedArtifacts(dropped, index, root);
}

std::size_t ClearKeptBakes(const fs::path& root)
{
    const std::vector<fs::path> kept = EntriesOf(root / kCookStateRoot);
    if (kept.empty())
        return 0;
    std::set<fs::path> live;
    for (const fs::path& scene : ListProjectFiles({ &root, 1 }, ".sscene"))
        live.insert(CookStateFolder(root, scene.lexically_relative(root).generic_string()));
    std::size_t deleted = 0;
    for (const fs::path& entry : kept)
        deleted += live.contains(entry) ? DeleteUnusedKeptSteps(entry) : DeleteAll(entry);
    return deleted;
}

std::size_t ClearUnfinishedCooks(const fs::path& root)
{
    std::size_t deleted = 0;
    for (const fs::path& entry : EntriesOf(root / kCookedCacheDirName / kCookStagingFolder))
        deleted += DeleteAll(entry);
    return deleted;
}
} // namespace

std::vector<FileLock> OpenCookedFolders(std::span<const fs::path> contentRoots, Logger& log)
{
    std::vector<FileLock> held;
    for (const fs::path& root : contentRoots)
    {
        const fs::path cooked = root / kCookedCacheDirName;
        std::error_code ec;
        fs::create_directories(cooked, ec);
        if (const std::optional<FileLock> alone = FileLock::TryAlone(cooked / kLockFileName))
            if (const std::size_t deleted = ClearGoneSources(root) + ClearKeptBakes(root) + ClearUnfinishedCooks(root))
                log.Info("Cleared {} files earlier cooks left in '{}'", deleted, cooked.generic_string());
        if (std::optional<FileLock> shared = FileLock::Share(cooked / kLockFileName))
            held.push_back(std::move(*shared));
    }
    return held;
}
