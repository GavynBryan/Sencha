#include "rehearsal/RehearsalHappeningsSection.h"

#include "logic/LogicCommandRows.h"
#include "logic/LogicStepWords.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"

#include <authored/VerbRegistry.h>
#include <core/json/JsonEquals.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace
{
constexpr std::string_view kDraft = "draft.";
constexpr std::string_view kHold = "hold.";
constexpr std::string_view kDo = "do";
constexpr std::string_view kDoTogether = "do_together";
constexpr std::string_view kFinish = "finish";
constexpr std::string_view kFail = "fail";

// `change` is given a copy to change, and answers whether that is kept.
template <typename Change>
PropertyEditResult ChangeCommands(JsonValue& commands, const AuthoringNames& names, Change change)
{
    const std::vector<LogicStepDesc> steps = LogicCommandSteps(&commands);
    JsonValue changed = commands;
    if (!change(changed, LogicCommandList{ .Names = names, .Steps = steps }))
        return PropertyEditResult::Refused;
    commands = std::move(changed);
    return PropertyEditResult::Applied;
}
} // namespace

void RehearsalHappeningsSection::Follow()
{
    if (Rehearsal == nullptr)
        return;
    for (Draft& draft : Drafts)
        draft.IsListenedFor = false;
    for (JsonValue& command : Rehearsal->Stage().CouldHappen())
    {
        auto known = std::ranges::find_if(Drafts, [&](const Draft& draft) { return JsonEquals(draft.Offered, command); });
        if (known == Drafts.end())
            known = Drafts.insert(Drafts.end(), { .Offered = command,
                                                  .Commands = JsonValue(JsonValue::Array{ command }),
                                                  .Number = ++Numbered });
        known->IsListenedFor = true;
    }
    std::erase_if(Drafts, [](const Draft& draft) {
        return !draft.Offered.IsNull() && !draft.IsListenedFor
            && JsonEquals(draft.Commands, JsonValue(JsonValue::Array{ draft.Offered }));
    });
}

void RehearsalHappeningsSection::Forget()
{
    Drafts.assign(1, {});
}

RehearsalHappeningsSection::Draft* RehearsalHappeningsSection::DraftAt(const PropertyKeyIndex& key)
{
    const auto found = std::ranges::find(Drafts, key.Index, &Draft::Number);
    return found != Drafts.end() ? &*found : nullptr;
}

std::vector<PropertyNode> RehearsalHappeningsSection::Nodes() const
{
    std::vector<PropertyNode> nodes;
    if (Rehearsal == nullptr || !Rehearsal->CanGoOn())
        return nodes;
    const AuthoringNames names = Rehearsal->Stage().Names();
    for (const Draft& draft : Drafts)
        if (draft.IsListenedFor)
            nodes.push_back(EventRow(draft, names));
    if (nodes.empty())
        nodes.push_back(NoteProperty("no_event", "", "It listens for no event now."));
    AppendHolds(nodes);
    nodes.push_back(OtherRow(names));
    return nodes;
}

PropertyNode RehearsalHappeningsSection::EventRow(const Draft& draft, const AuthoringNames& names) const
{
    PropertyNode rows;
    const std::vector<LogicStepDesc> steps = LogicCommandSteps(&draft.Commands);
    AppendCommandRows(std::format("{}{}.", kDraft, draft.Number), &draft.Commands, { .Names = names, .Steps = steps }, rows);
    PropertyNode row = std::move(rows.Children.front());
    row.Descriptor.Label = LogicStepSentence(draft.Commands.AsArray().front(), { .Names = names });
    row.Descriptor.Folded = true;
    row.Descriptor.Verbs.clear();
    AppendDoVerbs(row);
    return row;
}

PropertyNode RehearsalHappeningsSection::OtherRow(const AuthoringNames& names) const
{
    const Draft& draft = Drafts.front();
    PropertyNode row = GroupProperty(std::format("{}{}", kDraft, draft.Number), "Anything else");
    row.Descriptor.Tooltip = "Commands carried out as a level would, on what stands in for its entities.";
    const std::vector<LogicStepDesc> steps = LogicCommandSteps(&draft.Commands);
    AppendCommandRows(std::format("{}{}.", kDraft, draft.Number), &draft.Commands, { .Names = names, .Steps = steps }, row);
    if (!draft.Commands.AsArray().empty())
        AppendDoVerbs(row);
    return row;
}

