#include <logic/steps/LogicStepCompiler.h>

#include <authored/WorldVocabulary.h>
#include <core/containers/GraphWalk.h>
#include <logic/steps/LogicLimits.h>
#include <logic/steps/LogicStepKind.h>
#include <logic/steps/LogicStepWires.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace
{
std::string PlaceOf(const std::string& path, const LogicStepDesc& step)
{
    return step.About.empty() ? path + step.Key : std::format("{}{} '{}'", path, step.Key, step.About);
}

// What the steps of one block answer, and which steps come after each answer.
class BlockResults
{
public:
    explicit BlockResults(const LogicStepBlock& block)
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

    // Keeps what `step` answers in `input`. False when an earlier step uses the name.
    bool Add(std::size_t step, DataFieldSchema field, std::uint16_t input)
    {
        const LogicStepDesc& desc = Steps[step];
        const bool free = desc.As.empty()
            || std::ranges::none_of(Names, [&](const AuthoredName& name) {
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

    [[nodiscard]] std::vector<bool> ReadableAt(std::size_t step) const
    {
        std::vector<bool> readable(Names.size(), true);
        for (std::size_t i = GivenCount; i < Names.size(); ++i)
            readable[i] = After[i - GivenCount][step] && !Names[i].Name.empty();
        return readable;
    }

    [[nodiscard]] std::span<const AuthoredName> All() const { return Names; }

private:
    std::span<const LogicStepDesc> Steps;
    std::vector<AuthoredName> Names;
    std::size_t GivenCount;
    std::vector<std::vector<std::size_t>> Next;
    std::vector<std::vector<bool>> After;
};
} // namespace

LogicStepEnvironment LogicStepEnvironmentOf(const World& world, const AssetRegistry* assets,
                                            const DataAssetCache* dataAssets)
{
    LogicStepEnvironment environment;
    environment.Values.Bindings = MakeVerbBindingEnvironment(world);
    environment.Values.Bindings.Assets = assets;
    environment.Values.Bindings.DataAssets = dataAssets;
    environment.Values.Queries = FindAuthoredQueryRegistry(world);
    environment.Values.Components = &world;
    environment.Events = FindAuthoredEventRegistry(world);
    return environment;
}

LogicStepCompiler::LogicStepCompiler(const LogicStepEnvironment& environment, std::uint16_t inputs,
                                     std::vector<std::string>& diagnostics)
    : Env(environment)
    , Diagnostics(diagnostics)
{
    Table.Inputs = inputs;
}

bool LogicStepCompiler::CheckRoom() const
{
    return CheckLogicLimits(
        std::array{ LogicLimit{ "steps, all told", Table.Steps.size(), kMostTableSteps },
                    LogicLimit{ "values, all told", Table.Inputs, kMostLogicValues },
                    LogicLimit{ "conditions, all told", Table.Conditions.size(),
                                kMostLogicConditions } },
        Diagnostics);
}

std::uint16_t LogicStepCompiler::Append(const LogicStepBlock& block)
{
    const std::uint16_t first = static_cast<std::uint16_t>(Table.Steps.size());
    BlockResults results(block);
    std::vector<bool> usable(block.Steps.size(), true);
    for (std::size_t i = 0; i < block.Steps.size(); ++i)
    {
        const LogicStepDesc& desc = block.Steps[i];
        CompiledLogicStep& step = Table.Steps.emplace_back();
        step.Key = block.Path + desc.Key;
        step.About = desc.About;
        step.Kind = desc.Kind;
        step.StopsOnFailure = desc.StopsOnFailure;
        if (desc.Kind == nullptr || desc.Kind->Result == nullptr)
            continue;
        if (std::optional<DataFieldSchema> field = desc.Kind->Result(desc, Env))
        {
            step.Result = AddInput();
            usable[i] = results.Add(i, std::move(*field), step.Result);
            if (!usable[i])
                Diagnostics.push_back(std::format("{}: result '{}' is already named by another step",
                                                  PlaceOf(block.Path, desc), desc.As));
        }
    }

    AuthoredValueCompiler values = ValuesOver(results.All());
    LogicStepCompilation compilation(*this, block, first, values);
    for (std::size_t i = 0; i < block.Steps.size(); ++i)
    {
        const LogicStepDesc& desc = block.Steps[i];
        CompiledLogicStep& step = Table.Steps[first + i];
        const std::string where = PlaceOf(block.Path, desc);
        bool ok = usable[i];
        for (std::size_t exit = 0; exit < desc.Exits.size(); ++exit)
        {
            const std::string_view to = desc.LeadsTo(exit);
            const std::optional<std::uint16_t> next = to.empty() ? kNoLogicStep : compilation.StepNamed(to, where);
            step.Exits.push_back(next.value_or(kNoLogicStep));
            ok = ok && next.has_value();
        }
        values.SetReadable(results.ReadableAt(i));
        if (desc.Kind != nullptr && !desc.Kind->Compile(desc, where, compilation, step))
            ok = false;
        if (!ok)
            step.Body.reset();
    }
    return first;
}

std::optional<std::uint16_t> LogicStepCompilation::StepNamed(std::string_view key, std::string_view where)
{
    if (const std::optional<std::size_t> found = FindLogicStep(Block.Steps, key))
        return static_cast<std::uint16_t>(First + *found);
    Values.Report(where, std::format("no step '{}' here", key));
    return std::nullopt;
}

bool LogicStepCompilation::IsHold(std::uint16_t step) const
{
    const LogicStepKind* kind = Block.Steps[step - First].Kind;
    return kind != nullptr && kind->Part == LogicStepPart::Hold;
}

std::uint16_t LogicStepCompilation::AddGraph(LogicGraphUse use, const CompiledLogicStep& step)
{
    use.RunBy = static_cast<std::uint16_t>(&step - Compiler.Table.Steps.data());
    use.Within = Block.Graph;
    Compiler.Uses.push_back(std::move(use));
    return static_cast<std::uint16_t>(Compiler.Uses.size());
}

std::optional<std::uint16_t> LogicStepCompilation::StateNamed(std::string_view key, std::string_view where)
{
    const auto found = std::ranges::find(Block.States, key);
    if (found != Block.States.end())
        return static_cast<std::uint16_t>(found - Block.States.begin());
    Values.Report(where, std::format("no state '{}'", key));
    return std::nullopt;
}
