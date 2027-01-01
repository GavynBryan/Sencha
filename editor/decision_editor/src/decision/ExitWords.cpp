#include "decision/ExitWords.h"

#include "decision/QuestionWords.h"
#include "json/JsonObjectEdit.h"
#include "vocabulary/AuthoredWords.h"

#include <core/text/JoinText.h>

#include <algorithm>
#include <format>
#include <vector>

std::string WordsForExitEvent(DecisionExitEvent event, std::string_view tactic)
{
    if (event == DecisionExitEvent::NothingPossible)
        return "with nothing possible";
    return tactic.empty() ? std::string("when done") : std::format("when {} is done", tactic);
}

std::string WordsForExit(const AuthoringNames& names, const JsonValue& exit)
{
    std::vector<std::string> parts;
    const auto& events = EnumSchema<DecisionExitEvent>::Values;
    const auto on = std::ranges::find(events, ReadMemberString(exit, "on"), &EnumValue<DecisionExitEvent>::Name);
    if (on != events.end())
        parts.push_back(WordsForExitEvent(on->Value, ReadMemberString(exit, "tactic")));
    if (const JsonValue* when = FindMember(exit, "when"); !IsUnconditional(when))
        parts.push_back(WordsForRules(names, when));
    if (IsJsonTrue(FindMember(exit, "interrupts")))
        parts.push_back("whatever it is doing");
    return JoinText(parts, ", ");
}
