#pragma once

#include <core/assets/AssetId.h>
#include <core/assets/AssetRef.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// A file of a project's content as the editor knows it: the asset path content
// names it by, the id it states, where it is on disk, what kind of file it is --
// its extension, and a data asset's subtype -- and how big and how old it is.
struct ProjectFile
{
    std::string AssetPath = {};
    // As the file states it, in itself or its sidecar; none until it is given
    // one, when it goes by the id of its path (AssetIdOf).
    std::optional<AssetId> StatedId = {};
    std::filesystem::path FilePath = {};
    // Lower case, with its dot: ".smat".
    std::string Extension = {};
    // A data asset's "type"; empty for every other file.
    std::string Subtype = {};
    std::uintmax_t Size = 0;
    std::filesystem::file_time_type Modified{};
};

// Beside a file, one person's state about it (a world's view), never content.
inline constexpr std::string_view kUserStateSuffix = ".user.json";

[[nodiscard]] AssetId AssetIdOf(const ProjectFile& file);
// As ProjectFile::Extension holds it: lower case, with its dot.
[[nodiscard]] std::string ExtensionOf(const std::filesystem::path& file);
// The id `file` states, in itself or its sidecar, read as JSON5 -- scene
// sources are written in it, and every other statement is JSON besides.
[[nodiscard]] std::optional<AssetId> ReadStatedId(const std::filesystem::path& file);

// Every content file under `roots`, sorted by asset path. Cooked output,
// hidden folders and the project's own bookkeeping (per-user state, sidecars)
// are not content and are left out.
[[nodiscard]] std::vector<ProjectFile> ScanProjectFiles(std::span<const std::filesystem::path> roots);
// The files of one extension (as ProjectFile::Extension holds it) among them, unread and unsorted.
[[nodiscard]] std::vector<std::filesystem::path> ListProjectFiles(std::span<const std::filesystem::path> roots,
                                                                  std::string_view extension);
// The data assets of one subtype under `roots`, sorted by asset path. Reads
// only the .sdata files, so finding a project's single settings asset costs
// what its data does, not what its scenes and models do.
[[nodiscard]] std::vector<ProjectFile> ScanProjectFilesOfSubtype(std::span<const std::filesystem::path> roots,
                                                                 std::string_view subtype);

//=============================================================================
// ProjectFileIndex
// The content files under some roots, kept between scans. A refresh walks the
// folders, but reads again only a file that is new, or whose size or modified
// time moved, or whose sidecar's did: an unchanged project costs one stat per
// file. What a scan finds, in the order it sorts them.
//=============================================================================
class ProjectFileIndex
{
public:
    // False when nothing was added, changed or removed since the last refresh.
    bool Refresh(std::span<const std::filesystem::path> roots);
    [[nodiscard]] std::span<const ProjectFile> Files() const { return Sorted; }

private:
    struct Stamp
    {
        std::uintmax_t Size = 0;
        std::filesystem::file_time_type Modified{};
        // The sidecar a file states its id in, when it does not state it itself.
        std::uintmax_t StatementSize = 0;
        std::filesystem::file_time_type StatementModified{};

        friend bool operator==(const Stamp&, const Stamp&) = default;
    };
    struct Entry
    {
        ProjectFile File;
        Stamp FileStamp;
    };
    [[nodiscard]] static Stamp StampOf(const std::filesystem::path& file);

    std::unordered_map<std::string, Entry> ByFile; // by file path
    std::vector<ProjectFile> Sorted;
};

// `ref` as the project's files know its asset now: at its hint when the file
// there is the asset it names (by id, or by path when it names none), and
// otherwise wherever a file states its id -- found by reading the project,
// which only a stale hint costs. Anything unknown stays as written.
[[nodiscard]] AssetRef CurrentInProject(std::span<const std::filesystem::path> roots, AssetRef ref);

// Every sidecar under `roots` whose file is gone -- moved or renamed without
// it -- sorted.
[[nodiscard]] std::vector<std::filesystem::path> ScanOrphanedSidecars(std::span<const std::filesystem::path> roots);

// The content file `assetPath` names under one of `roots`, as a scan would
// read it; nullopt when no root holds it.
[[nodiscard]] std::optional<ProjectFile> FindProjectFile(std::span<const std::filesystem::path> roots,
                                                         std::string_view assetPath);

// A content file's text, read whole; nullopt when it cannot be read.
[[nodiscard]] std::optional<std::string> ReadProjectFileText(const std::filesystem::path& file);
