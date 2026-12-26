#pragma once

#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>
#include <core/assets/ContentFolder.h>

#include <compare>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

class JsonValue;

//=============================================================================
// Cooked-asset cache index (docs/assets/pipeline.md, Decision B)
//
// The index lives at <assets-root>/.cooked/index.json and maps each source
// file (by assets-root-relative path) to the hash its outputs were cooked
// from and the set of artifacts that cook produced. Keying is explicitly
// source → *set of outputs*: one glTF/.blend source yields several meshes
// today and skeletons/clips later (Decisions B, J, O). A source cooked for
// several targets, as a level is by itself and in each world that places it,
// has an entry for each.
//
// Freshness is decided by the import-on-demand driver, not here: an entry
// is fresh when its recorded hash matches the source bytes on disk and
// every artifact file still exists. A corrupt or missing index is a cold
// cache, never an error — everything recooks.
//=============================================================================

// `pathInCookedFolder` as a path in its content root.
[[nodiscard]] inline std::string CookedFilePath(std::string_view pathInCookedFolder)
{
    return std::string(kCookedCacheDirName).append("/").append(pathInCookedFolder);
}

struct CookedArtifact
{
    // Virtual asset path the artifact registers under ("asset://...").
    std::string Path;

    // Physical location, relative to the assets root. Always under
    // .cooked/ — the driver rejects imports that write anywhere else.
    std::string FileRelPath;

    AssetType Type = AssetType::Unknown;

    // HashBytes64 of the artifact file's contents, recorded when the cook
    // wrote it, so registration reuses it instead of re-reading the artifact
    // every launch. 0 = unknown (pre-hash index entry); registration falls
    // back to hashing the file and upgrades the entry.
    uint64_t ContentHash = 0;
    // The id it goes by, named by CookedArtifactId when its entry is put.
    AssetId Id{};
};

// One extra source a cook read beyond its root file: a stylesheet a document
// imports, an include a shader pulls in. Recorded so freshness covers it -- both
// the stat accelerator and the content hash treat these exactly like the root.
struct CookedAdditionalSource
{
    // Assets-root-relative, generic separators.
    std::string RelPath;

    // Freshness accelerator, same contract as the root's: matching size and
    // mtime means the bytes are not read, and any mismatch falls through to the
    // content hash. 0/0 = unknown, or the file was missing when cooked.
    uint64_t Size = 0;
    int64_t MTime = 0;
};

struct CookedSourceEntry
{
    // Source file, relative to the assets root, generic separators.
    std::string SourceRelPath;

    // Where this cook of the source publishes, when it could publish in more
    // than one place. Empty for an importer.
    std::string Target{};

    // Producer-owned identity of every input that affects these artifacts.
    // File importers use the source and meta content hash; document cooks also
    // include resolved assets, cook settings, and dependency fingerprints.
    uint64_t InputFingerprint = 0;

    // The producing importer's CookIdentity; a different one makes the entry
    // stale. 0 for document-cook entries, which never compare it.
    uint64_t CookIdentity = 0;

    // Size and last-write time (filesystem clock ticks) of the source file
    // when it was cooked. A freshness accelerator only: when both match the
    // file on disk, the driver skips reading the source bytes; on any
    // mismatch the content hash stays the ground truth. 0 = unknown.
    uint64_t SourceSize = 0;
    int64_t SourceMTime = 0;

    // Same accelerator for the "<source>.meta" import-settings sidecar
    // (absent sidecar records 0/0, matching a still-absent sidecar).
    uint64_t MetaSize = 0;
    int64_t MetaMTime = 0;

    // Sources beyond the root that this cook consumed, in the order the
    // importer reported them -- the order matters, because InputFingerprint
    // mixes their hashes in it.
    std::vector<CookedAdditionalSource> AdditionalSources{};

    std::vector<CookedArtifact> Artifacts;

    // The id the source states; when it states none, Put gives it its path's.
    AssetId SourceId{};
};

// An index of another version is a cold cache. Why each version moved is in
// docs/assets/pipeline.md.
inline constexpr uint32_t kCookedCacheIndexVersion = 11;

// The id an artifact goes by: its source's, a part's ("#anim:Walk"), or else
// its own path's (docs/assets/pipeline.md, Decision A).
[[nodiscard]] AssetId CookedArtifactId(std::string_view sourcePath, AssetId source, std::string_view artifactPath);

// Names the entry's source id -- its path's, when the source states none --
// and every artifact's (CookedArtifactId). Idempotent.
void NameCookedIds(CookedSourceEntry& entry);

// The index's name inside <assets-root>/.cooked/. Part of the cache's contract
// rather than a detail of whoever writes it: the hot reloader reads the same
// file to find which cooks read an edited input.
inline constexpr std::string_view kCookedCacheIndexFileName = "index.json";

// Where cooks put files together before they publish them, inside <assets-root>/.cooked/.
inline constexpr std::string_view kCookStagingFolder = ".staging";

// A world cook publishes each zone in a folder of its own under this one, by
// content, and its world names the ones it loads.
inline constexpr std::string_view kWorldGenerationsFolder = "_world-generations";
[[nodiscard]] bool IsInWorldGeneration(std::string_view fileOrTarget);

struct CookedEntryKey
{
    std::string Source;
    std::string Target;

    friend auto operator<=>(const CookedEntryKey&, const CookedEntryKey&) = default;
};

class CookedCacheIndex
{
public:
    [[nodiscard]] const CookedSourceEntry* Find(std::string_view sourceRelPath, std::string_view target = {}) const;

    // The entry of every target the source was cooked for.
    [[nodiscard]] std::vector<const CookedSourceEntry*> OfSource(std::string_view sourceRelPath) const;

    // Inserts or replaces the entry for the source and target it names, its
    // ids named (NameCookedIds).
    void Put(CookedSourceEntry entry);

    // Drops the entries of every target of a source. The caller deletes the
    // artifact files; the index only tracks them (it never touches the
    // filesystem). No-op if absent.
    void Erase(std::string_view sourceRelPath);
    void Erase(const CookedEntryKey& key);

    // By source, then target.
    [[nodiscard]] const std::map<CookedEntryKey, CookedSourceEntry>& Entries() const { return ByKey; }

    [[nodiscard]] std::size_t Size() const { return ByKey.size(); }

    // JSON round trip. Hashes serialize as 16-digit hex strings — JSON
    // numbers are doubles and cannot carry 64 bits. Serialization orders
    // sources by path so the index diffs deterministically.
    [[nodiscard]] JsonValue ToJson() const;
    [[nodiscard]] static bool FromJson(const JsonValue& root,
                                       CookedCacheIndex& out,
                                       std::string* error = nullptr);

    [[nodiscard]] static bool LoadFromFile(std::string_view path,
                                           CookedCacheIndex& out,
                                           std::string* error = nullptr);
    [[nodiscard]] bool SaveToFile(std::string_view path) const;

private:
    std::map<CookedEntryKey, CookedSourceEntry> ByKey;
};
