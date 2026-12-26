#include "logic/LogicStepWords.h"

#include "json/JsonObjectEdit.h"

#include <authored/AuthoredPhrase.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/HeardEvent.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <optional>
#include <span>
#include <utility>

namespace
{
struct SaidMember
{
    const LogicStepMember& Member;
    const JsonValue& Owner;
    const JsonValue& Written;
    const AuthoredWording& Wording;

    [[nodiscard]] std::string Text() const { return Written.IsString() ? Written.AsString() : std::string(); }
};

// "One at random", said in the middle of a sentence.
std::string InMidSentence(std::string_view label)
{
    std::string text(label);
    if (!text.empty())
        text.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(text.front())));
    return text;
}

std::optional<std::string> SayNothing(const SaidMember& said)
{
    const bool off = said.Written.IsBool() && !said.Written.AsBool();
    return off ? std::nullopt : std::optional(std::string());
}

std::optional<std::string> SayText(const SaidMember& said)
{
    return WordsForNamed(said.Wording, {}, said.Text());
}

std::optional<std::string> SayChoice(const SaidMember& said)
{
    const auto choice = std::ranges::find(said.Member.Choices, said.Text(), &LogicMemberChoice::Name);
    return choice != said.Member.Choices.end() ? InMidSentence(choice->Label) : SayText(said);
}

std::optional<std::string> SayState(const SaidMember& said)
{
    return WordsForNamed(said.Wording, "states", said.Text());
}

std::optional<std::string> SaySlot(const SaidMember& said)
{
    return WordsForNamed(said.Wording, "slots", said.Text());
}

std::optional<std::string> SayVerb(const SaidMember& said)
{
    return WordsForVerb(said.Wording, said.Text(), FindMember(said.Owner, "arguments"));
}

std::string WhereItHappens(const SaidMember& said)
{
    if (IsHeardAnywhere(said.Owner))
        return "anything";
    const JsonValue* at = FindMember(said.Owner, kHeardAt.Name);
    return at != nullptr ? WordsForValue(said.Wording, *at) : std::string("this");
}

std::optional<std::string> SayEvent(const SaidMember& said)
{
    return WordsForEvent(said.Wording, said.Text(), WhereItHappens(said), FindMember(said.Owner, kHeardWith.Name));
}

std::optional<std::string> SayValue(const SaidMember& said)
{
    return WordsForValue(said.Wording, said.Written);
}

std::optional<std::string> SaySeconds(const SaidMember& said)
{
    DataFieldSchema seconds = MakeDataField(DataFieldKind::Float, {}, {});
    seconds.Units = "s";
    const JsonValue::Array& bounds = JsonElementsOf(FindMember(said.Written, "between"));
    if (bounds.size() != 2)
        return WordsForValue(said.Wording, said.Written, seconds);
    return std::format("between {} and {}", WordsForValue(said.Wording, bounds[0], seconds),
                       WordsForValue(said.Wording, bounds[1], seconds));
}

std::optional<std::string> SayConditions(const SaidMember& said)
{
    return IsUnconditional(&said.Written) ? std::nullopt
                                          : std::optional(WordsForConditions(said.Wording, &said.Written));
}

// The forms a phrase can say.
struct MemberWords
{
    LogicMemberForm Form;
    std::optional<std::string> (*Say)(const SaidMember& said);
};
constexpr std::array<MemberWords, 19> kMemberWords{ {
    { LogicMemberForm::Mark, SayNothing },
    { LogicMemberForm::Toggle, SayNothing },
    { LogicMemberForm::Number, SayValue },
    { LogicMemberForm::Choice, SayChoice },
    { LogicMemberForm::Tag, SayText },
    { LogicMemberForm::ResultName, SayText },
    { LogicMemberForm::Verb, SayVerb },
    { LogicMemberForm::Lease, SayVerb },
    { LogicMemberForm::Event, SayEvent },
    { LogicMemberForm::Graph, SayValue },
    { LogicMemberForm::Value, SayValue },
    { LogicMemberForm::Entity, SayValue },
    { LogicMemberForm::Seconds, SaySeconds },
    { LogicMemberForm::Conditions, SayConditions },
    { LogicMemberForm::Step, SayText },
    { LogicMemberForm::HoldStep, SayText },
    { LogicMemberForm::State, SayState },
    { LogicMemberForm::Variable, SayText },
    { LogicMemberForm::ListSlot, SaySlot },
} };

const LogicStepMember* MemberNamed(const LogicStepMember* what, std::span<const LogicStepMember> others,
                                   std::string_view name)
{
    if (what != nullptr && what->Name == name)
        return what;
    const auto found = std::ranges::find(others, name, &LogicStepMember::Name);
    return found != others.end() ? &*found : nullptr;
}

std::string SayWithMembers(std::string_view phrase, const LogicStepMember* what,
                           std::span<const LogicStepMember> others, const JsonValue& owner,
                           const AuthoredWording& wording)
{
    return SayAuthoredPhrase(phrase, [&](std::string_view name, AuthoredPhrasePlace) -> std::optional<std::string> {
        const LogicStepMember* member = MemberNamed(what, others, name);
        const JsonValue* written = member != nullptr ? FindMember(owner, name) : nullptr;
        if (written == nullptr)
            return std::nullopt;
        const auto form = std::ranges::find(kMemberWords, member->Form, &MemberWords::Form);
        return form != kMemberWords.end() ? form->Say({ *member, owner, *written, wording }) : std::nullopt;
    });
}
} // namespace

std::string LogicStepSentence(const JsonValue& step, const AuthoredWording& wording)
{
    const LogicStepKind* kind = LogicStepKindOf(step);
    if (kind == nullptr)
        return "Not a step";
    return SayWithMembers(kind->Phrase, &kind->What, kind->Members, step, wording);
}

std::string LogicStateExitSentence(const JsonValue& exit, const AuthoredWording& wording)
{
    return SayWithMembers(LogicStateExitPhrase(exit), nullptr, LogicStateExitMembers(), exit, wording);
}
