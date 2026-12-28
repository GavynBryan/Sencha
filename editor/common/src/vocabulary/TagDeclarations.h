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
    // One undoable step: in the open document of `file` when there is one, otherwise in the file. Why not, or empty.
    [[nodiscard]] std::string Declare(std::string_view tag, std::string_view file);

private:
    [[nodiscard]] std::string DeclareInFile(const std::string& tag, std::string_view file);
    [[nodiscard]] std::string MakeFile(const std::string& tag, std::string_view file);

    ProjectVocabulary& Vocabulary;
    DataDocumentStore& Documents;
    ProjectFileSteps* Steps = nullptr;
    std::array<std::size_t, 2> Observing{};
    // Listed again only when some data asset changed.
    mutable std::vector<std::string> Listed;
    mutable std::optional<std::uint64_t> ListedAt;
};
