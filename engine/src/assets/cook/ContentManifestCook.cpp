#include <assets/cook/ContentManifestCook.h>

#include <assets/cook/AssetFiles.h>
#include <assets/cook/CookedCache.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetPath.h>
#include <core/assets/ContentFolder.h>
#include <core/hash/ContentHash.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>

#include <map>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace
{
    namespace fs = std::filesystem;

    class ContentListing
    {
    public:
        ContentListing(const fs::path& contentRoot, Logger& log)
            : Root(contentRoot)
            , Log(log)
        {
        }

        // Each file is the asset at its path in `folder`. `skipped` names files by their path in the root.
        bool AddFolder(const fs::path& folder, const std::set<std::string>& skipped)
        {
            const std::error_code stopped = VisitContentFiles(folder, [&](const fs::path& file) {
                std::string blob = file.lexically_relative(Root).generic_string();
                if (!skipped.contains(blob))
                    AddFile(AssetPathOf(file.lexically_relative(folder).generic_string()), file, std::move(blob));
            });
            if (stopped)
                Log.Error("cannot list '{}': {}", folder.generic_string(), stopped.message());
            return !stopped;
        }

        void AddArtifact(const CookedArtifact& artifact)
        {
            const fs::path file = Root / artifact.FileRelPath;
            std::error_code ec;
            if (!fs::is_regular_file(file, ec))
                return;
            ContentManifestEntry entry{ .Path = artifact.Path,
                                        .Type = artifact.Type,
                                        .Id = artifact.Id,
                                        .Format = ReadFormatVersion(artifact.Type, file),
                                        .ContentHash = artifact.ContentHash,
                                        .Blob = artifact.FileRelPath };
            if (entry.ContentHash == 0 && !HashFileContents(file.generic_string(), entry.ContentHash))
                Log.Warn("could not read '{}'", file.generic_string());
            ByPath.try_emplace(artifact.Path, std::move(entry));
        }

        [[nodiscard]] std::vector<ContentManifestEntry> Take()
        {
            std::vector<ContentManifestEntry> entries;
            entries.reserve(ByPath.size());
            for (auto& [path, entry] : ByPath)
                entries.push_back(std::move(entry));
            return entries;
        }

    private:
        void AddFile(std::string assetPath, const fs::path& file, std::string blob)
        {
            std::optional<DescribedAssetFile> described =
                DescribeAssetFile(std::move(assetPath), file, BuiltinAssetKindRegistry());
            if (!described)
                return;
            AssetRecord& record = described->Record;
            if (record.ContentHash == 0)
                Log.Warn("could not read '{}'", file.generic_string());
            ByPath.try_emplace(record.Path, ContentManifestEntry{ .Path = record.Path,
                                                                  .Type = record.Type,
                                                                  .Id = record.Id,
                                                                  .Format = described->Format,
                                                                  .ContentHash = record.ContentHash,
                                                                  .Blob = std::move(blob),
                                                                  .Data = std::move(record.Data) });
        }

        const fs::path& Root;
        Logger& Log;
        std::map<std::string, ContentManifestEntry> ByPath;
    };
}

std::optional<std::vector<ContentManifestEntry>> ListContent(const fs::path& contentRoot, Logger& log)
{
    ContentListing listing(contentRoot, log);
    if (!listing.AddFolder(contentRoot, {}))
        return std::nullopt;

    const fs::path cooked = contentRoot / kCookedCacheDirName;
    std::error_code ec;
    if (!fs::is_directory(cooked, ec))
        return listing.Take();

    const fs::path indexFile = cooked / kCookedCacheIndexFileName;
    CookedCacheIndex index;
    std::string error;
    if (fs::exists(indexFile, ec) && !CookedCacheIndex::LoadFromFile(indexFile.generic_string(), index, &error))
    {
        log.Error("cannot list '{}': {}: {}", contentRoot.generic_string(), indexFile.generic_string(), error);
        return std::nullopt;
    }
    std::set<std::string> indexed;
    for (const auto& [key, source] : index.Entries())
        for (const CookedArtifact& artifact : source.Artifacts)
        {
            indexed.insert(artifact.FileRelPath);
            listing.AddArtifact(artifact);
        }
    if (!listing.AddFolder(cooked, indexed))
        return std::nullopt;
    return listing.Take();
}

bool RefreshContentManifest(const fs::path& contentRoot, Logger& log)
{
    std::optional<std::vector<ContentManifestEntry>> entries = ListContent(contentRoot, log);
    if (!entries)
        return false;
    const std::vector<std::byte> manifest = EncodeContentManifest(std::move(*entries));
    const fs::path file = contentRoot / kCookedCacheDirName / kContentManifestFileName;
    std::vector<std::byte> held;
    if (ReadFileBytes(file, held) && held == manifest)
        return true;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (!manifest.empty() && WriteFileBytes(file, manifest))
        return true;
    log.Error("could not write '{}'; a game will not find what was cooked into '{}'", file.generic_string(),
              contentRoot.generic_string());
    return false;
}
