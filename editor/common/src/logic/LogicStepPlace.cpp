#include "logic/LogicStepPlace.h"

#include <authored/AuthoredSchema.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepResults.h>
#include <logic/steps/LogicStepWires.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace
{
AuthoringNames WithAnswers(const AuthoringNames& names, std::span<const AuthoredName> answers)
{
    AuthoringNames with = names;
    std::ranges::move(ReadableNames(answers), std::back_inserter(with.Sources));
    return with;
}
} // namespace

LogicGraphInterface LogicGraphInterfaceOf(const LogicGraphDesc& graph)
{
    LogicGraphInterface seen{ .Slots = AuthoredRecordRoot(), .Parameters = graph.Parameters };
    for (const LogicSlot& slot : graph.Slots)
        seen.Slots.Children.push_back(LogicSlotField(slot));
    return seen;
}

AuthoringNames NamesWithAnswersAt(const AuthoringNames& names, std::span<const LogicStepDesc> steps,
                                  std::string_view key)
{
    const std::optional<std::size_t> step = FindLogicStep(steps, key);
    if (!step)
        return names;
    LogicStepEnvironment environment;
    environment.Values.Bindings.Verbs = names.Verbs;
    environment.Values.Queries = names.Queries;
    environment.Events = names.Events;
    return WithAnswers(names, NamesReadableAtStep({ .Steps = steps, .Names = {}, .States = {}, .Path = {} },
                                                  environment, *step));
}

AuthoringNames NamesWithAnswer(const AuthoringNames& names, std::string name, DataFieldSchema field)
{
    const AuthoredName answer{ .Kind = AuthoredNameKind::Result, .Name = std::move(name), .Field = std::move(field) };
    return WithAnswers(names, std::span(&answer, 1));
}
