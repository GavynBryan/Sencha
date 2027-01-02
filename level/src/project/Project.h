#pragma once

#include "cook/CookProfile.h"

#include <assets/package/PackageGroups.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// A Sencha project (.senchaproj): its game module, content roots and cook profiles.
// Relative paths in the file are from its own folder, so a project moves as a folder.
// For the tools: a running game is told its module and content (docs/gameplay/launch.md).
struct ProjectDescriptor
{
    std::string Name;                       // what a player sees
    std::string Id;                         // EngineAppConfig::Id; empty leaves the game to name itself
    std::string Version;                    // the game's own, or empty
    std::string Icon;                       // absolute path to its program's .ico, or empty
    std::string Directory;                  // absolute dir containing the .senchaproj
    std::string GameModulePath;             // absolute path to the built game module
    std::vector<std::string> ContentRoots;  // absolute; folders or packages, in mount order
    std::vector<CookProfile> CookProfiles;  // project-defined profiles; built-ins are implicit
    std::string DefaultCookProfile{ kFullCookProfileId }; // what cooks when nobody names a profile
    // How its content is divided into packages, beside the shared one. Read, and never written:
    // a save keeps what the file says.
    std::vector<PackageGroup> PackageGroups = DefaultPackageGroups();
    JsonValue AsRead;                       // from the file, so a key this build does not know survives a save

    // A path written in the project, absolute.
    [[nodiscard]] std::string Resolved(std::string_view path) const;

    // The project's own content root, `assets/` beside the descriptor.
    [[nodiscard]] std::filesystem::path AssetsRoot() const { return std::filesystem::path(Directory) / "assets"; }

    // The content roots with files to author, which one that is a package has not.
    [[nodiscard]] std::vector<std::filesystem::path> ContentFolders() const;
    // The content roots that are packages.
    [[nodiscard]] std::vector<std::filesystem::path> ContentPackages() const;
    // Where new files go; empty when there is no such root.
    [[nodiscard]] std::filesystem::path FirstContentFolder() const;

    // Loads and resolves a descriptor. Returns false and sets *error on a missing
    // file, malformed JSON, or a missing required field.
    static bool Load(const std::string& path, ProjectDescriptor& out, std::string* error);

    // Writes the descriptor to `path` as JSON, with paths made relative to the
    // file's directory where possible so the project stays a relocatable folder.
    // Sets Directory to that directory. Returns false and sets *error on failure.
    bool Save(const std::string& path, std::string* error = nullptr);

    // A new project as a copy of a starter template: the template directory's
    // files land in `directory` (minus a build tree, cook output
    // and per-user editor state, which a source template never carries
    // but a working copy might), and the descriptor takes `name` and an id of its
    // own, so its players' saves are not the template's. `directory`
    // must not already hold a project.
    static bool CreateFromTemplate(const std::string& templateDirectory,
                                   const std::string& directory,
                                   const std::string& name,
                                   ProjectDescriptor& out,
                                   std::string* error = nullptr);

    // Creates a new project: a descriptor with a default game module and content
    // root, written to <directory>/project.senchaproj, with the content root dir
    // created. Returns false and sets *error on failure.
    static bool Create(const std::string& directory,
                       const std::string& name,
                       ProjectDescriptor& out,
                       std::string* error);
};
