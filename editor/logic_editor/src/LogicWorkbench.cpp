#include "LogicWorkbench.h"

#include "data/DataDocument.h"
#include "data/JsonObjectEdit.h"
#include "logic/LogicGraphAdvice.h"
#include "logic/LogicGraphKeys.h"
#include "logic/LogicOutlets.h"
#include "map/LogicGraphMap.h"
#include "map/LogicMapKeys.h"
#include "text/PathLeaf.h"

#include <assets/runtime/RuntimeAssets.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <format>
#include <utility>
#include <variant>

namespace
{
constexpr std::string_view kStates = "states";

std::size_t CountStates(const JsonValue& data)
{
    return JsonElementsOf(FindMember(data, kStates)).size();
}

// The graph the step at `box` runs; empty for anything else.
std::string GraphRunAt(const JsonValue& data, std::string_view box)
{
    const std::optional<LogicMapPart> part = ParseLogicMapKey(data, box);
    const JsonValue* step = part ? FindLogicGraphElement(data, part->Element) : nullptr;
    const LogicStepKind* kind = step != nullptr ? LogicStepKindOf(*step) : nullptr;
    if (kind == nullptr || kind->What.Form != LogicMemberForm::Graph)
        return {};
    return ReadMemberString(*FindMember(*step, kind->What.Name), "data");
}

// An outlet of a list is told by its place there, which is the same one's only while the list is as long.
bool IsSameOutlet(const JsonValue& was, const JsonValue& is, std::string_view outlet)
{
    const std::vector<LogicOutlet> before = LogicOutletsOf(was);
    const auto found = std::ranges::find(before, outlet, &LogicOutlet::Key);
    if (found == before.end() || !found->Index)
        return true;
    return std::ranges::count(before, found->Member, &LogicOutlet::Member)
        == std::ranges::count(LogicOutletsOf(is), found->Member, &LogicOutlet::Member);
}
} // namespace

LogicWorkbench::LogicWorkbench(RuntimeAssets& assets, DataDocumentStore& store,
                               std::vector<std::filesystem::path> roots, ProjectVocabulary& vocabulary)
    : Documents(store, DataDocumentsUnder(roots, { std::string(kLogicGraphType) }))
    , Assets(assets)
    , Roots(std::move(roots))
    , Vocabulary(vocabulary)
    , Files(ScanProjectFilesOfSubtype(Roots, kLogicGraphType))
{
}

void LogicWorkbench::Refresh()
{
    Files = ScanProjectFilesOfSubtype(Roots, kLogicGraphType);
    Vocabulary.Forget();
}

const JsonValue* LogicWorkbench::Data() const
{
    const DataDocument* graph = Documents.Active();
    return graph != nullptr ? graph->WholeData() : nullptr;
}

LogicWorkbench::Source LogicWorkbench::Now()
{
    const DataDocument* graph = Graph();
    // Asked first: it is what declares the names again, under a new revision.
    (void)Vocabulary.Names();
    return { .Path = graph != nullptr ? graph->VirtualPath() : std::string(),
             .Revision = graph != nullptr ? graph->Revision() : 0,
             .Names = Vocabulary.Revision(),
             .Documents = Documents.Store().Revision() };
}

const LogicWorkbench::Reading& LogicWorkbench::Read()
{
    Source now = Now();
    if (now == Last.From)
        return Last;
    const JsonValue before = std::move(Last.Data);
    const JsonValue* data = Data();
    Last = { .From = std::move(now), .Data = data != nullptr ? *data : JsonValue(), .Outline = nullptr,
             .Problems = {}, .Advice = {} };
    ForgetMap();
    WantNoStep();
    if (data != nullptr)
    {
        const VocabularyCatalog& names = Vocabulary.Names();
        Last.Outline = std::make_unique<LogicGraphOutline>(*data, names, LogicGraphsIn(Documents.Store()));
        Last.Problems = CheckLogicGraph(*data, Last.From.Path, names.Names(), Assets.Registry, Documents.Store());
        Last.Advice = AdviseOnLogicGraph(*data, Last.Outline->Names());
    }
    Follow(before);
    return Last;
}

