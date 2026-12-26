#include "map/LogicGraphMap.h"

#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphKeys.h"
#include "logic/LogicGraphOutline.h"
#include "logic/LogicOutlets.h"
#include "logic/LogicStepWords.h"
#include "map/BoxMapLayout.h"
#include "map/LogicMapKeys.h"
#include "text/WrapWords.h"

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kStates = "states";
constexpr std::string_view kKey = "key";
constexpr float kBoxWidth = 260.0f;
constexpr float kEndWidth = 120.0f;
// As such a box is sure to have room for.
constexpr float kLineLetters =
    (kBoxWidth - 2.0f * MapBoxMetrics::kPadding) / (MapBoxMetrics::kFont * kLowercaseWidth);
constexpr std::size_t kSentenceLines = 3;
constexpr std::size_t kProblemLines = 2;
// How much of a state is told on its box.
constexpr std::size_t kMostNotes = 8;

const JsonValue::Array& StatesOf(const JsonValue& data)
{
    return JsonElementsOf(FindMember(data, kStates));
}

std::optional<std::size_t> PlaceOf(const JsonValue::Array& elements, std::string_view key)
{
    const auto found = std::ranges::find_if(
        elements, [&](const JsonValue& element) { return !key.empty() && ReadMemberString(element, kKey) == key; });
    return found != elements.end() ? std::optional(static_cast<std::size_t>(found - elements.begin())) : std::nullopt;
}

// The state an exit or a step ends its own for: empty for one that ends the graph, and none for one that
// does neither.
std::optional<std::string> StateLeftFor(const LogicGraphElement& element, const JsonValue& written)
{
    if (element.List == kLogicStateExits)
    {
        const std::string to = ReadMemberString(written, "to");
        return to.empty() && FindMember(written, "end") == nullptr ? std::nullopt : std::optional(to);
    }
    const LogicStepKind* kind = element.List == kLogicFlowSteps ? LogicStepKindOf(written) : nullptr;
    if (kind == nullptr || kind->Part != LogicStepPart::Finish)
        return std::nullopt;
    return kind->What.Form == LogicMemberForm::State ? ReadMemberString(written, kind->What.Name) : std::string();
}

class LogicMapBuilder
{
public:
    explicit LogicMapBuilder(const LogicMapSource& graph)
        : Graph(graph)
        , Wording{ .Names = graph.Names, .Definition = &graph.Data }
    {
    }

    BoxMap States()
    {
        const JsonValue::Array& states = StatesOf(Graph.Data);
        for (std::size_t i = 0; i < states.size(); ++i)
            AddState(i, states[i]);
        for (std::size_t i = 0; i < states.size(); ++i)
        {
            ForEachIn(kLogicStateExits, i, [&](const LogicGraphElement& element, const JsonValue& exit) {
                AddWayOut(element, exit,
                          std::format("{}: {}", ReadMemberString(exit, kKey), LogicStateExitSentence(exit, Wording)),
                          MapTone::Plain);
            });
            ForEachIn(kLogicFlowSteps, i, [&](const LogicGraphElement& element, const JsonValue& step) {
                AddWayOut(element, step, ReadMemberString(step, kKey), MapTone::Quiet);
            });
        }
        return std::move(Map);
    }

    BoxMap Flow(std::size_t state)
    {
        ForEachIn(kLogicFlowSteps, state, [&](const LogicGraphElement& element, const JsonValue& step) {
            AddStep(element, step);
        });
        ForEachIn(kLogicFlowSteps, state, [&](const LogicGraphElement& element, const JsonValue& step) {
            AddWires(element, step);
        });
        ForEachIn(kLogicStateHolds, state, [&](const LogicGraphElement& element, const JsonValue& hold) {
            AddElement(element, hold, LogicStepSentence(hold, Wording));
            NoteOnLast(ReadMemberString(hold, kKey) + ", held while the state lasts", MapTone::Quiet);
        });
        ForEachIn(kLogicStateExits, state, [&](const LogicGraphElement& element, const JsonValue& exit) {
            AddElement(element, exit, LogicStateExitSentence(exit, Wording));
            NoteOnLast(LeavesFor(element, exit), MapTone::Live);
        });
        return std::move(Map);
    }

private:
    template <typename Use>
    void ForEachIn(std::string_view list, std::size_t state, Use&& use)
    {
        const JsonValue::Array& states = StatesOf(Graph.Data);
        if (state >= states.size())
            return;
        const JsonValue::Array& elements = JsonElementsOf(FindMember(states[state], list));
        for (std::size_t i = 0; i < elements.size(); ++i)
            use(LogicGraphElement{ .List = list, .Index = i, .State = state }, elements[i]);
    }

