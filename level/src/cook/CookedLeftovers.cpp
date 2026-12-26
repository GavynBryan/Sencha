#include "CookedLeftovers.h"

#include "CookStepCache.h"
#include "document/FolderEntries.h"
#include "WorldLeftovers.h"

#include <assets/cook/ContentManifestCook.h>
#include <assets/cook/CookPrune.h>
#include <assets/cook/CookedCache.h>
#include <core/assets/ContentFolder.h>
#include <core/assets/ContentManifest.h>
#include <core/logging/Logger.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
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

// What a cooked folder holds besides what its index names: the cook's own files, and folders other steps clear.
bool IsTheCooksOwn(const fs::path& inCooked)
{
    const std::string first = inCooked.begin()->string();
    return first == kCookedCacheIndexFileName || first == kContentManifestFileName || first == kLockFileName
           || first == ".gitkeep" || first == kCookStateFolderName || first == kCookStagingFolder
           || IsInWorldGeneration(inCooked.generic_string());
}

// The files an index names, by their path in the root; a name is also found by its spelling in lower case.
class NamedFiles
{
public:
    explicit NamedFiles(const CookedCacheIndex& index)
    {
        for (const auto& [key, entry] : index.Entries())
            for (const CookedArtifact& artifact : entry.Artifacts)
            {
                const std::string path = fs::path(artifact.FileRelPath).lexically_normal().generic_string();
                ByLowerCase.emplace(LowerCase(path), path);
                Exact.insert(path);
            }
    }

    // Also when the folder spells it otherwise, where Town and town are one file.
    [[nodiscard]] bool Contains(const fs::path& root, const std::string& path) const
    {
        if (Exact.contains(path))
            return true;
        const auto [first, last] = ByLowerCase.equal_range(LowerCase(path));
        std::error_code ec;
        return std::any_of(first, last,
                           [&](const auto& named) { return fs::equivalent(root / path, root / named.second, ec); });
    }

private:
    static std::string LowerCase(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    std::set<std::string> Exact;
    std::multimap<std::string, std::string> ByLowerCase;
};

// Deepest first, so a folder emptied by the one in it goes too.
void DeleteEmptyFolders(std::vector<fs::path> folders)
{
    std::ranges::sort(folders, std::greater{});
    std::error_code ec;
    for (const fs::path& folder : folders)
        if (fs::is_empty(folder, ec))
            (void)fs::remove(folder, ec);
}

// The cooked folder holds what its index names and the cook's own files, so anything else is what an earlier cook
// left: a source that is gone, a file the source no longer makes, an older cooker's layout. An index this build cannot
// read says nothing about which files are needed, and one that names no source here is of a folder that never held
// them.
std::size_t ClearWhatNoEntryNames(const fs::path& root, std::span<const fs::path> contentRoots)
{
    const fs::path cooked = root / kCookedCacheDirName;
    const std::string file = (cooked / kCookedCacheIndexFileName).generic_string();
    CookedCacheIndex index;
    if (!CookedCacheIndex::LoadFromFile(file, index) || !MayHoldSourcesOf(index, contentRoots))
        return 0;
    if (!DropGoneSources(index, contentRoots).empty() && !index.SaveToFile(file))
        return 0;
    const NamedFiles named(index);
    std::size_t deleted = 0;
    std::vector<fs::path> folders;
    std::error_code ec;
    for (const fs::path& path : EntriesUnder(cooked))
    {
        const fs::path inCooked = path.lexically_relative(cooked);
        if (IsTheCooksOwn(inCooked))
            continue;
        if (fs::is_directory(fs::symlink_status(path, ec)))
            folders.push_back(path);
        else if (!named.Contains(root, (fs::path(kCookedCacheDirName) / inCooked).generic_string())
                 && fs::remove(path, ec))
            ++deleted;
    }
    DeleteEmptyFolders(std::move(folders));
    return deleted;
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
            std::size_t deleted = ClearWhatNoEntryNames(root, contentRoots);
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