void LogicWorkbench::Follow(const JsonValue& before)
{
    const JsonValue& now = Last.Data;
    if (Followed != Last.From.Path)
    {
        Followed = Last.From.Path;
        GoTo(CountStates(now) == 1 ? std::optional<std::size_t>(0) : std::nullopt);
        return;
    }
    if (InsideState)
    {
        const std::optional<LogicGraphElement> state =
            FollowLogicGraphElement(before, now, { .List = kStates, .Index = *InsideState });
        if (!state)
        {
            GoTo(std::nullopt);
            return;
        }
        InsideState = state->Index;
    }
    std::vector<std::string> kept;
    for (const std::string& key : SelectedKeys)
        if (const std::optional<LogicMapPart> part = ParseLogicMapKey(before, key))
            if (const std::optional<LogicGraphElement> same = FollowLogicGraphElement(before, now, part->Element);
                same
                && IsSameOutlet(*FindLogicGraphElement(before, part->Element), *FindLogicGraphElement(now, *same),
                                part->Outlet))
                kept.push_back(LogicMapKey(now, *same, part->Outlet));
    std::erase_if(kept, [&](const std::string& key) { return !IsThere(key); });
    SelectedKeys = std::move(kept);
}

const LogicGraphOutline* LogicWorkbench::Outline()
{
    return Read().Outline.get();
}

std::optional<std::size_t> LogicWorkbench::Inside()
{
    (void)Read();
    return InsideState;
}

void LogicWorkbench::GoTo(std::optional<std::size_t> state)
{
    InsideState = state;
    ++PlaceShown;
    ++SubjectShown;
    Select({});
}

void LogicWorkbench::Enter(std::size_t state)
{
    (void)Read();
    if (const JsonValue* data = Data(); data != nullptr && state < CountStates(*data))
        GoTo(state);
}

void LogicWorkbench::Leave()
{
    const std::optional<std::size_t> left = Inside();
    GoTo(std::nullopt);
    if (left)
        Select({ LogicMapKey(*Data(), { .List = kStates, .Index = *left }) });
}

bool LogicWorkbench::IsThere(std::string_view key) const
{
    const JsonValue* data = Data();
    const std::optional<LogicMapPart> part = data != nullptr ? ParseLogicMapKey(*data, key) : std::nullopt;
    if (!part || part->Outlet.empty())
        return part.has_value();
    const std::vector<LogicOutlet> outlets = LogicOutletsOf(*FindLogicGraphElement(*data, part->Element));
    const auto outlet = std::ranges::find(outlets, part->Outlet, &LogicOutlet::Key);
    return outlet != outlets.end() && !outlet->To.empty();
}

const std::vector<std::string>& LogicWorkbench::Selected()
{
    (void)Read();
    return SelectedKeys;
}

void LogicWorkbench::Select(std::vector<std::string> keys)
{
    (void)Read();
    std::erase_if(keys, [&](const std::string& key) { return !IsThere(key); });
    if (keys != SelectedKeys)
        ++SubjectShown;
    SelectedKeys = std::move(keys);
    FocusPath.clear();
    WantNoStep();
    ForgetMap();
}

void LogicWorkbench::TakeSelection(const MapSelect& select)
{
    std::vector<std::string> keys = select.Toggles ? Selected() : std::vector<std::string>{};
    for (const std::vector<std::string>* picked : { &select.Boxes, &select.Arrows })
        for (const std::string& key : *picked)
            if (std::erase(keys, key) == 0)
                keys.push_back(key);
    Select(std::move(keys));
}

std::optional<LogicGraphElement> LogicWorkbench::SelectedElement()
{
    if (Selected().size() != 1)
        return std::nullopt;
    const std::optional<LogicMapPart> part = ParseLogicMapKey(*Data(), SelectedKeys.front());
    return part ? std::optional(part->Element) : std::nullopt;
}

bool LogicWorkbench::IsStateSelected()
{
    const std::optional<LogicGraphElement> selected = SelectedElement();
    return selected && selected->List == kStates;
}

std::string LogicWorkbench::RowOf(const LogicGraphElement& element)
{
    return Graph()->Composes() ? LogicGraphElementPathByKey(*Data(), element) : LogicGraphElementPath(element);
}

