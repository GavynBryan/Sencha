#pragma once

#include <core/assets/AssetContent.h>
#include <core/assets/AssetId.h>
#include <core/assets/AssetPath.h> // re-exports IsValidAssetPath for registry callers
#include <core/assets/AssetRef.h>
#include <core/assets/AssetRefCodec.h>
#include <core/logging/LoggingProvider.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class AssetKindRegistry;

// Where a mount stands among the mounts: the later of two that hold one asset
// is the one read.
struct ContentMountId
{
    std::uint32_t Value = 0;

    auto operator<=>(const ContentMountId&) const = default;
};

// What is registered outside every mount; every mount is read over it.
inline constexpr ContentMountId kNoMount{};

struct AssetRecord
{
    AssetType Type = AssetType::Unknown;
    AssetSourceKind SourceKind = AssetSourceKind::Unknown;

    std::string Path{};
    std::shared_ptr<const IAssetContent> Content{};

    // Stable identity (docs/assets/pipeline.md, Decision A). Registered with the
    // id the asset states; held with the one it goes by, which an earlier mount
    // at the same path decides. Ids never participate in equivalence checks.
    AssetId Id{};
    // The registry's: what Id was registered as.
    AssetId StatedId{};

    uint64_t ContentHash = 0;
    uint32_t Version = 1;

    ContentMountId Mount = kNoMount;
    // The asset of an earlier mount this one replaces, wherever that asset stands
    // when this registers. One not registered by then is not replaced.
    AssetId Overrides{};
};

class AssetRegistry
{
public:
    explicit AssetRegistry(LoggingProvider& logging);

    // Adds a mount over the ones there are, or returns the one `root` already
    // has. What a later mount holds replaces what an earlier one holds under the
    // same path and goes by the same id; docs/assets/architecture.md, "Mounts".
    ContentMountId AddMount(const std::filesystem::path& root);
    // The innermost mount whose root holds `file`, or kNoMount.
    [[nodiscard]] ContentMountId MountHolding(const std::filesystem::path& file) const;
    // Every mount's root, by id; kNoMount's is empty.
    [[nodiscard]] std::span<const std::filesystem::path> Mounts() const { return MountRoots; }

    // False when the record is malformed, its mount already holds its path, an
    // asset of another kind stands there, or its id is another mount's asset's.
    bool Register(const AssetRecord& record);
    bool RegisterOrVerify(const AssetRecord& record);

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
    // Every mount's record for `path`, the one that is read first.
    [[nodiscard]] std::vector<const AssetRecord*> HoldersOf(std::string_view path) const;

    [[nodiscard]] const AssetRecord* FindByPath(std::string_view path) const;
    [[nodiscard]] const AssetRecord* FindById(AssetId id) const;
    // The record `ref` names: by its id when the id is known, else by its path.
    [[nodiscard]] const AssetRecord* Find(const AssetRef& ref) const;
    // Where every asset named by id is now, as a snapshot that never changes and
    // so may be read on any thread. Built when asked for after the registry
    // changed; until then, the same snapshot again.
    [[nodiscard]] std::shared_ptr<const AssetPathsById> PathsById() const;
    // `ref` as the registry knows its asset now: the asset's path when its id
    // is known, else its id when its path is, and its type when the reference
    // could not state one -- a document can name an asset before anything has
    // told it the kind. A type it does state is kept, so a mismatch stays for
    // whoever asked for that type to see. Anything unknown stays as it was.
    [[nodiscard]] AssetRef Current(AssetRef ref) const;
    [[nodiscard]] bool Contains(std::string_view path) const;

    // Changes whenever a record is added, dropped or rebound to another id.
    [[nodiscard]] std::uint64_t Revision() const { return Revision_; }

    // Read-only enumeration of every registered record (keyed by virtual path).
    // Lets tooling list assets of a kind (e.g. the editor's material picker)
    // without a parallel asset-discovery path. (04-§3)
    [[nodiscard]] const std::unordered_map<std::string, AssetRecord>& Records() const
    {
        return RecordsByPath;
    }

private:
    friend bool ScanAssetsDirectory(std::string_view rootDirectory,
                                    AssetRegistry& registry,
                                    const AssetKindRegistry& kinds);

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
    void Changed();

    Logger& Log;
    std::vector<std::filesystem::path> MountRoots{ {} };
    // The record that is read, by path.
    std::unordered_map<std::string, AssetRecord> RecordsByPath;
    // What later mounts replaced, earliest first; only paths that have any.
    std::unordered_map<std::string, std::vector<AssetRecord>> Replaced;
    mutable std::shared_ptr<const AssetPathsById> PathsSnapshot;
    std::unordered_map<AssetId, const AssetRecord*> RecordsById;
    // Paths unregistered this session, and the ids they went by.
    std::unordered_map<std::string, AssetId> FormerIds;
    std::uint64_t Revision_ = 0;
};

// IsValidAssetPath lives in <core/assets/AssetPath.h> (included above) so
// low-level data validators can use it without depending on this header.

// Registers one file as the scan would: by its extension's kind, under the id it
// states, in the mount that holds it. False when no kind claims it or the
// registry refuses it.
bool RegisterAssetFile(std::string_view assetPath,
                       const std::filesystem::path& file,
                       AssetRegistry& registry,
                       const AssetKindRegistry& kinds);

// Registers every file under `rootDirectory` whose extension a registered kind
// claims. `kinds` is the only extension table: a kind that is scanned but not
// loadable (Scene) still registers its extension, so classification and
// loadability stay separate questions.
bool ScanAssetsDirectory(std::string_view rootDirectory,
                         AssetRegistry& registry,
                         const AssetKindRegistry& kinds);

// Registers the artifacts <assetsRoot>/.cooked/index.json lists under their
// virtual paths and ids, which physical layout cannot express (asset://x.png
// serves .stex bytes). Skips paths the root's mount has; returns how many it added.
int RegisterCookedAssets(std::string_view assetsRoot, AssetRegistry& registry);

// Name of the cooked-asset cache directory under an assets root
// (docs/assets/pipeline.md, Decision B). The directory scanner skips it —
// cooked artifacts are registered by the import-on-demand driver under
// their intended virtual paths, never discovered by extension.
inline constexpr std::string_view kCookedCacheDirName = ".cooked";

// A folder whose name begins with a dot holds no content -- the cook's cache,
// the project's trash, version control -- and no walk over content enters it.
[[nodiscard]] bool IsHiddenContentFolder(const std::filesystem::path& folder);