    [[nodiscard]] bool IsSelected(std::string_view key) const
    {
        return std::ranges::find(Graph.Selected, key) != Graph.Selected.end();
    }

    void NoteOnLast(std::string text, MapTone tone) { Map.Boxes.back().Notes.push_back({ std::move(text), tone }); }

    // The first line is its title.
    void AddElement(const LogicGraphElement& element, const JsonValue& written, const std::string& sentence)
    {
        std::vector<std::string> lines = WrapWords(sentence, kLineLetters, kSentenceLines);
        lines.resize(std::max<std::size_t>(lines.size(), 1));
        const std::string key = LogicMapKey(Graph.Data, element);
        Map.Boxes.push_back({ .Key = key, .Title = lines.front(), .At = LogicDrawnAt(written), .Width = kBoxWidth,
                              .Selected = IsSelected(key) });
        for (std::size_t i = 1; i < lines.size(); ++i)
            NoteOnLast(std::move(lines[i]), MapTone::Plain);
        const std::string path = LogicGraphElementPath(element);
        Report(path, Graph.Problems, MapTone::Failed);
        Report(path, Graph.Advice, MapTone::Warned);
    }

    // What is said about the element at `path`, on the last box.
    void Report(std::string_view path, std::span<const DataValidationError> said, MapTone tone)
    {
        for (const DataValidationError& problem : said)
        {
            if (problem.Path != path)
                continue;
            for (std::string& line : WrapWords(problem.Message, kLineLetters, kProblemLines))
                NoteOnLast(std::move(line), tone);
            if (Map.Boxes.back().Tone != MapTone::Failed)
                Map.Boxes.back().Tone = tone;
        }
    }

    void AddState(std::size_t index, const JsonValue& state)
    {
        const LogicGraphElement element{ .List = kStates, .Index = index };
        const std::string key = ReadMemberString(state, kKey);
        AddElement(element, state, WordsForNamed(Wording, kStates, key));
        Map.Boxes.back().StartsArrows = true;
        const std::string start = ReadMemberString(Graph.Data, "start");
        if (start.empty() ? index == 0 : start == key)
            NoteOnLast("The graph starts here", MapTone::Live);
        ForEachIn(kLogicStateHolds, index, [&](const LogicGraphElement&, const JsonValue& hold) {
            NoteOnLast(LogicStepSentence(hold, Wording), MapTone::Plain);
        });
        ForEachIn(kLogicFlowSteps, index, [&](const LogicGraphElement&, const JsonValue& step) {
            if (const LogicStepKind* kind = LogicStepKindOf(step); kind != nullptr && kind->Part == LogicStepPart::Start)
                NoteOnLast(LogicStepSentence(step, Wording), MapTone::Quiet);
        });
        CutNotes();
        ReportWithin(LogicGraphElementPath(element));
    }

    void CutNotes()
    {
        std::vector<MapNote>& notes = Map.Boxes.back().Notes;
        if (notes.size() <= kMostNotes)
            return;
        const std::size_t left = notes.size() - kMostNotes + 1;
        notes.resize(kMostNotes - 1);
        NoteOnLast(std::format("and {} more", left), MapTone::Quiet);
    }

    // How much is wrong inside the state at `path`.
    void ReportWithin(std::string_view path)
    {
        const std::string within = std::format("{}.", path);
        const auto count = std::ranges::count_if(
            Graph.Problems, [&](const DataValidationError& problem) { return problem.Path.starts_with(within); });
        if (count == 0)
            return;
        NoteOnLast(count == 1 ? std::string("1 problem inside") : std::format("{} problems inside", count),
                   MapTone::Failed);
        Map.Boxes.back().Tone = MapTone::Failed;
    }

    std::size_t EndBox()
    {
        if (!End)
        {
            End = Map.Boxes.size();
            Map.Boxes.push_back({ .Key = std::string(kLogicMapEnd), .Title = "The graph ends", .Width = kEndWidth,
                                  .Tone = MapTone::Quiet });
        }
        return *End;
    }

