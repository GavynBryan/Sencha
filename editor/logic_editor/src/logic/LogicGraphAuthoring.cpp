#include "logic/LogicGraphAuthoring.h"

#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "data/DataPath.h"
#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphCheck.h"
#include "logic/LogicGraphEdits.h"
#include "logic/LogicGraphElementRows.h"
#include "logic/LogicGraphKeys.h"
#include "logic/LogicGraphOutline.h"
#include "logic/LogicStepRows.h"
#include "properties/AssetCandidates.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>
#include <logic/graph/LogicGraphDesc.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kStart = "$.data.start";
constexpr std::string_view kProblemKey = "!graph";
constexpr std::string_view kWholeProblem = "$.data!";

// A graph as it was last read, and what stops it from running.
struct ReadGraph
{
    JsonValue Data;
    std::uint64_t Revision = 0;
    std::uint64_t Names = 0;
    // The documents', since what the graphs it runs take shows here.
    std::uint64_t Documents = 0;
    std::unique_ptr<LogicGraphOutline> Outline;
    std::vector<DataValidationError> Problems;
};

class LogicGraphAuthoring final : public IDataSubtypeAuthoring
{
public:
    LogicGraphAuthoring(RuntimeAssets& assets, DataDocumentStore& documents, ProjectVocabulary& vocabulary)
        : Assets(assets)
        , Documents(documents)
        , Vocabulary(vocabulary)
    {
    }

    [[nodiscard]] std::string_view Subtype() const override { return kLogicGraphType; }

    void Refine(std::vector<PropertyNode>& nodes, const DataDocument& document, const DataSchema&) const override
    {
        if (document.WholeData() == nullptr)
            return;
        const ReadGraph& graph = Reading(document);
        RefineAll(nodes, graph);
        // The document's own check says all of it in one line.
        if (!graph.Problems.empty())
            std::erase_if(nodes, [](const PropertyNode& node) { return node.Key == kWholeProblem; });
        if (!nodes.empty() && nodes.front().Key == kDataPathRoot)
            AppendProblems(nodes.front().Children, 0, kDataPathRoot, graph);
    }

    [[nodiscard]] std::vector<DataValidationError> Problems(const DataDocument& document) const override
    {
        return document.WholeData() != nullptr ? Reading(document).Problems : std::vector<DataValidationError>{};
    }

    [[nodiscard]] DataSubtypeEdit Write(std::string_view key, std::string_view value, JsonValue& data,
                                        const DataSchema&) const override
    {
        const std::optional<LogicGraphKey> at = ParseLogicGraphKey(data, key);
        if (!at || !IsLogicGraphElementRow(*at))
            return DataSubtypeEdit::NotMine;
        const LogicGraphOutline outline = OutlineOf(data);
        return DataSubtypeEditOf(SetLogicGraphElementRow(data, *at, SheetOf(outline), value));
    }

    [[nodiscard]] DataSubtypeEdit Perform(std::string_view key, std::string_view verb, std::string_view choice,
                                          JsonValue& data) const override
    {
        if (const std::optional<LogicGraphListKey> list = ParseLogicGraphListKey(data, key))
            return verb == "add"
                ? DataSubtypeEditOf(AddLogicGraphElement(data, list->List, list->State, choice, OutlineOf(data)))
                : DataSubtypeEdit::NotMine;
        const std::optional<LogicGraphKey> at = ParseLogicGraphKey(data, key);
        if (!at)
            return DataSubtypeEdit::NotMine;
        if (at->Rest.empty())
            return PerformOnElement(data, at->Element, verb);
        if (!IsLogicGraphElementRow(*at))
            return DataSubtypeEdit::NotMine;
        const LogicGraphOutline outline = OutlineOf(data);
        return DataSubtypeEditOf(ActOnLogicGraphElementRow(data, *at, SheetOf(outline), verb, choice));
    }

    [[nodiscard]] std::optional<std::vector<std::string>> Candidates(std::string_view key,
                                                                     const JsonValue& data) const override
    {
        const std::optional<LogicGraphKey> at = ParseLogicGraphKey(data, key);
        if (!at || !IsLogicGraphElementRow(*at))
            return std::nullopt;
        PropertyNode card{ .Key = std::string(key.substr(0, key.size() - at->Rest.size() - 1)), .Descriptor = {} };
        const LogicGraphOutline outline = OutlineOf(data);
        AppendLogicGraphElementRows(data, at->Element, SheetOf(outline), card);
        std::vector<std::string> paths;
        if (const PropertyNode* row = FindProperty(card.Children, key); row && row->Descriptor.Kind == PropertyKind::Asset)
            for (AssetCandidate& candidate :
                 FindAssetCandidates(Assets.Registry, row->Descriptor.Asset, row->Descriptor.DataSubtype))
                paths.push_back(std::move(candidate.Path));
        return paths;
    }

private:
    [[nodiscard]] LogicGraphOutline OutlineOf(const JsonValue& data) const
    {
        return LogicGraphOutline(data, Vocabulary.Names(), LogicGraphsIn(Documents));
    }

