#include <logic/steps/LogicStepResults.h>

#include <core/containers/GraphWalk.h>
#include <logic/steps/LogicStepKind.h>
#include <logic/steps/LogicStepWires.h>

#include <algorithm>
#include <optional>
#include <utility>

LogicStepResults::LogicStepResults(const LogicStepBlock& block)
    : Steps(block.Steps)
    , Names(block.Names.begin(), block.Names.end())
    , GivenCount(Names.size())
{
    for (const LogicStepDesc& step : Steps)
    {
        std::vector<std::size_t>& next = Next.emplace_back(LogicStepsAfter(Steps, step, LogicWires::Onward));
        const std::vector<std::size_t> inside = LogicStepsAfter(Steps, step, LogicWires::Inside);
        next.insert(next.end(), inside.begin(), inside.end());
    }
}

bool LogicStepResults::Add(std::size_t step, DataFieldSchema field, std::uint16_t input)
{
    const LogicStepDesc& desc = Steps[step];
    const bool free = desc.As.empty() || std::ranges::none_of(Names, [&](const AuthoredName& name) {
                          return name.Kind == AuthoredNameKind::Result && name.Name == desc.As;
                      });
    Names.push_back({ .Kind = AuthoredNameKind::Result, .Name = free ? desc.As : std::string(),
                      .Field = std::move(field), .Input = input });
    // The entity a list is at is there only while it is worked through.
    std::vector<bool> after = ReachableFrom(
        desc.Shape.Join == LogicJoin::Each ? LogicStepsAfter(Steps, desc, LogicWires::Inside) : Next[step], Next);
    // Whoever hears an event may ask about it at once.
    after[step] = after[step] || desc.Kind->Part == LogicStepPart::Start || desc.Kind->Part == LogicStepPart::Wait;
    After.push_back(std::move(after));
    return free;
}

std::vector<bool> LogicStepResults::ReadableAt(std::size_t step) const
{
    std::vector<bool> readable(Names.size(), true);
    for (std::size_t i = GivenCount; i < Names.size(); ++i)
        readable[i] = After[i - GivenCount][step] && !Names[i].Name.empty();
    return readable;
}

std::vector<AuthoredName> NamesReadableAtStep(const LogicStepBlock& block, const LogicStepEnvironment& environment,
                                              std::size_t step)
{
    LogicStepResults results(block);
    for (std::size_t i = 0; i < block.Steps.size(); ++i)
        if (const LogicStepKind* kind = block.Steps[i].Kind; kind != nullptr && kind->Result != nullptr)
            if (std::optional<DataFieldSchema> field = kind->Result(block.Steps[i], environment))
                (void)results.Add(i, std::move(*field), kNoAuthoredInput);
    std::vector<AuthoredName> names;
    const std::vector<bool> readable = results.ReadableAt(step);
    for (std::size_t i = 0; i < readable.size(); ++i)
        if (readable[i])
            names.push_back(results.All()[i]);
    return names;
}
