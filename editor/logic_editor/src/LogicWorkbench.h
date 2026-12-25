#pragma once

#include "data/DataDocumentSet.h"
#include "logic/LogicGraphCheck.h"
#include "logic/LogicGraphEdits.h"
#include "map/BoxMapPointer.h"
#include "map/LogicGraphMapEdits.h"
#include "problems/ProblemList.h"
#include "project/ProjectFiles.h"
#include "vocabulary/ProjectVocabulary.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct RuntimeAssets;

// The Kairo workspace's state, GUI-free (docs/editor/kairo-workspace.md): the project's logic graphs, the one
// shown and which part of it, what is selected there, what is wrong with it, and the edits made to it, each
// one step of the document's journal.
class LogicWorkbench
{
public:
    // `roots` are the project's content roots.
    LogicWorkbench(RuntimeAssets& assets, DataDocumentStore& store, std::vector<std::filesystem::path> roots,
                   ProjectVocabulary& vocabulary);

    DataDocumentSet Documents;

    // Names, files and what is wrong, afresh: after content changed.
    void Refresh();
    [[nodiscard]] const std::vector<ProjectFile>& Graphs() const { return Files; }

    [[nodiscard]] DataDocument* Graph() { return Documents.Active(); }
    // The graph shown, with all it inherits; null without one.
    [[nodiscard]] const JsonValue* Data() const;
    // Null without a graph.
    [[nodiscard]] const LogicGraphOutline* Outline();

    // Whose steps are shown; none for the graph's states. A graph of one state opens in it.
    [[nodiscard]] std::optional<std::size_t> Inside();
    void Enter(std::size_t state);
    void Leave();
    // One for each part of a graph there is to look at.
    [[nodiscard]] std::uint64_t Place() const { return PlaceShown; }
    // One for each thing a sheet has been about; an edit to that thing keeps it.
    [[nodiscard]] std::uint64_t Subject() const { return SubjectShown; }

    // Keys of the map (LogicMapKeys.h), only of what is there.
    [[nodiscard]] const std::vector<std::string>& Selected();
    void Select(std::vector<std::string> keys);
    // The one element selected, or the one the selected wire leaves; none for none and for several.
    [[nodiscard]] std::optional<LogicGraphElement> SelectedElement();
    [[nodiscard]] bool IsStateSelected();
    // What a sheet of the selection is scoped to: that element, or the state shown; empty for the whole graph.
    [[nodiscard]] std::string ShownPath();
    // A property path to bring forward: a problem's, or what the selected wire is written as.
    [[nodiscard]] std::string Focus();
    // Shows and selects what is at `path`, whichever way its elements are told.
    void Reveal(std::string_view path);

    // The part shown, as boxes and arrows. `Revision` moves on whenever they do.
    struct Shown
    {
        BoxMap Map;
        std::uint64_t Revision = 0;
    };
    [[nodiscard]] const Shown& Map();
    // What the graph could do better; what stops it is the sheet's to say.
    [[nodiscard]] std::vector<Problem> Advice();

    // What a gesture on the map asks for. True when it still wants a step chosen, which AddStep then puts there.
    bool Take(const MapAsk& ask);
    // As AddLogicStepVerb offers it: where a gesture wanted one, else on the wire or after the step selected,
    // else on its own.
    void AddStep(std::string_view choice);
    // No step is chosen after all for where a gesture wanted one.
    void WantNoStep() { Wanted.reset(); }
    // Held for as long as the state shown lasts.
    void AddHold(std::string_view choice);
    void AddState();
    // The selected state, from now on.
    void StartHere();
    void DuplicateSelected();
    void DeleteSelected();

private:
    // Everything read from the graph, which is read again when any of these moves on.
    struct Source
    {
        // The asset's.
        std::string Path;
        std::uint64_t Revision = 0;
        std::uint64_t Names = 0;
        // The documents', since what the graphs it runs take shows here.
        std::uint64_t Documents = 0;

        bool operator==(const Source&) const = default;
    };
    struct Reading
    {
        Source From;
        // As it was read, to follow what is looked at into what it becomes.
        JsonValue Data;
        std::unique_ptr<LogicGraphOutline> Outline;
        std::vector<DataValidationError> Problems;
        std::vector<DataValidationError> Advice;
    };

    [[nodiscard]] Source Now();
    [[nodiscard]] const Reading& Read();
    void ForgetMap() { MapShown.Revision = 0; }
    // Keeps to the state and the elements looked at in `before` wherever they are in the graph now, or takes up
    // another graph from its start.
    void Follow(const JsonValue& before);
    // The key its rows on a sheet begin with.
    [[nodiscard]] std::string RowOf(const LogicGraphElement& element);
    [[nodiscard]] bool IsThere(std::string_view key) const;
    void GoTo(std::optional<std::size_t> state);
    void TakeSelection(const MapSelect& select);
    void OpenPart(const std::string& key);
    // True when it still wants a step chosen.
    bool Connect(const MapConnect& arrow);
    // `change` made to the graph as one step; false, and nothing changed, when it refuses.
    bool Edit(const std::function<bool(JsonValue& data)>& change);
    // The same for one that adds something, which is then selected.
    bool Add(const std::function<std::optional<std::string>(JsonValue& data)>& change);

    RuntimeAssets& Assets;
    std::vector<std::filesystem::path> Roots;
    ProjectVocabulary& Vocabulary;
    std::vector<ProjectFile> Files;

    Reading Last;
    std::string Followed;
    std::optional<std::size_t> InsideState;
    std::uint64_t PlaceShown = 1;
    std::uint64_t SubjectShown = 1;
    std::vector<std::string> SelectedKeys;
    std::string FocusPath;
    std::optional<LogicStepWanted> Wanted;
    Shown MapShown;
    std::uint64_t MapsMade = 0;
};
