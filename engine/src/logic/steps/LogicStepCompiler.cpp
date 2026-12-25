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

std::size_t MostInList(const LogicStepBlock& block, const LogicStepDesc& forEach)
{
    const auto list = std::ranges::find_if(block.Names, [&](const AuthoredName& name) {
        return name.Kind == AuthoredNameKind::Slot && name.Name == forEach.Shape.List;
    });
    return list != block.Names.end() ? std::max<std::size_t>(list->Field.MaxElements.value_or(1), 1) : 1;
}

// The entity a list is at is one for each branch working through it; any other answer is its step's.
std::uint16_t FrameOfResult(const LogicStepBlock& block, const LogicStepDesc& step,
                            std::span<const std::uint16_t> frames, std::size_t index)
{
    const std::vector<std::size_t> inside = step.Shape.Join == LogicJoin::Each
        ? LogicStepsAfter(block.Steps, step, LogicWires::Inside)
        : std::vector<std::size_t>{};
    return inside.empty() ? frames[index] : frames[inside.front()];
}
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
    for (std::uint16_t i = 0; i < inputs; ++i)
        (void)AddInput(0);
}

std::uint16_t LogicStepCompiler::AddInput(std::uint16_t frame, LogicInputName name)
{
    Table.InputNames.push_back(std::move(name));
    Table.Inputs.push_back({ .Frame = frame, .First = Table.Values });
    Table.Values += Table.Frames[frame].Instances;
    return static_cast<std::uint16_t>(Table.Inputs.size() - 1);
}

std::uint16_t LogicStepCompiler::AddFrame(std::uint16_t outer, std::size_t copies)
{
    // Each instance runs a flow of its own, and a graph with this many flows is refused once it is measured.
    constexpr std::size_t kMostInstances = 255;
    const std::size_t instances = std::min(Table.Frames[outer].Instances * copies, kMostInstances);
    Table.Frames.push_back({ .Outer = outer, .Copies = static_cast<std::uint16_t>(copies),
                             .Instances = static_cast<std::uint16_t>(instances) });
    return static_cast<std::uint16_t>(Table.Frames.size() - 1);
}

std::vector<std::uint16_t> LogicStepCompiler::FramesOf(const LogicStepBlock& block)
{
    std::vector<std::uint16_t> frames(block.Steps.size(), block.Frame);
    std::vector<bool> placed(block.Steps.size());
    std::vector<std::pair<std::size_t, std::uint16_t>> open;
    for (std::size_t i = 0; i < block.Steps.size(); ++i)
        if (block.Steps[i].Kind != nullptr && block.Steps[i].Kind->Part == LogicStepPart::Start)
            open.emplace_back(i, block.Frame);
    while (!open.empty())
    {
        const auto [at, frame] = open.back();
        open.pop_back();
        if (placed[at])
            continue;
        placed[at] = true;
        frames[at] = frame;
        const LogicStepDesc& step = block.Steps[at];
        for (const std::size_t next : LogicStepsAfter(block.Steps, step, LogicWires::Onward))
            open.emplace_back(next, frame);
        const std::vector<std::size_t> heads = LogicStepsAfter(block.Steps, step, LogicWires::Inside);
        const std::uint16_t inner =
            step.Shape.Join == LogicJoin::Each && step.Shape.Together ? AddFrame(frame, MostInList(block, step)) : frame;
        for (const std::size_t head : heads)
            open.emplace_back(head, inner);
    }
    return frames;
}

bool LogicStepCompiler::CheckRoom() const
{
    return CheckLogicLimits(
        std::array{ LogicLimit{ "steps, all told", Table.Steps.size(), kMostLogicSteps },
                    LogicLimit{ "values, all told", Table.Values, kMostLogicValues },
                    LogicLimit{ "conditions, all told", Table.Conditions.size(),
                                kMostLogicConditions } },
        Diagnostics);
}

std::uint16_t LogicStepCompiler::Append(const LogicStepBlock& block)
{
    const std::uint16_t first = static_cast<std::uint16_t>(Table.Steps.size());
    BlockResults results(block);
    const std::vector<std::uint16_t> frames = FramesOf(block);
    std::vector<bool> usable(block.Steps.size(), true);
    for (std::size_t i = 0; i < block.Steps.size(); ++i)
    {
        const LogicStepDesc& desc = block.Steps[i];
        CompiledLogicStep& step = Table.Steps.emplace_back();
        step.Key = block.Path + desc.Key;
        step.About = desc.About;
        step.Kind = desc.Kind;
        step.Frame = frames[i];
        step.StopsOnFailure = desc.StopsOnFailure;
        if (desc.Kind == nullptr || desc.Kind->Result == nullptr)
            continue;
        if (std::optional<DataFieldSchema> field = desc.Kind->Result(desc, Env))
        {
            step.Result = AddInput(FrameOfResult(block, desc, frames, i), { .Key = step.Key, .Field = *field });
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

std::uint16_t LogicStepCompilation::AddHold(const CompiledLogicStep& step, std::uint16_t until)
{
    CompiledLogicSteps& table = Compiler.Table;
    if (until != kNoLogicStep)
        table.Steps[until].EndsHolds = true;
    const std::uint16_t first = table.Holds;
    table.Holds = static_cast<std::uint16_t>(first + table.Frames[step.Frame].Instances);
    return first;
}

std::uint16_t LogicStepCompilation::AddChoice(const CompiledLogicStep& step)
{
    std::vector<std::string>& choices = Compiler.Table.Choices;
    choices.push_back(step.Key);
    return static_cast<std::uint16_t>(choices.size() - 1);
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
