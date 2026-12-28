#pragma once

#include <core/json/JsonValue.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class DataDocumentStore;
class ProjectFileSteps;
class ProjectVocabulary;

// Appends each name that the root of a gameplay.tag_declarations asset does not list yet; false when it lists them all,
// or cannot be read as one.
bool AddTagDeclarations(JsonValue& root, std::span<const std::string> names);

// Which gameplay tags the project declares, and the files another can be declared in.
class TagDeclarations
{
public:
    // Without `files` nothing can be declared. What an open declaration file says is declared before it is saved.
    TagDeclarations(ProjectVocabulary& vocabulary, DataDocumentStore& documents, ProjectFileSteps* files);
    ~TagDeclarations();
    TagDeclarations(const TagDeclarations&) = delete;
    TagDeclarations& operator=(const TagDeclarations&) = delete;

    [[nodiscard]] bool IsDeclared(std::string_view tag) const;
    // A new one whenever IsDeclared may answer differently.
    [[nodiscard]] std::uint64_t Revision() const;

    // The project's own, by asset path; one still to be made when it has none.
    [[nodiscard]] const std::vector<std::string>& Files() const;
    // One undoable step: an unsaved edit of the document of `file`, or the file made when there is none. Why not, or
    // empty.
    [[nodiscard]] std::string Declare(std::span<const std::string> tags, std::string_view file);

private:
    struct FilesListed
    {
        std::uint64_t Documents = 0;
        std::uint64_t Vocabulary = 0;
        bool operator==(const FilesListed&) const = default;
    };

    [[nodiscard]] std::string EditFile(std::span<const std::string> tags, std::string_view file);
    [[nodiscard]] std::string MakeFile(std::span<const std::string> tags, std::string_view file);
    // Why one of `tags` is still not declared by `file`, or empty.
    [[nodiscard]] std::string StillUndeclared(std::span<const std::string> tags, std::string_view file) const;

    ProjectVocabulary& Vocabulary;
    DataDocumentStore& Documents;
    ProjectFileSteps* Steps = nullptr;
    std::array<std::size_t, 2> Observing{};
    // Listed again only when some data asset, or which files there are, changed.
    mutable std::vector<std::string> Listed;
    mutable std::optional<FilesListed> ListedAt;
};