std::string LogicWorkbench::ShownPath()
{
    std::optional<LogicGraphElement> shown = SelectedElement();
    if (!shown && InsideState)
        shown = LogicGraphElement{ .List = kStates, .Index = *InsideState };
    return shown ? RowOf(*shown) : std::string();
}

std::string LogicWorkbench::Focus()
{
    const std::optional<LogicMapPart> part = FocusPath.empty() && Selected().size() == 1
        ? ParseLogicMapKey(*Data(), SelectedKeys.front())
        : std::nullopt;
    return part && !part->Outlet.empty() ? std::format("{}.{}", ShownPath(), part->Outlet) : FocusPath;
}

void LogicWorkbench::Reveal(std::string_view path)
{
    (void)Read();
    const JsonValue* data = Data();
    const std::optional<LogicGraphKey> at = data != nullptr ? ParseLogicGraphKey(*data, path) : std::nullopt;
    const std::optional<std::size_t> state =
        at && IsLogicStateList(at->Element.List) ? std::optional(at->Element.State) : std::nullopt;
    if (state != InsideState)
        GoTo(state);
    const bool isOnMap = state || (at && at->Element.List == kStates);
    Select(isOnMap ? std::vector{ LogicMapKey(*data, at->Element) } : std::vector<std::string>{});
    if (!at)
        FocusPath = std::string(path);
    else if (!at->Rest.empty())
        FocusPath = std::format("{}.{}", RowOf(at->Element), at->Rest);
    else if (!isOnMap)
        FocusPath = RowOf(at->Element);
}

const LogicWorkbench::Shown& LogicWorkbench::Map()
{
    const Reading& read = Read();
    if (MapShown.Revision != 0)
        return MapShown;
    MapShown.Revision = ++MapsMade;
    MapShown.Map = {};
    if (read.Outline == nullptr)
        return MapShown;
    const LogicMapSource graph{ .Data = *Data(), .Names = read.Outline->Names(), .Problems = read.Problems,
                                .Advice = read.Advice, .Selected = SelectedKeys };
    MapShown.Map = InsideState ? MapLogicFlow(graph, *InsideState) : MapLogicStates(graph);
    return MapShown;
}

std::vector<Problem> LogicWorkbench::Problems()
{
    const Reading& read = Read();
    std::vector<Problem> problems;
    if (read.Outline == nullptr)
        return problems;
    const DocumentRef document = Documents.RefOf(*Graph());
    const std::string_view name = PathLeaf(read.From.Path);
    const auto report = [&](const std::vector<LogicGraphProblem>& said, ProblemSeverity severity) {
        for (const LogicGraphProblem& problem : said)
            problems.push_back({ .Severity = severity, .Message = std::format("{}: {}", name, problem.Message),
                                 .Location = problem.Path, .Document = document });
    };
    report(read.Problems, ProblemSeverity::Error);
    report(read.Advice, ProblemSeverity::Info);
    return problems;
}

bool LogicWorkbench::Edit(const std::function<bool(JsonValue& data)>& change)
{
    const JsonValue* data = Data();
    if (data == nullptr)
        return false;
    JsonValue changed = *data;
    return change(changed) && Documents.ApplyWhole(*Graph(), std::move(changed), DataEdit::Step);
}

bool LogicWorkbench::Add(const std::function<std::optional<std::string>(JsonValue& data)>& change)
{
    std::optional<std::string> added;
    const bool did = Edit([&](JsonValue& data) {
        added = change(data);
        return added.has_value();
    });
    if (did)
    {
        (void)Read();
        Select({ *added });
    }
    return did;
}

bool LogicWorkbench::Take(const MapAsk& ask)
{
    if (const auto* select = std::get_if<MapSelect>(&ask))
        TakeSelection(*select);
    else if (const auto* open = std::get_if<MapOpen>(&ask))
        OpenPart(open->Key);
    else if (const auto* move = std::get_if<MapMove>(&ask))
        (void)Edit([&](JsonValue& data) { return MoveOnLogicMap(data, move->Places); });
    else if (const auto* lead = std::get_if<MapReconnect>(&ask))
        (void)Edit([&](JsonValue& data) { return LeadOnLogicMap(data, *lead); });
    else if (const auto* connect = std::get_if<MapConnect>(&ask))
        return Connect(*connect);
    return false;
}

