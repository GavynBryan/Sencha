#include <logic/graph/LogicGraphSnapshot.h>

#include <authored/SavedAuthoredValue.h>
#include <authored/SavedOccurrence.h>
#include <core/json/JsonWholeNumber.h>
#include <world/serialization/RemainingTicks.h>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace
{
using Snapshot = LogicGraphSnapshot;

constexpr std::string_view kStep = "step";
constexpr std::string_view kList = "list_places";
constexpr std::string_view kBy = "instigator";

struct HoldStatusName
{
    LogicHold::Status Is = LogicHold::Status::Waiting;
    std::string_view Name;
};

constexpr std::array<HoldStatusName, 4> kHoldStatuses = { {
    { LogicHold::Status::Waiting, "waiting" },
    { LogicHold::Status::Held, "held" },
    { LogicHold::Status::Completed, "completed" },
    { LogicHold::Status::Failed, "failed" },
} };

// Writes an object, leaving out what says nothing.
class SavedObject
{
public:
    explicit SavedObject(const World& world)
        : Entities(world)
    {
    }

    void Add(std::string_view key, JsonValue value) { Members.emplace_back(std::string(key), std::move(value)); }
    void Text(std::string_view key, const std::string& text)
    {
        if (!text.empty())
            Add(key, text);
    }
    void Number(std::string_view key, double number)
    {
        if (number != 0.0)
            Add(key, number);
    }
    void Index(std::string_view key, std::uint16_t index)
    {
        if (index != kNoLogicFlow)
            Add(key, static_cast<double>(index));
    }
    void Path(const LogicPath& path)
    {
        Add(kStep, path.Key);
        JsonValue::Array places;
        for (const std::uint16_t place : path.At)
            places.emplace_back(static_cast<double>(place));
        if (!places.empty())
            Add(kList, std::move(places));
    }
    void Values(std::string_view key, const std::vector<AuthoredValue>& values)
    {
        JsonValue::Array saved;
        for (const AuthoredValue& value : values)
            saved.push_back(SavedFormOfValue(value, Entities));
        if (!saved.empty())
            Add(key, std::move(saved));
    }
    void Entity(std::string_view key, const PersistableRef& ref)
    {
        const PersistentEntityId identity =
            ref.Target.IsValid() ? ref.Target : PersistableRefOf(Entities, ref.Entity).Target;
        if (identity.IsValid())
            Add(key, PersistentEntityIdToString(identity));
    }

    [[nodiscard]] JsonValue Take() { return std::move(Members); }

private:
    const World& Entities;
    JsonValue::Object Members;
};

// Reads what SavedObject writes; Ok() is false once a member was not what it should be.
class SavedReading
{
public:
    explicit SavedReading(const World& world)
        : Entities(world)
    {
    }

    [[nodiscard]] bool Ok() const { return Read; }

    std::string Text(const JsonValue& from, std::string_view key)
    {
        const JsonValue* text = from.Find(key);
        Read = Read && (text == nullptr || text->IsString());
        return text != nullptr && text->IsString() ? text->AsString() : std::string();
    }
    bool Is(const JsonValue& from, std::string_view key)
    {
        const JsonValue* is = from.Find(key);
        Read = Read && (is == nullptr || is->IsBool());
        return is != nullptr && is->IsBool() && is->AsBool();
    }
    template<typename Whole>
    Whole Number(const JsonValue& from, std::string_view key, Whole fallback = {})
    {
        const JsonValue* number = from.Find(key);
        return number != nullptr ? Number<Whole>(*number) : fallback;
    }
    LogicPath Path(const JsonValue& from)
    {
        LogicPath path{ .Key = Text(from, kStep), .At = {} };
        for (const JsonValue& place : List(from, kList))
            path.At.push_back(Number<std::uint16_t>(place));
        return path;
    }
    PersistableRef Entity(const JsonValue& from, std::string_view key)
    {
        return { .Entity = {},
                 .Target = PersistentEntityIdFromString(Text(from, key)).value_or(PersistentEntityId{}) };
    }
    AuthoredValue Value(const JsonValue& saved)
    {
        std::optional<AuthoredValue> value = ValueFromSavedForm(saved, Entities);
        Read = Read && value.has_value();
        return value ? std::move(*value) : AuthoredValue{};
    }
    LogicChoicePlace Place(const JsonValue& choice)
    {
        const LogicChoicePlace place{ .Next = Number<std::uint32_t>(choice, "next"),
                                      .Taken = Number<std::uint32_t>(choice, "taken") };
        Read = Read && place.Next < kMostLogicOptions;
        return place;
    }
    std::vector<AuthoredValue> Values(const JsonValue& from, std::string_view key)
    {
        std::vector<AuthoredValue> values;
        for (const JsonValue& value : List(from, key))
            values.push_back(Value(value));
        return values;
    }
    std::vector<Snapshot::Given> Given(const JsonValue& hold)
    {
        std::vector<Snapshot::Given> given;
        const JsonValue* saved = hold.Find("given");
        Read = Read && (saved == nullptr || saved->IsObject());
        if (saved != nullptr && saved->IsObject())
            for (const auto& [argument, value] : saved->AsObject())
                given.push_back({ .Argument = argument, .Is = Value(value) });
        return given;
    }
    const JsonValue::Array& List(const JsonValue& from, std::string_view key)
    {
        static const JsonValue::Array none;
        const JsonValue* list = from.Find(key);
        Read = Read && (list == nullptr || list->IsArray());
        return list != nullptr && list->IsArray() ? list->AsArray() : none;
    }

private:
    template<typename Whole>
    Whole Number(const JsonValue& saved)
    {
        const std::optional<Whole> number = JsonWholeNumber<Whole>(saved);
        Read = Read && number.has_value();
        return number.value_or(Whole{});
    }

    const World& Entities;
    bool Read = true;
};

JsonValue SavedPart(const Snapshot::Part& part, const World& world)
{
    SavedObject saved(world);
    saved.Text("state", part.State);
    saved.Index("run_by", part.RunBy);
    saved.Number("entered", static_cast<double>(part.Entered));
    saved.Entity(kBy, part.Instigator);
    return saved.Take();
}

Snapshot::Part ReadPart(const JsonValue& saved, SavedReading& reading)
{
    return { .RunBy = reading.Number(saved, "run_by", kNoLogicFlow),
             .State = reading.Text(saved, "state"),
             .Entered = reading.Number<std::int64_t>(saved, "entered"),
             .Instigator = reading.Entity(saved, kBy) };
}

JsonValue SavedFlow(const Snapshot::Flow& flow, const World& world)
{
    SavedObject saved(world);
    saved.Path(flow.Step);
    saved.Text("kind", flow.Kind);
    if (flow.Ready)
        saved.Add("ready", true);
    saved.Text("began", flow.Began);
    saved.Number("part", flow.Part);
    saved.Index("parent", flow.Parent);
    saved.Text("branch", flow.Branch);
    saved.Text("goes_to", flow.GoesTo);
    saved.Number("list_at", flow.ListAt);
    saved.Values("list", flow.List);
    saved.Number("since", static_cast<double>(flow.Since));
    saved.Number(kRemainingTicks, static_cast<double>(flow.RemainingTicks));
    if (flow.Heard)
        saved.Add("heard", static_cast<double>(*flow.Heard));
    saved.Entity(kBy, flow.Instigator);
    return saved.Take();
}

Snapshot::Flow ReadFlow(const JsonValue& saved, SavedReading& reading)
{
    Snapshot::Flow flow{ .Step = reading.Path(saved),
                         .Kind = reading.Text(saved, "kind"),
                         .Ready = reading.Is(saved, "ready"),
                         .Began = reading.Text(saved, "began"),
                         .Part = reading.Number<std::uint16_t>(saved, "part"),
                         .Parent = reading.Number(saved, "parent", kNoLogicFlow),
                         .Branch = reading.Text(saved, "branch"),
                         .GoesTo = reading.Text(saved, "goes_to"),
                         .ListAt = reading.Number<std::uint16_t>(saved, "list_at"),
                         .List = reading.Values(saved, "list"),
                         .Since = reading.Number<std::int64_t>(saved, "since"),
                         .RemainingTicks = reading.Number<std::uint64_t>(saved, kRemainingTicks),
                         .Heard = {},
                         .Instigator = reading.Entity(saved, kBy) };
    if (saved.Find("heard") != nullptr)
        flow.Heard = reading.Number<std::uint64_t>(saved, "heard");
    return flow;
}

JsonValue SavedHold(const Snapshot::Hold& hold, const World& world)
{
    SavedObject saved(world);
    saved.Path(hold.Step);
    saved.Text("verb", hold.Verb);
    saved.Text("is", std::string(std::ranges::find(kHoldStatuses, hold.Is, &HoldStatusName::Is)->Name));
    saved.Number("part", hold.Part);
    saved.Index("flow", hold.Flow);
    JsonValue::Object given;
    for (const Snapshot::Given& one : hold.Given)
        given.emplace_back(one.Argument, SavedFormOfValue(one.Is, world));
    if (!given.empty())
        saved.Add("given", std::move(given));
    saved.Entity(kBy, hold.Instigator);
    return saved.Take();
}

Snapshot::Hold ReadHold(const JsonValue& saved, SavedReading& reading)
{
    const std::string is = reading.Text(saved, "is");
    const auto status = std::ranges::find(kHoldStatuses, std::string_view(is), &HoldStatusName::Name);
    return { .Step = reading.Path(saved),
             .Verb = reading.Text(saved, "verb"),
             .Is = status != kHoldStatuses.end() ? status->Is : LogicHold::Status::Waiting,
             .Part = reading.Number<std::uint16_t>(saved, "part"),
             .Flow = reading.Number(saved, "flow", kNoLogicFlow),
             .Given = reading.Given(saved),
             .Instigator = reading.Entity(saved, kBy),
             .Lease = 0 };
}

template<typename Item, typename Write>
void AddEach(JsonValue::Object& saved, std::string_view key, const std::vector<Item>& items, Write&& write)
{
    JsonValue::Array list;
    for (const Item& item : items)
        list.push_back(write(item));
    if (!list.empty())
        saved.emplace_back(std::string(key), std::move(list));
}

// A flow comes after the one that started it, a graph after the flow that runs it, and
// everything is in a part that is there.
bool HangsTogether(const Snapshot& snapshot)
{
    const auto flowIn = [&](std::uint16_t flow, std::uint16_t part) {
        return flow == kNoLogicFlow || (flow < snapshot.Flows.size() && snapshot.Flows[flow].Part == part);
    };
    for (std::size_t i = 0; i < snapshot.Parts.size(); ++i)
    {
        const std::uint16_t runBy = snapshot.Parts[i].RunBy;
        if ((i == 0) != (runBy == kNoLogicFlow)
            || (i > 0 && (runBy >= snapshot.Flows.size() || snapshot.Flows[runBy].Part >= i)))
            return false;
    }
    for (std::size_t i = 0; i < snapshot.Flows.size(); ++i)
    {
        const Snapshot::Flow& flow = snapshot.Flows[i];
        if (flow.Part >= snapshot.Parts.size() || !flowIn(flow.Parent, flow.Part)
            || (flow.Parent != kNoLogicFlow && flow.Parent >= i))
            return false;
    }
    return std::ranges::all_of(snapshot.Holds, [&](const Snapshot::Hold& hold) {
        return hold.Part < snapshot.Parts.size() && flowIn(hold.Flow, hold.Part);
    });
}

void ReadEvents(const JsonValue& saved, SavedReading& reading, AuthoredOccurrencePool& pool, const World& world,
                Snapshot& out)
{
    for (const JsonValue& event : reading.List(saved, "events"))
    {
        RecalledOccurrence recalled = OccurrenceFromSavedForm(event, pool, world);
        if (recalled.Occurrence)
        {
            out.Events.push_back({ .Occurrence = std::move(recalled.Occurrence),
                                   .SourceIdentity = recalled.Source,
                                   .Tick = reading.Number<std::int64_t>(event, "tick") });
            continue;
        }
        // The ones after it move up by one.
        const std::uint64_t left = out.Events.size();
        for (Snapshot::Flow& flow : out.Flows)
            if (flow.Heard && *flow.Heard > left)
                --*flow.Heard;
    }
}
} // namespace

