#include "logic/LogicGraphAdvice.h"

#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphEdits.h"
#include "logic/LogicGraphKeys.h"

#include <logic/steps/HeardEvent.h>
#include <logic/steps/LogicStepKind.h>

#include <format>
#include <string>

namespace
{
// The query that answers for what `step` waits to hear, or null. One is asked of a single thing, so none answers for
// what is heard anywhere.
const AuthoredQueryDefinition* AnswersForWait(const JsonValue& step, const AuthoringNames& names)
{
    const LogicStepKind* kind = LogicStepKindOf(step);
    if (kind == nullptr || kind->Part != LogicStepPart::Wait || kind->What.Form != LogicMemberForm::Event
        || FindMember(step, kHeardAnywhere.Name) != nullptr)
        return nullptr;
    const AuthoredEventDefinition* event = names.Event(ReadMemberString(step, kind->What.Name));
    return event != nullptr ? names.Query(event->AnsweredBy) : nullptr;
}
} // namespace

std::vector<DataValidationError> AdviseOnLogicGraph(const JsonValue& data, const AuthoringNames& names)
{
    std::vector<DataValidationError> advice;
    const JsonValue::Array& states = JsonElementsOf(FindMember(data, "states"));
    for (std::size_t state = 0; state < states.size(); ++state)
    {
        const JsonValue::Array& steps = JsonElementsOf(FindMember(states[state], kLogicFlowSteps));
        for (std::size_t i = 0; i < steps.size(); ++i)
            if (const AuthoredQueryDefinition* query = AnswersForWait(steps[i], names))
                advice.push_back({ LogicGraphElementPath({ .List = kLogicFlowSteps, .Index = i, .State = state }),
                                   std::format("Missed if it happens before the flow gets here. '{}' still answers "
                                               "then: a wait until that holds misses nothing.",
                                               query->DisplayName.empty() ? query->Name : query->DisplayName) });
    }
    return advice;
}
