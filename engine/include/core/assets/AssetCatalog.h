#pragma once

#include <core/assets/AssetRecord.h>

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Every asset record and how one is found. AssetRegistry keeps one and changes
// it; a copy it hands out never changes, so any thread may read it.
class AssetCatalog
{
public:
    AssetCatalog() = default;
    AssetCatalog(const AssetCatalog& other);
    AssetCatalog& operator=(const AssetCatalog&) = delete;

    // What a mount holds, else what a package only lists.
    [[nodiscard]] const AssetRecord* FindByPath(std::string_view path) const;
    [[nodiscard]] const AssetRecord* FindById(AssetId id) const;
    // The record `ref` names: by its id when the id is known, else by its path,
    // else by a path the asset had before it moved.
    [[nodiscard]] const AssetRecord* Find(const AssetRef& ref) const;
    // Every mount's record for `path`, the one that is read first.
    [[nodiscard]] std::vector<const AssetRecord*> HoldersOf(std::string_view path) const;

    [[nodiscard]] const std::unordered_map<std::string, AssetRecord>& Records() const { return RecordsByPath; }

private:
    friend class AssetRegistry;

    // The record that is read, by path.
    std::unordered_map<std::string, AssetRecord> RecordsByPath;
    // What later mounts replaced, earliest first; only paths that have any.
    std::unordered_map<std::string, std::vector<AssetRecord>> Replaced;
    // Assets of a package that is not mounted, by path, and the paths by id.
    std::unordered_map<std::string, AssetRecord> OnlyListed;
    std::unordered_map<AssetId, std::string> OnlyListedPaths;
    // Into RecordsByPath, whose elements never move.
    std::unordered_map<AssetId, const AssetRecord*> RecordsById;
    // Paths unregistered this session, and the ids they went by.
    std::unordered_map<std::string, AssetId> FormerIds;
};
