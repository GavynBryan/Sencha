#pragma once

#include <core/assets/AssetCatalog.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetPath.h> // IsValidAssetPath, for registry callers
#include <core/assets/AssetRecord.h>
#include <core/assets/AssetRef.h>
#include <core/logging/LoggingProvider.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class AssetRegistry
{
public:
    explicit AssetRegistry(LoggingProvider& logging);

    // Adds a mount over the ones there are, or returns the one `root` already
    // has. What a later mount holds replaces what an earlier one holds under the
    // same path and goes by the same id; docs/assets/architecture.md, "Mounts".
    // Nothing when it would be one more than kMaxContentMounts.
    [[nodiscard]] std::optional<ContentMountId> AddMount(const std::filesystem::path& root);
    // The innermost mount whose root holds `file`, or kNoMount.
    [[nodiscard]] ContentMountId MountHolding(const std::filesystem::path& file) const;
    // Every mount's root, by id; kNoMount's is empty.
    [[nodiscard]] std::span<const std::filesystem::path> Mounts() const { return MountRoots; }

    // False when the record is malformed, its mount already holds its path, an
    // asset of another kind stands there, or its id is another mount's asset's.
    bool Register(const AssetRecord& record);
    // Register, or bring the record its mount already has at the path up to date with
    // `record`: content, hash, data header, and the id when `record` states one. False
    // too when only that id was refused.
    bool RegisterOrUpdate(const AssetRecord& record);

    // Notes an asset of the game's that no mount has. Finding it says its kind, and
    // reading it says why it cannot be read; it holds no path and replaces nothing.
    bool RegisterListed(AssetRecord record);

    // Drops a record and reads what it replaced again; the holders left go by the
    // earliest of them. A path no mount holds keeps answering by the id it had
    // (Find, Current), so what was read before a move keeps resolving.
    bool Unregister(std::string_view path);
    bool Unregister(std::string_view path, ContentMountId mount);

    // Rebinds a registered path to `id`. Idempotent for the same pair; an id
    // already bound to another path is a conflict and is rejected with a
    // warning.
    bool AssignId(std::string_view path, AssetId id);
    // Notes the id `mount`'s asset states. The path goes by it only when no
    // earlier mount holds the path.
    bool AssignIdFromMount(std::string_view path, AssetId id, ContentMountId mount);

    // What one mount holds at `path`, whether or not a later one replaces it.
    [[nodiscard]] const AssetRecord* FindInMount(std::string_view path, ContentMountId mount) const;
    [[nodiscard]] std::vector<const AssetRecord*> HoldersOf(std::string_view path) const { return Catalog.HoldersOf(path); }

    [[nodiscard]] const AssetRecord* FindByPath(std::string_view path) const { return Catalog.FindByPath(path); }
    [[nodiscard]] const AssetRecord* FindById(AssetId id) const { return Catalog.FindById(id); }
    [[nodiscard]] const AssetRecord* Find(const AssetRef& ref) const { return Catalog.Find(ref); }
    // The catalog as it is now, for work on any thread. A copy, made when asked
    // for after a change; until the next change, the same one again.
    [[nodiscard]] std::shared_ptr<const AssetCatalog> CatalogSnapshot() const;
    // For whoever sees an asset's bytes change: a stage that read them before is
    // then known to be out of date (AssetSystem::RecordToRestage).
    void NoteContentChanged(std::string_view path);
    // `ref` as the registry knows its asset now: the asset's path when its id
    // is known, else its id when its path is, and its type when the reference
    // could not state one -- a document can name an asset before anything has
    // told it the kind. A type it does state is kept, so a mismatch stays for
    // whoever asked for that type to see. Anything unknown stays as it was.
    [[nodiscard]] AssetRef Current(AssetRef ref) const;
    [[nodiscard]] bool Contains(std::string_view path) const;

    // Changes whenever a record is added, dropped, updated or rebound to another id.
    [[nodiscard]] std::uint64_t Revision() const { return Revision_; }

    // Read-only enumeration of every registered record (keyed by virtual path).
    // Lets tooling list assets of a kind (e.g. the editor's material picker)
    // without a parallel asset-discovery path. (04-§3)
    [[nodiscard]] const std::unordered_map<std::string, AssetRecord>& Records() const { return Catalog.Records(); }

private:
    [[nodiscard]] bool IsRegistrable(const AssetRecord& record) const;
    void MoveToOverriddenPath(AssetRecord& record) const;
    bool Place(AssetRecord record);
    bool PlaceAmongHolders(AssetRecord& read, AssetRecord record);
    // The id an asset states, or its path's. False when another mount's asset has
    // it; when its own mount's has, the path's next free one.
    [[nodiscard]] bool ChooseId(AssetRecord& record);
    // Makes `read` and all it replaced go by `id`.
    bool BindId(AssetRecord& read, AssetId id);
    [[nodiscard]] const AssetRecord& EarliestHolder(const AssetRecord& read) const;
    [[nodiscard]] AssetRecord* HeldBy(std::string_view path, ContentMountId mount);
    void Changed();

    Logger& Log;
    std::vector<std::filesystem::path> MountRoots{ {} };
    AssetCatalog Catalog;
    mutable std::shared_ptr<const AssetCatalog> Snapshot;
    std::uint64_t Revision_ = 0;
};