void RehearsalHappeningsSection::AppendDoVerbs(PropertyNode& row) const
{
    row.Descriptor.Verbs.push_back({ .Id = std::string(kDo), .Label = "Do This" });
    if (!Rehearsal->Script().Acts.empty())
        row.Descriptor.Verbs.push_back({ .Id = std::string(kDoTogether), .Label = "Do Together with the Last" });
}

void RehearsalHappeningsSection::AppendHolds(std::vector<PropertyNode>& nodes) const
{
    const std::span<const RehearsedVerbs::Hold> held = Rehearsal->Stage().Verbs().Held();
    const VerbRegistry& verbs = *Rehearsal->Stage().Names().Verbs;
    for (std::size_t i = 0; i < held.size(); ++i)
    {
        PropertyNode row = NoteProperty(std::format("{}{}", kHold, i), std::format("Holds {}", held[i].Call.Name),
                                        held[i].Call.Given.value_or(""));
        if (verbs.Get(held[i].Verb)->Completes && held[i].Stands == LeaseStanding::Held)
            row.Descriptor.Verbs = { { .Id = std::string(kFinish), .Label = "Finish" },
                                     { .Id = std::string(kFail), .Label = "Fail" } };
        nodes.push_back(std::move(row));
    }
}

PropertyEditResult RehearsalHappeningsSection::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<PropertyKeyIndex> at = ParsePropertyKeyIndex(key, kDraft);
    Draft* draft = at && Rehearsal != nullptr ? DraftAt(*at) : nullptr;
    if (draft == nullptr)
        return PropertyEditResult::Gone;
    return ChangeCommands(draft->Commands, Rehearsal->Stage().Names(), [&](JsonValue& commands, const LogicCommandList& list) {
        return SetCommandValue(commands, list, at->Rest, value);
    });
}

PropertyEditResult RehearsalHappeningsSection::Act(std::string_view key, std::string_view verb, std::string_view choice)
{
    if (Rehearsal == nullptr)
        return PropertyEditResult::Gone;
    if (const std::optional<PropertyKeyIndex> hold = ParsePropertyKeyIndex(key, kHold))
        return Settle(hold->Index, verb);
    const std::optional<PropertyKeyIndex> at = ParsePropertyKeyIndex(key, kDraft);
    Draft* draft = at ? DraftAt(*at) : nullptr;
    if (draft == nullptr)
        return PropertyEditResult::Gone;
    if (verb == kDo || verb == kDoTogether)
        return Submit(*draft, verb == kDoTogether);
    return ChangeCommands(draft->Commands, Rehearsal->Stage().Names(), [&](JsonValue& commands, const LogicCommandList& list) {
        return ActOnCommands(commands, list, at->Rest, verb, choice);
    });
}

PropertyEditResult RehearsalHappeningsSection::Submit(const Draft& draft, bool together)
{
    std::vector<RehearsalAct> acts;
    for (const JsonValue& command : draft.Commands.AsArray())
        acts.push_back({ .Kind = RehearsalActKind::Does, .With = command });
    if (together)
        Rehearsal->ActTogether(std::move(acts));
    else
        Rehearsal->Act(std::move(acts));
    // A graph takes up what it heard in the tick after: without that one, nothing would seem to have come of it.
    const std::vector<RehearsalAct>& done = Rehearsal->Script().Acts;
    if (!done.empty() && Rehearsal->Now() == done.back().Tick)
        Rehearsal->GoOn(1);
    return PropertyEditResult::Applied;
}

PropertyEditResult RehearsalHappeningsSection::Settle(std::size_t hold, std::string_view verb)
{
    const std::span<const RehearsedVerbs::Hold> held = Rehearsal->Stage().Verbs().Held();
    if (hold >= held.size() || held[hold].Stands != LeaseStanding::Held || (verb != kFinish && verb != kFail))
        return PropertyEditResult::Gone;
    const RehearsedCall call = held[hold].Call;
    const auto which = std::ranges::count_if(held.first(hold + 1), [&](const RehearsedVerbs::Hold& other) {
        return other.Stands == LeaseStanding::Held && other.Call == call;
    });
    Rehearsal->Act({ { .Kind = verb == kFinish ? RehearsalActKind::Completes : RehearsalActKind::Fails,
                       .Of = call.Name,
                       .Given = call.Given,
                       .With = JsonValue(static_cast<double>(which)) } });
    return PropertyEditResult::Applied;
}