void LogicWorkbench::OpenPart(const std::string& key)
{
    (void)Read();
    const JsonValue* data = Data();
    if (data == nullptr)
        return;
    if (const std::optional<LogicMapPart> part = ParseLogicMapKey(*data, key); !part || !part->Outlet.empty())
        return;
    if (const std::optional<std::size_t> state = LogicStateLedTo(*data, key))
    {
        GoTo(state);
        return;
    }
    // One that cannot be opened is among the graph's problems already.
    std::string error;
    if (const std::string graph = GraphRunAt(*data, key); !graph.empty())
        (void)Documents.OpenOrFocus(graph, error);
}

bool LogicWorkbench::Connect(const MapConnect& arrow)
{
    const LogicGraphOutline* outline = Outline();
    if (outline == nullptr)
        return false;
    if (arrow.To)
    {
        (void)Add([&](JsonValue& data) { return ConnectOnLogicMap(data, arrow, *outline); });
        return false;
    }
    if (!InsideState)
    {
        (void)Add([&](JsonValue& data) { return AddStateOnLogicMap(data, arrow.At, arrow.From, *outline); });
        return false;
    }
    const std::optional<LogicMapPart> from = ParseLogicMapKey(*Data(), arrow.From);
    if (!from || !arrow.Outlet)
        return false;
    Wanted = LogicStepWanted{ .State = *InsideState, .After = from->Element, .Outlet = *arrow.Outlet, .At = arrow.At };
    return true;
}

void LogicWorkbench::AddStep(std::string_view choice)
{
    const LogicGraphOutline* outline = Outline();
    if (outline == nullptr || !InsideState)
        return;
    LogicStepWanted wanted{ .State = *InsideState };
    if (Wanted)
        wanted = *Wanted;
    else if (const std::optional<LogicGraphElement> selected = SelectedElement();
             selected && selected->List == kLogicFlowSteps)
    {
        const std::string outlet = ParseLogicMapKey(*Data(), SelectedKeys.front())->Outlet;
        wanted.After = selected;
        wanted.Outlet = outlet.empty() ? "next" : outlet;
    }
    const auto add = [&](JsonValue& data) { return AddStepOnLogicMap(data, wanted, choice, *outline); };
    if (Add(add) || !wanted.After)
        return;
    // Nothing leads to where a flow begins, nor on from where one ends.
    wanted.After.reset();
    (void)Add(add);
}

void LogicWorkbench::AddHold(std::string_view choice)
{
    if (const LogicGraphOutline* outline = Outline(); outline != nullptr && InsideState)
        (void)Add([&](JsonValue& data) { return AddHoldOnLogicMap(data, *InsideState, choice, *outline); });
}

void LogicWorkbench::AddState()
{
    const LogicGraphOutline* outline = Outline();
    if (outline == nullptr)
        return;
    if (InsideState)
        GoTo(std::nullopt);
    (void)Add([&](JsonValue& data) { return AddStateOnLogicMap(data, std::nullopt, std::nullopt, *outline); });
}

void LogicWorkbench::StartHere()
{
    if (IsStateSelected())
        (void)Edit([&](JsonValue& data) {
            const std::string key = ReadMemberString(*FindLogicGraphElement(data, *SelectedElement()), "key");
            SetMember(data, "start", JsonValue(key));
            return !key.empty();
        });
}

void LogicWorkbench::DuplicateSelected()
{
    if (const std::optional<LogicGraphElement> original = SelectedElement())
        (void)Add([&](JsonValue& data) -> std::optional<std::string> {
            const std::optional<LogicGraphElement> copy = DuplicateLogicGraphElement(data, *original);
            return copy ? std::optional(LogicMapKey(data, *copy)) : std::nullopt;
        });
}

void LogicWorkbench::DeleteSelected()
{
    const std::vector<std::string> keys = Selected();
    if (Edit([&](JsonValue& data) { return DeleteOnLogicMap(data, keys); }))
        Select({});
}
