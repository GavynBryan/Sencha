#include "CookedLeftovers.h"

#include "CookStepCache.h"
#include "document/FolderEntries.h"
#include "WorldLeftovers.h"

#include <assets/cook/ContentManifestCook.h>
#include <assets/cook/CookPrune.h>
#include <assets/cook/CookedCache.h>
#include <core/assets/ContentFolder.h>
#include <core/logging/Logger.h>

#include <cstddef>
#include <optional>
#include <string>
#include <system_error>

namespace
{
namespace fs = std::filesystem;

constexpr std::string_view kLockFileName = ".lock";

std::size_t DeleteAll(const fs::path& path)
{
    std::error_code ec;
    const std::uintmax_t deleted = fs::remove_all(path, ec);
    return ec ? 0 : static_cast<std::size_t>(deleted);
}

// An index this build cannot read says nothing about which files are needed, and
// one that names no source here is of a folder that never held them.
std::size_t ClearGoneSources(const fs::path& root, std::span<const fs::path> contentRoots)
{
    const fs::path file = root / kCookedCacheDirName / kCookedCacheIndexFileName;
    CookedCacheIndex index;
    if (!CookedCacheIndex::LoadFromFile(file.generic_string(), index))
        return 0;
    const std::vector<CookedSourceEntry> dropped = DropGoneSources(index, contentRoots);
    if (dropped.empty() || index.Size() == 0 || !index.SaveToFile(file.generic_string()))
        return 0;
    return DeleteDroppedArtifacts(dropped, index, root);
}

std::size_t ClearKeptBakes(const fs::path& root, std::span<const fs::path> contentRoots)
{
    std::size_t deleted = 0;
    for (const fs::path& entry : EntriesOf(root / kCookedCacheDirName / kCookStateFolderName))
    {
        const std::optional<std::string> source = SourceOfCookState(entry);
        deleted += source && !IsSourceGone(contentRoots, *source) ? DeleteSurplusKeptSteps(entry) : DeleteAll(entry);
    }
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

std::vector<FileLock> ClearAndHoldCookedFolders(std::span<const fs::path> contentRoots, Logger& log)
{
    std::vector<FileLock> held;
    for (const fs::path& root : contentRoots)
    {
        const fs::path cooked = root / kCookedCacheDirName;
        std::error_code ec;
        if (!fs::is_directory(root, ec)) // made here, a root whose drive is away would look like an empty one
            continue;
        fs::create_directories(cooked, ec);
        if (const std::optional<FileLock> alone = FileLock::TryExclusive(cooked / kLockFileName))
        {
            std::size_t deleted = ClearGoneSources(root, contentRoots);
            deleted += ClearOldWorldCopies(root, contentRoots, log);
            deleted += ClearKeptBakes(root, contentRoots);
            deleted += ClearUnfinishedCooks(root);
            if (deleted > 0)
            {
                log.Info("Cleared {} files earlier cooks left in '{}'", deleted, cooked.generic_string());
                (void)RefreshContentManifest(root, log);
            }
        }
        if (std::optional<FileLock> shared = FileLock::Share(cooked / kLockFileName))
            held.push_back(std::move(*shared));
        else
            log.Warn("'{}' cannot be locked, so another editor may clear it while this one has it open",
                     cooked.generic_string());
    }
    return held;
}
