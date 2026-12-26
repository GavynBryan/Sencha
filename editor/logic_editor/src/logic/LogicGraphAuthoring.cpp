#include "logic/LogicGraphAuthoring.h"

#include "data/DataDocument.h"
#include "data/DataPath.h"
#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphEdits.h"
#include "logic/LogicGraphElementRows.h"
#include "logic/LogicGraphKeys.h"
#include "logic/LogicGraphOutline.h"
#include "logic/LogicGraphReadings.h"
#include "logic/LogicStepRows.h"
#include "properties/AssetCandidates.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <assets/runtime/RuntimeAssets.h>
#include <logic/graph/LogicGraphDesc.h>

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kStart = "$.data.start";
constexpr std::string_view kProblemKey = "!graph";
constexpr std::string_view kWholeProblem = "$.data!";

class LogicGraphAuthoring final : public IDataSubtypeAuthoring
{
public:
    explicit LogicGraphAuthoring(LogicGraphReadings& readings)
        : Readings(readings)
    {
    }

    [[nodiscard]] std::string_view Subtype() const override { return kLogicGraphType; }

    void Refine(std::vector<PropertyNode>& nodes, const DataDocument& document, const DataSchema&) const override
    {
        const std::shared_ptr<const LogicGraphReading> read = Readings.Of(document);
        if (read == nullptr)
            return;
        const LogicGraphReading& graph = *read;
        RefineAll(nodes, graph);
        // The document's own check says all of it in one line.
        if (!graph.Problems.empty())
            std::erase_if(nodes, [](const PropertyNode& node) { return node.Key == kWholeProblem; });
        if (!nodes.empty() && nodes.front().Key == kDataPathRoot)
            AppendProblems(nodes.front().Children, 0, kDataPathRoot, graph);
    }

    [[nodiscard]] std::vector<DataValidationError> Problems(const DataDocument& document) const override
    {
        const std::shared_ptr<const LogicGraphReading> read = Readings.Of(document);
        return read != nullptr ? read->Problems : std::vector<DataValidationError>{};
    }

    [[nodiscard]] DataSubtypeEdit Write(std::string_view key, std::string_view value, JsonValue& data,
                                        const DataSchema&) const override
    {
        const std::optional<LogicGraphKey> at = ParseLogicGraphKey(data, key);
        if (!at || !IsLogicGraphElementRow(*at))
            return DataSubtypeEdit::NotMine;
        const LogicGraphOutline outline = Readings.OutlineOf(data);
        return DataSubtypeEditOf(SetLogicGraphElementRow(data, *at, SheetOf(outline), value));
    }

    [[nodiscard]] DataSubtypeEdit Perform(std::string_view key, std::string_view verb, std::string_view choice,
                                          JsonValue& data) const override
    {
        if (const std::optional<LogicGraphListKey> list = ParseLogicGraphListKey(data, key))
            return verb == "add"
                ? DataSubtypeEditOf(AddLogicGraphElement(data, list->List, list->State, choice, Readings.OutlineOf(data)))
                : DataSubtypeEdit::NotMine;
        const std::optional<LogicGraphKey> at = ParseLogicGraphKey(data, key);
        if (!at)
            return DataSubtypeEdit::NotMine;
        if (at->Rest.empty())
            return PerformOnElement(data, at->Element, verb);
        if (!IsLogicGraphElementRow(*at))
            return DataSubtypeEdit::NotMine;
        const LogicGraphOutline outline = Readings.OutlineOf(data);
        return DataSubtypeEditOf(ActOnLogicGraphElementRow(data, *at, SheetOf(outline), verb, choice));
    }

    [[nodiscard]] std::optional<std::vector<std::string>> Candidates(std::string_view key,
                                                                     const JsonValue& data) const override
    {
        const std::optional<LogicGraphKey> at = ParseLogicGraphKey(data, key);
        if (!at || !IsLogicGraphElementRow(*at))
            return std::nullopt;
        PropertyNode card{ .Key = std::string(key.substr(0, key.size() - at->Rest.size() - 1)), .Descriptor = {} };
        const LogicGraphOutline outline = Readings.OutlineOf(data);
        AppendLogicGraphElementRows(data, at->Element, SheetOf(outline), card);
        std::vector<std::string> paths;
        if (const PropertyNode* row = FindProperty(card.Children, key); row && row->Descriptor.Kind == PropertyKind::Asset)
            for (AssetCandidate& candidate :
                 FindAssetCandidates(Readings.ProjectAssets().Registry, row->Descriptor.Asset, row->Descriptor.DataSubtype))
                paths.push_back(std::move(candidate.Path));
        return paths;
    }

private:
    [[nodiscard]] LogicGraphSheet SheetOf(const LogicGraphOutline& outline) const
    {
        return { .Outline = outline, .DataTypes = Readings.ProjectAssets().DataTypes.Entries() };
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

    void RefineAll(std::vector<PropertyNode>& nodes, const LogicGraphReading& graph) const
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

    static void OfferStates(PropertyNode& start, const LogicGraphReading& graph)
    {
        const std::vector<std::string>& states = graph.Outline->States();
        PropertyNode choice = OpenChoiceProperty(std::string(kStart), "Starts in", { states.begin(), states.end() },
                                                 ReadMemberString(graph.Data, "start"), "The state it starts in.");
        choice.Descriptor.Verbs = std::move(start.Descriptor.Verbs);
        start.Descriptor = std::move(choice.Descriptor);
    }

    static void OfferSteps(PropertyNode& row, const LogicGraphListKey& list, const LogicGraphReading& graph)
    {
        const auto add = std::ranges::find(row.Descriptor.Verbs, "add", &PropertyVerb::Id);
        if ((list.List == kLogicFlowSteps || list.List == kLogicStateHolds) && add != row.Descriptor.Verbs.end())
            *add = AddLogicStepVerb("add", add->Label, graph.Outline->StepAt(list.State, list.List, {}));
    }

    // Notes in `rows` from `place` on, for what is wrong at `path`. Answers how many.
    static std::size_t AppendProblems(std::vector<PropertyNode>& rows, std::size_t place, std::string_view path,
                                      const LogicGraphReading& graph)
    {
        std::vector<PropertyNode> notes;
        for (const DataValidationError& problem : graph.Problems)
            if (problem.Path == path)
                notes.push_back(NoteProperty(std::format("{}{}{}", path, kProblemKey, notes.size()), "Problem",
                                             problem.Message));
        rows.insert(rows.begin() + static_cast<std::ptrdiff_t>(place), notes.begin(), notes.end());
        return notes.size();
    }

    LogicGraphReadings& Readings;
};
} // namespace

std::unique_ptr<IDataSubtypeAuthoring> CreateLogicGraphAuthoring(LogicGraphReadings& readings)
{
    return std::make_unique<LogicGraphAuthoring>(readings);
}