JsonValue SavedFormOfSnapshot(const LogicGraphSnapshot& snapshot, const World& world)
{
    JsonValue::Object saved;
    if (snapshot.Ended)
    {
        saved.emplace_back("ended", true);
        return saved;
    }
    AddEach(saved, "parts", snapshot.Parts, [&](const Snapshot::Part& part) { return SavedPart(part, world); });
    AddEach(saved, "flows", snapshot.Flows, [&](const Snapshot::Flow& flow) { return SavedFlow(flow, world); });
    AddEach(saved, "holds", snapshot.Holds, [&](const Snapshot::Hold& hold) { return SavedHold(hold, world); });
    AddEach(saved, "values", snapshot.Values, [&](const Snapshot::Value& value) {
        SavedObject one(world);
        one.Path(value.Input);
        one.Add("value", SavedFormOfValue(value.Is, world));
        return one.Take();
    });
    AddEach(saved, "choices", snapshot.Choices, [&](const Snapshot::Choice& choice) {
        SavedObject one(world);
        one.Text(kStep, choice.Step);
        one.Number("next", choice.Place.Next);
        one.Number("taken", choice.Place.Taken);
        return one.Take();
    });
    if (snapshot.Drawn != 0)
        saved.emplace_back("drawn", static_cast<double>(snapshot.Drawn));
    AddEach(saved, "events", snapshot.Events, [&](const LogicHeardEvent& heard) {
        JsonValue one = SavedFormOfOccurrence(*heard.Occurrence, heard.SourceIdentity, world);
        one.AsObject().emplace_back("tick", static_cast<double>(heard.Tick));
        return one;
    });
    return saved;
}

