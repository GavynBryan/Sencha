#include "project/ProjectFiles.h"

#include "scene_source/Json5Convert.h"
#include "scene_source/Json5Parser.h"

#include <assets/data/DataAssetHeader.h>
#include <assets/data/DataDefinitionStaging.h>
#include <core/assets/AssetIdentity.h>
#include <core/assets/AssetPath.h>
#include <core/assets/ContentFolder.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonValue.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace
{
// The project's bookkeeping beside its content, rather than content.
bool IsBookkeeping(const std::filesystem::path& file)
{
    const std::string name = file.filename().string();
    return name.ends_with(kUserStateSuffix) || file.extension() == kAssetSidecarSuffix;
}



std::string SubtypeOf(const std::filesystem::path& file)
{
    std::ifstream stream(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    return ReadDataAssetHeader(text).Subtype;
}

// What `file` or its sidecar states about it, read as JSON5: scene sources are written in it.
std::optional<JsonValue> ReadStatement(const std::filesystem::path& file)
{
    const std::optional<std::string> text = ReadProjectFileText(IdStatementOf(file));
    const std::optional<Json5Value> root = text.has_value() ? Json5Parse(*text) : std::nullopt;
    return root.has_value() ? std::optional(Json5ToJson(*root)) : std::nullopt;
}

ProjectFile Describe(const std::filesystem::path& root, const std::filesystem::path& file)
{
    std::error_code ec;
    ProjectFile described;
    described.FilePath = file;
    described.AssetPath = AssetPathOf(std::filesystem::relative(file, root, ec).generic_string());
    described.Extension = ExtensionOf(file);
    described.Size = std::filesystem::file_size(file, ec);
    described.Modified = std::filesystem::last_write_time(file, ec);
    if (described.Extension == ".sdata")
        described.Subtype = SubtypeOf(file);
    if (const std::optional<JsonValue> statement = ReadStatement(file))
    {
        described.StatedId = StatedAssetId(*statement);
        described.Abstract = IsAbstractDataDefinition(*statement);
    }
    return described;
}
} // namespace

std::optional<AssetId> ReadStatedId(const std::filesystem::path& file)
{
    const std::optional<JsonValue> statement = ReadStatement(file);
    return statement.has_value() ? StatedAssetId(*statement) : std::nullopt;
}

std::string ExtensionOf(const std::filesystem::path& file)
{
    std::string extension = file.extension().string();
    std::ranges::transform(extension, extension.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

AssetId AssetIdOf(const ProjectFile& file)
{
    return file.StatedId.value_or(AssetIdOfPath(file.AssetPath));
}

namespace
{
// Every regular file under `roots` outside hidden folders, with the root it is under.
template <typename Visit>
void ForEachFile(std::span<const std::filesystem::path> roots, Visit&& visit)
{
    for (const std::filesystem::path& root : roots)
    {
        (void)VisitContentFiles(root, [&](const std::filesystem::path& file) {
            if (!file.filename().string().starts_with('.'))
                visit(root, file);
        });
    }
}
} // namespace

namespace
{
// Every content file under `roots`: what ForEachFile finds, less bookkeeping.
template <typename Visit>
void ForEachContentFile(std::span<const std::filesystem::path> roots, Visit&& visit)
{
    ForEachFile(roots, [&](const std::filesystem::path& root, const std::filesystem::path& file) {
        if (!IsBookkeeping(file))
            visit(root, file);
    });
}

void SortByAssetPath(std::vector<ProjectFile>& files)
{
    std::ranges::sort(files, {}, &ProjectFile::AssetPath);
}
} // namespace

std::vector<ProjectFile> ScanProjectFiles(std::span<const std::filesystem::path> roots)
{
    std::vector<ProjectFile> files;
    ForEachContentFile(roots, [&](const std::filesystem::path& root, const std::filesystem::path& file) {
        files.push_back(Describe(root, file));
    });
    SortByAssetPath(files);
    return files;
}

std::vector<ProjectFile> ScanProjectFilesOfSubtype(std::span<const std::filesystem::path> roots,
                                                   std::string_view subtype)
{
    std::vector<ProjectFile> files;
    ForEachContentFile(roots, [&](const std::filesystem::path& root, const std::filesystem::path& file) {
        if (ExtensionOf(file) == ".sdata" && SubtypeOf(file) == subtype)
            files.push_back(Describe(root, file));
    });
    SortByAssetPath(files);
    return files;
}

ProjectFileIndex::Stamp ProjectFileIndex::StampOf(const std::filesystem::path& file)
{
    std::error_code ec;
    Stamp stamp;
    stamp.Size = std::filesystem::file_size(file, ec);
    stamp.Modified = std::filesystem::last_write_time(file, ec);
    if (const std::filesystem::path statement = IdStatementOf(file); statement != file)
    {
        // A missing sidecar reads as the error size and no time, which a new one changes.
        stamp.StatementSize = std::filesystem::file_size(statement, ec);
        stamp.StatementModified = std::filesystem::last_write_time(statement, ec);
    }
    return stamp;
}

bool ProjectFileIndex::Refresh(std::span<const std::filesystem::path> roots)
{
    std::unordered_map<std::string, Entry> next;
    bool changed = false;
    ForEachContentFile(roots, [&](const std::filesystem::path& root, const std::filesystem::path& file) {
        const std::string key = file.generic_string();
        if (next.contains(key)) // under two roots: counted at the first
            return;
        const Stamp stamp = StampOf(file);
        const auto known = ByFile.find(key);
        if (known != ByFile.end() && known->second.FileStamp == stamp)
        {
            next.insert(ByFile.extract(known));
            return;
        }
        changed = true;
        next.emplace(key, Entry{ .File = Describe(root, file), .FileStamp = stamp });
    });
    // Whatever is left was not found again: removed, or under a root no longer given.
    changed = changed || !ByFile.empty();
    ByFile = std::move(next);
    if (changed)
    {
        Sorted.clear();
        Sorted.reserve(ByFile.size());
        for (const auto& [path, entry] : ByFile)
            Sorted.push_back(entry.File);
        SortByAssetPath(Sorted);
    }
    return changed;
}

std::vector<std::filesystem::path> ScanOrphanedSidecars(std::span<const std::filesystem::path> roots)
{
    std::vector<std::filesystem::path> orphans;
    ForEachFile(roots, [&](const std::filesystem::path&, const std::filesystem::path& file) {
        std::error_code ec;
        if (file.extension() == kAssetSidecarSuffix && !std::filesystem::exists(std::filesystem::path(file).replace_extension(), ec))
            orphans.push_back(file);
    });
    std::ranges::sort(orphans);
    return orphans;
}

std::optional<ProjectFile> FindProjectFile(std::span<const std::filesystem::path> roots, std::string_view assetPath)
{
    if (!assetPath.starts_with(kAssetPathPrefix))
        return std::nullopt;
    const std::filesystem::path relative(ContentRelativePath(assetPath));
    for (const std::filesystem::path& root : roots)
    {
        std::error_code ec;
        const std::filesystem::path file = root / relative;
        if (std::filesystem::is_regular_file(file, ec))
            return Describe(root, file);
    }
    return std::nullopt;
}

std::optional<std::string> ReadProjectFileText(const std::filesystem::path& file)
{
    std::vector<std::byte> bytes;
    if (!ReadFileBytes(file, bytes))
        return std::nullopt;
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

AssetRef CurrentInProject(std::span<const std::filesystem::path> roots, AssetRef ref)
{
    if (const std::optional<ProjectFile> hinted = ref.Path.empty() ? std::nullopt : FindProjectFile(roots, ref.Path))
        if (!ref.Id.IsValid() || AssetIdOf(*hinted) == ref.Id)
        {
            ref.Id = AssetIdOf(*hinted);
            return ref;
        }
    if (ref.Id.IsValid())
        for (const ProjectFile& file : ScanProjectFiles(roots))
            if (AssetIdOf(file) == ref.Id)
            {
                ref.Path = file.AssetPath;
                return ref;
            }
    return ref;
}