    void AddWayOut(const LogicGraphElement& element, const JsonValue& written, std::string label, MapTone tone)
    {
        const std::optional<std::string> state = StateLeftFor(element, written);
        const std::optional<std::size_t> to = state && !state->empty() ? PlaceOf(StatesOf(Graph.Data), *state)
            : state                                                    ? std::optional(EndBox())
                                                                       : std::nullopt;
        if (!to)
            return;
        std::string key = LogicMapKey(Graph.Data, element);
        const bool selected = IsSelected(key);
        Map.Arrows.push_back({ .Key = std::move(key), .From = element.State, .To = *to, .Label = std::move(label),
                               .Tone = tone, .Selected = selected });
    }

    void AddStep(const LogicGraphElement& element, const JsonValue& step)
    {
        AddElement(element, step, LogicStepSentence(step, Wording));
        NoteOnLast(ReadMemberString(step, kKey), MapTone::Quiet);
        for (const LogicOutlet& outlet : LogicOutletsOf(step))
            Map.Boxes.back().Outlets.push_back({ .Key = outlet.Key, .Label = LabelOf(step, outlet) });
    }

    // With when it may be taken, for an option that says.
    [[nodiscard]] std::string LabelOf(const JsonValue& step, const LogicOutlet& outlet) const
    {
        const JsonValue::Array& elements = JsonElementsOf(FindMember(step, outlet.Member->Name));
        if (!outlet.Index || *outlet.Index >= elements.size())
            return outlet.Label;
        const auto when = std::ranges::find(outlet.Member->Each, LogicMemberForm::Conditions, &LogicStepMember::Form);
        const JsonValue* asked =
            when != outlet.Member->Each.end() ? FindMember(elements[*outlet.Index], when->Name) : nullptr;
        return IsUnconditional(asked) ? outlet.Label
                                      : std::format("{}, if {}", outlet.Label, WordsForConditions(Wording, asked));
    }

    void AddWires(const LogicGraphElement& element, const JsonValue& step)
    {
        const JsonValue::Array& steps =
            JsonElementsOf(FindMember(StatesOf(Graph.Data)[element.State], kLogicFlowSteps));
        const std::vector<LogicOutlet> outlets = LogicOutletsOf(step);
        for (std::size_t i = 0; i < outlets.size(); ++i)
            if (const std::optional<std::size_t> to = PlaceOf(steps, outlets[i].To))
            {
                std::string key = LogicMapKey(Graph.Data, element, outlets[i].Key);
                const bool selected = IsSelected(key);
                Map.Arrows.push_back({ .Key = std::move(key), .From = element.Index, .Outlet = i, .To = *to,
                                       .Selected = selected });
            }
    }

    [[nodiscard]] std::string LeavesFor(const LogicGraphElement& element, const JsonValue& exit) const
    {
        const std::optional<std::string> state = StateLeftFor(element, exit);
        if (!state)
            return "Leads nowhere";
        return state->empty() ? std::string("Ends the graph")
                              : std::format("Goes to {}", WordsForNamed(Wording, kStates, *state));
    }

    const LogicMapSource& Graph;
    AuthoredWording Wording;
    BoxMap Map;
    std::optional<std::size_t> End;
};
} // namespace

std::optional<Vec2d> LogicDrawnAt(const JsonValue& element)
{
    const JsonValue::Array& at = JsonElementsOf(FindMember(element, kLogicDrawnAt));
    if (at.size() != 2 || !at[0].IsNumber() || !at[1].IsNumber())
        return std::nullopt;
    return Vec2d(static_cast<float>(at[0].AsNumber()), static_cast<float>(at[1].AsNumber()));
}

BoxMap MapLogicStates(const LogicMapSource& graph)
{
    return LogicMapBuilder(graph).States();
}

BoxMap MapLogicFlow(const LogicMapSource& graph, std::size_t state)
{
    return LogicMapBuilder(graph).Flow(state);
}

std::optional<std::size_t> LogicStateLedTo(const JsonValue& data, std::string_view key)
{
    const std::optional<LogicMapPart> part = ParseLogicMapKey(data, key);
    if (!part || !part->Outlet.empty())
        return std::nullopt;
    if (part->Element.List == kStates)
        return part->Element.Index;
    const std::optional<std::string> state = StateLeftFor(part->Element, *FindLogicGraphElement(data, part->Element));
    return state ? PlaceOf(StatesOf(data), *state) : std::nullopt;
}
