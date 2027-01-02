#pragma once

#include "data/DataDocumentSet.h"
#include "map/BoxMapPointer.h"
#include "map/DecisionParts.h"
#include "project/ProjectFiles.h"

#include <core/json/JsonValue.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ProjectVocabulary;
struct RuntimeAssets;

// The Behavior workspace's state, GUI-free (docs/editor/behavior-workspace.md): the project's decision profiles, the
// one shown, and which part of it is selected, which stays the same one through every edit.
class DecisionWorkbench
{
public:
    // `roots` are the project's content roots.
    DecisionWorkbench(const RuntimeAssets& assets, DataDocumentStore& store, ProjectVocabulary& vocabulary,
                      std::vector<std::filesystem::path> roots);

    DataDocumentSet Documents;

    // Names and files afresh: after content changed.
    void Refresh();
    [[nodiscard]] const std::vector<ProjectFile>& Profiles() const { return Files; }

    [[nodiscard]] DataDocument* Profile() { return Documents.Active(); }
    // The profile shown, with all it inherits; null without one.
    [[nodiscard]] const JsonValue* Data() const;
    // One for each profile that has been shown.
    [[nodiscard]] std::uint64_t Place();

    // Paths (DecisionParts.h), only of what is there.
    [[nodiscard]] const std::vector<std::string>& Selected();
    void Select(std::vector<std::string> paths);
    // None for none and for several.
    [[nodiscard]] std::optional<DecisionPart> SelectedPart();
    // The name of the one state selected; empty for anything else.
    [[nodiscard]] std::string SelectedState();
    // What a sheet of the selection is scoped to; empty for the whole profile.
    [[nodiscard]] std::string ShownPath();
    // A property path to bring forward: a problem's.
    [[nodiscard]] std::string Focus();
    // Selects what is at `path` or holds it, whichever way its states are told.
    void Reveal(std::string_view path);

    struct Shown
    {
        BoxMap Map;
        // Moves on whenever the map does.
        std::uint64_t Revision = 0;
    };
    [[nodiscard]] const Shown& Map();

    // What a gesture on the map asks for. The path of what it leads to, which is then selected, or empty.
    std::string Take(const MapAsk& ask);

private:
    // What the map and the selection were last read from.
    struct Reading
    {
        std::string Path;
        JsonValue Data;
        std::uint64_t Revision = 0;
        std::uint64_t Names = 0;
    };

    void Read();
    void Follow(const Reading& before);
    // Where the sheet has the rows of `part`.
    [[nodiscard]] std::string RowOf(const DecisionPart& part);

    ProjectVocabulary& Vocabulary;
    std::vector<std::string> Types;
    std::vector<std::filesystem::path> Roots;
    std::vector<ProjectFile> Files;

    std::optional<Reading> Last;
    std::uint64_t PlaceShown = 1;
    std::vector<std::string> SelectedPaths;
    std::string FocusPath;
    Shown MapShown;
    bool IsMapStale = true;
};