std::optional<LogicGraphSnapshot> SnapshotFromSavedForm(const JsonValue& saved, AuthoredOccurrencePool& pool,
                                                        const World& world)
{
    if (!saved.IsObject())
        return std::nullopt;
    LogicGraphSnapshot out;
    if (const JsonValue* ended = saved.Find("ended"); ended != nullptr && ended->IsBool() && ended->AsBool())
    {
        out.Ended = true;
        return out;
    }
    SavedReading reading(world);
    for (const JsonValue& part : reading.List(saved, "parts"))
        out.Parts.push_back(ReadPart(part, reading));
    for (const JsonValue& flow : reading.List(saved, "flows"))
        out.Flows.push_back(ReadFlow(flow, reading));
    for (const JsonValue& hold : reading.List(saved, "holds"))
        out.Holds.push_back(ReadHold(hold, reading));
    for (const JsonValue& value : reading.List(saved, "values"))
        if (const JsonValue* is = value.Find("value"))
            out.Values.push_back({ .Input = reading.Path(value), .Is = reading.Value(*is) });
    for (const JsonValue& choice : reading.List(saved, "choices"))
        out.Choices.push_back({ .Step = reading.Text(choice, kStep), .Place = reading.Place(choice) });
    out.Drawn = reading.Number<std::uint32_t>(saved, "drawn");
    ReadEvents(saved, reading, pool, world, out);
    return reading.Ok() && HangsTogether(out) ? std::optional(std::move(out)) : std::nullopt;
}
