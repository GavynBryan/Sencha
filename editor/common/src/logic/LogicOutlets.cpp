#include "logic/LogicOutlets.h"

#include "data/DataArrayEdit.h"
#include "data/JsonObjectEdit.h"
#include "logic/LogicExitRows.h"

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
// What a refusal's exit is written under when it stands for every reason with none of its own.
constexpr std::string_view kAnyReason = "*";

std::string WrittenName(const JsonValue* written)
{
    return written != nullptr && written->IsString() ? written->AsString() : std::string();
}

// A list whose elements are the names themselves has one member, with no name.
const JsonValue* InElement(const JsonValue& element, const LogicStepMember& member)
{
    return member.Name.empty() ? &element : FindMember(element, member.Name);
}

class OutletsOfStep
{
public:
    explicit OutletsOfStep(const JsonValue& step)
        : Step(step)
    {
    }

    std::vector<LogicOutlet> Take(const LogicStepKind& kind)
    {
        // The branches of a join are what it is, and have no word for one.
        AppendMember(kind.What, "Branch");
        for (const LogicStepMember& member : kind.Members)
            AppendMember(member, member.Label);
        if (kind.Part != LogicStepPart::Finish)
            AppendMember(kLogicNextMember, {});
        return std::move(Found);
    }

private:
    // `eachCalled` is what one of several under it is called.
    void AppendMember(const LogicStepMember& member, std::string_view eachCalled)
    {
        switch (member.Form)
        {
        case LogicMemberForm::Exit:
            Append(member, std::string(member.Name), std::string(member.Label), FindMember(Step, member.Name));
            break;
        case LogicMemberForm::RefusalExits: AppendRefusals(member); break;
        case LogicMemberForm::List: AppendListed(member, eachCalled); break;
        default: break;
        }
    }

    LogicOutlet& Append(const LogicStepMember& member, std::string key, std::string label, const JsonValue* written)
    {
        return Found.emplace_back(LogicOutlet{ .Key = std::move(key), .Label = std::move(label),
                                               .To = WrittenName(written), .Member = &member });
    }

    void AppendRefusals(const LogicStepMember& member)
    {
        const JsonValue* written = FindMember(Step, member.Name);
        if (written != nullptr && written->IsObject())
            for (const auto& [reason, to] : written->AsObject())
                if (reason != kAnyReason)
                    Append(member, std::format("{}.{}", member.Name, reason),
                           std::format("{}: {}", member.Label, reason), &to);
        Append(member, std::format("{}.{}", member.Name, kAnyReason), std::string(member.Label),
               written != nullptr ? FindMember(*written, kAnyReason) : nullptr);
    }

    void AppendListed(const LogicStepMember& list, std::string_view called)
    {
        const JsonValue::Array& elements = JsonElementsOf(FindMember(Step, list.Name));
        const auto first = std::ranges::find(list.Each, LogicMemberForm::Exit, &LogicStepMember::Form);
        for (std::size_t i = 0; i < elements.size(); ++i)
        {
            const std::string name = std::format("{} {}", called, i + 1);
            for (auto each = first; each != list.Each.end(); ++each)
                if (each->Form == LogicMemberForm::Exit)
                    AppendOfElement(list, *each, i, each == first ? name : std::format("{}: {}", name, each->Label),
                                    InElement(elements[i], *each));
        }
        if (first != list.Each.end())
            AppendOfElement(list, *first, elements.size(), std::format("+ {}", called), nullptr);
    }

    void AppendOfElement(const LogicStepMember& list, const LogicStepMember& each, std::size_t index,
                         std::string label, const JsonValue* written)
    {
        const std::string key = each.Name.empty() ? std::format("{}.{}", list.Name, index)
                                                  : std::format("{}.{}.{}", list.Name, index, each.Name);
        LogicOutlet& outlet = Append(list, key, std::move(label), written);
        outlet.OfElement = &each;
        outlet.Index = index;
    }

    const JsonValue& Step;
    std::vector<LogicOutlet> Found;
};

void WriteName(JsonValue& owner, std::string_view member, std::string_view name)
{
    if (name.empty())
        EraseMember(owner, member);
    else
        SetMember(owner, member, JsonValue(std::string(name)));
}

bool LeadRefusal(JsonValue& step, const LogicOutlet& outlet, std::string_view to)
{
    const std::string_view reason = std::string_view(outlet.Key).substr(outlet.Member->Name.size() + 1);
    const JsonValue* written = FindMember(step, outlet.Member->Name);
    JsonValue exits = written != nullptr && written->IsObject() ? *written : JsonValue(JsonValue::Object{});
    WriteName(exits, reason, to);
    if (exits.AsObject().empty())
        EraseMember(step, outlet.Member->Name);
    else
        SetMember(step, outlet.Member->Name, std::move(exits));
    return true;
}

bool LeadElement(JsonValue& step, const LogicOutlet& outlet, std::string_view to)
{
    if (JsonValue* list = FindMember(step, outlet.Member->Name); list == nullptr || !list->IsArray())
        SetMember(step, outlet.Member->Name, JsonValue(JsonValue::Array{}));
    JsonValue& list = *FindMember(step, outlet.Member->Name);
    const LogicStepMember& each = *outlet.OfElement;
    const bool goes = to.empty() && (each.Needed || each.Name.empty());
    if (*outlet.Index == list.Size())
    {
        if (to.empty())
            return false;
        InsertDataArrayElement(list, list.Size(), JsonValue(JsonValue::Object{}));
    }
    if (goes)
        return DeleteDataArrayElement(list, *outlet.Index) == DataArrayEditResult::Applied;
    JsonValue& element = list.AsArray()[*outlet.Index];
    if (each.Name.empty())
        element = JsonValue(std::string(to));
    else
        WriteName(element, each.Name, to);
    return true;
}
} // namespace

std::vector<LogicOutlet> LogicOutletsOf(const JsonValue& step)
{
    const LogicStepKind* kind = LogicStepKindOf(step);
    return kind != nullptr ? OutletsOfStep(step).Take(*kind) : std::vector<LogicOutlet>{};
}

bool LeadLogicOutlet(JsonValue& step, std::string_view outlet, std::string_view to)
{
    const std::vector<LogicOutlet> outlets = LogicOutletsOf(step);
    const auto led = std::ranges::find(outlets, outlet, &LogicOutlet::Key);
    if (led == outlets.end())
        return false;
    if (led->Member->Form == LogicMemberForm::RefusalExits)
        return LeadRefusal(step, *led, to);
    if (led->Index)
        return LeadElement(step, *led, to);
    if (to.empty() && led->Member->Needed)
        return false;
    WriteName(step, led->Member->Name, to);
    return true;
}