    [[nodiscard]] LogicGraphSheet SheetOf(const LogicGraphOutline& outline) const
    {
        return { .Outline = outline, .DataTypes = Assets.DataTypes.Entries() };
    }

    const ReadGraph& Reading(const DataDocument& document) const
    {
        const VocabularyCatalog& names = Vocabulary.Names();
        const auto stands = [&](const ReadGraph& read) {
            return read.Names == Vocabulary.Revision() && read.Documents == Documents.Revision();
        };
        const std::string& path = document.VirtualPath();
        if (const auto found = Read.find(path);
            found != Read.end() && stands(found->second) && found->second.Revision == document.Revision())
            return found->second;
        std::erase_if(Read, [&](const auto& read) { return !stands(read.second); });
        const JsonValue& data = *document.WholeData();
        return Read.insert_or_assign(path, ReadGraph{
            .Data = data, .Revision = document.Revision(),
            .Names = Vocabulary.Revision(), .Documents = Documents.Revision(),
            .Outline = std::make_unique<LogicGraphOutline>(data, names, LogicGraphsIn(Documents)),
            .Problems = CheckLogicGraph(data, path, names.Names(), Assets.Registry, Documents) }).first->second;
    }

    static DataSubtypeEdit PerformOnElement(JsonValue& data, const LogicGraphElement& element, std::string_view verb)
    {
        if (verb == "duplicate")
            return DataSubtypeEditOf(DuplicateLogicGraphElement(data, element).has_value());
        // A graph that inherits removes what another only deletes.
        if (verb == "delete" || verb == "remove")
            return DataSubtypeEditOf(DeleteLogicGraphElement(data, element));
        return DataSubtypeEdit::NotMine;
    }

    void RefineAll(std::vector<PropertyNode>& nodes, const ReadGraph& graph) const
    {
        for (std::size_t i = 0; i < nodes.size(); ++i)
        {
            // Its own rows are added after, and are finished as they are.
            RefineAll(nodes[i].Children, graph);
            if (nodes[i].Key == kStart)
                OfferStates(nodes[i], graph);
            else if (const std::optional<LogicGraphListKey> list = ParseLogicGraphListKey(graph.Data, nodes[i].Key))
                OfferSteps(nodes[i], *list, graph);
            else if (const std::optional<LogicGraphKey> at = ParseLogicGraphKey(graph.Data, nodes[i].Key);
                     at && at->Rest.empty())
            {
                AppendLogicGraphElementRows(graph.Data, at->Element, SheetOf(*graph.Outline), nodes[i]);
                i += AppendProblems(nodes, i + 1, LogicGraphElementPath(at->Element), graph);
            }
        }
    }

    static void OfferStates(PropertyNode& start, const ReadGraph& graph)
    {
        const std::vector<std::string>& states = graph.Outline->States();
        PropertyNode choice = OpenChoiceProperty(std::string(kStart), "Starts in", { states.begin(), states.end() },
                                                 ReadMemberString(graph.Data, "start"), "The state it starts in.");
        choice.Descriptor.Verbs = std::move(start.Descriptor.Verbs);
        start.Descriptor = std::move(choice.Descriptor);
    }

    static void OfferSteps(PropertyNode& row, const LogicGraphListKey& list, const ReadGraph& graph)
    {
        const auto add = std::ranges::find(row.Descriptor.Verbs, "add", &PropertyVerb::Id);
        if ((list.List == kLogicFlowSteps || list.List == kLogicStateHolds) && add != row.Descriptor.Verbs.end())
            *add = AddLogicStepVerb("add", add->Label, graph.Outline->StepAt(list.State, list.List, {}));
    }

    // Notes in `rows` from `place` on, for what is wrong at `path`. Answers how many.
    static std::size_t AppendProblems(std::vector<PropertyNode>& rows, std::size_t place, std::string_view path,
                                      const ReadGraph& graph)
    {
        std::vector<PropertyNode> notes;
        for (const DataValidationError& problem : graph.Problems)
            if (problem.Path == path)
                notes.push_back(NoteProperty(std::format("{}{}{}", path, kProblemKey, notes.size()), "Problem",
                                             problem.Message));
        rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(place), notes.begin(), notes.end());
        return notes.size();
    }

    RuntimeAssets& Assets;
    DataDocumentStore& Documents;
    ProjectVocabulary& Vocabulary;
    // By the path of each open graph; what no longer stands goes when one is read again.
    mutable std::map<std::string, ReadGraph> Read;
};
} // namespace

std::unique_ptr<IDataSubtypeAuthoring> CreateLogicGraphAuthoring(RuntimeAssets& assets, DataDocumentStore& documents,
                                                                 ProjectVocabulary& vocabulary)
{
    return std::make_unique<LogicGraphAuthoring>(assets, documents, vocabulary);
}
