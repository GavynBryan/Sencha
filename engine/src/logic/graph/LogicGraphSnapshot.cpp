#include <logic/graph/LogicGraphSnapshot.h>

#include "LogicGraphHolding.h"
#include "LogicGraphPaths.h"

#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <utility>

namespace
{
class SnapshotTaking
{
public:
    SnapshotTaking(const LogicGraphRun& run, std::int64_t now, const World& world, VerbDispatcher& verbs)
        : Run(run)
        , Table(run.Graph->Table)
        , Now(now)
        , Entities(world)
        , Verbs(verbs)
        , PartAt(run.Parts.size(), 0)
        , FlowAt(run.Flows.size(), kNoLogicFlow)
    {
    }

    LogicGraphSnapshot Take()
    {
        LogicGraphSnapshot out;
        out.Ended = Run.HasEnded();
        out.Holding = Run.Graph;
        if (out.Ended)
            return out;
        for (const LogicHeardEvent& heard : Run.Inbox)
            out.Events.emplace_back(heard).Tick = heard.Tick - Now;
        if (Run.Parts.front().Is != LogicPartRun::Status::Running)
            return out;
        const std::vector<std::uint16_t> flows = FlowsInOrder();
        for (std::size_t i = 0; i < flows.size(); ++i)
            FlowAt[flows[i]] = static_cast<std::uint16_t>(i);
        TakeParts(out);
        for (const std::uint16_t flow : flows)
            out.Flows.push_back(FlowOf(Run.Flows[flow]));
        for (const LogicHold& hold : Run.Holds)
            if (hold.Is != LogicHold::Status::Free)
                out.Holds.push_back(HoldOf(hold));
        TakeValues(out);
        for (std::size_t i = 0; i < Table.Choices.size(); ++i)
            out.Choices.push_back({ .Step = Table.Choices[i], .Place = Run.Choices.Places[i] });
        out.Drawn = Run.Choices.Drawn;
        return out;
    }

private:
    [[nodiscard]] std::vector<std::uint16_t> FlowsInOrder() const
    {
        std::vector<std::uint16_t> flows;
        for (std::size_t i = 0; i < Run.Flows.size(); ++i)
            if (Run.Flows[i].Is != LogicFlow::Status::Free && Run.Flows[i].At != kNoLogicStep)
                flows.push_back(static_cast<std::uint16_t>(i));
        std::ranges::sort(flows, {}, [&](std::uint16_t flow) { return Run.Flows[flow].Order; });
        return flows;
    }

    [[nodiscard]] LogicPath PathOf(std::uint16_t step, std::uint16_t instance) const
    {
        return { .Key = Table.Steps[step].Key, .At = LogicListPlaces(Table, Table.Steps[step].Frame, instance) };
    }

    [[nodiscard]] std::string KeyOf(std::uint16_t step) const
    {
        return step != kNoLogicStep ? Table.Steps[step].Key : std::string();
    }

    [[nodiscard]] std::uint16_t FlowNumber(std::uint16_t flow) const
    {
        return flow != kNoLogicFlow ? FlowAt[flow] : kNoLogicFlow;
    }

    void TakeParts(LogicGraphSnapshot& out)
    {
        for (std::size_t i = 0; i < Run.Parts.size(); ++i)
        {
            const LogicPartRun& part = Run.Parts[i];
            if (part.Is != LogicPartRun::Status::Running)
                continue;
            PartAt[i] = static_cast<std::uint16_t>(out.Parts.size());
            out.Parts.push_back({ .RunBy = FlowNumber(part.RunBy),
                                  .State = Run.StateOf(part).Key,
                                  .Entered = part.Entered - Now,
                                  .Instigator = part.Instigator });
        }
    }

    // The first step of the branch of its parent that `flow` is.
    [[nodiscard]] std::string BranchOf(const LogicFlow& flow) const
    {
        if (flow.Parent == kNoLogicFlow)
            return {};
        const CompiledLogicStep& join = Table.Steps[Run.Flows[flow.Parent].At];
        return KeyOf(join.Exits[LogicBodyOf<CompiledLogicJoin>(join).Branches[flow.Branch].Starts]);
    }

    [[nodiscard]] LogicGraphSnapshot::Flow FlowOf(const LogicFlow& flow) const
    {
        LogicGraphSnapshot::Flow out{
            .Step = PathOf(flow.At, flow.Instance),
            .Kind = std::string(Table.Steps[flow.At].Kind->What.Name),
            .Ready = flow.Is == LogicFlow::Status::Ready,
            .Began = KeyOf(flow.Began),
            .Part = PartAt[flow.Part],
            .Parent = FlowNumber(flow.Parent),
            .Branch = BranchOf(flow),
            .GoesTo = {},
            .ListAt = flow.ListAt,
            .List = flow.List,
            .Since = flow.Since - Now,
            .RemainingTicks = flow.Until - std::min(flow.Until, Run.Now),
            .Heard = {},
            .Instigator = flow.Instigator,
        };
        if (flow.Is == LogicFlow::Status::Leaving)
            out.GoesTo = Run.PartOf(Run.Parts[flow.Part]).States[flow.GoesTo].Key;
        if (flow.After != kNoLogicEvent)
            out.Heard = static_cast<std::uint64_t>(
                std::ranges::count_if(Run.Inbox, [&](const LogicHeardEvent& heard) { return heard.Serial <= flow.After; }));
        return out;
    }

    [[nodiscard]] LogicGraphSnapshot::Hold HoldOf(const LogicHold& hold) const
    {
        const CompiledVerbBinding& binding = LogicBodyOf<CompiledLogicHold>(Table.Steps[hold.Step]).Call.Binding;
        const VerbDefinition* verb = Verbs.Registry().Get(binding.Verb);
        LogicGraphSnapshot::Hold out{ .Step = PathOf(hold.Step, hold.Instance),
                                      .Verb = verb != nullptr ? verb->Name : std::string(),
                                      .Is = HoldStatusNow(Run, hold, Entities, Verbs),
                                      .Part = PartAt[hold.Part],
                                      .Flow = FlowNumber(hold.Flow),
                                      .Given = {},
                                      .Instigator = hold.Instigator,
                                      .Lease = hold.Number };
        for (std::size_t i = 0; i < hold.Given.size(); ++i)
            out.Given.push_back({ .Argument = binding.Inputs[i].Name, .Is = hold.Given[i].Constant });
        return out;
    }

    void TakeValues(LogicGraphSnapshot& out) const
    {
        for (std::size_t input = 0; input < Table.Inputs.size(); ++input)
        {
            if (Table.InputNames[input].Key.empty())
                continue;
            const LogicInputPlace& place = Table.Inputs[input];
            for (std::uint16_t i = 0; i < Table.Frames[place.Frame].Instances; ++i)
                if (const AuthoredValue& value = Run.Values[place.First + i]; !value.IsNone())
                    out.Values.push_back({ .Input = { .Key = Table.InputNames[input].Key,
                                                      .At = LogicListPlaces(Table, place.Frame, i) },
                                           .Is = value });
        }
    }

    const LogicGraphRun& Run;
    const CompiledLogicSteps& Table;
    std::int64_t Now;
    const World& Entities;
    VerbDispatcher& Verbs;
    // Where each part and flow of the run is in the snapshot.
    std::vector<std::uint16_t> PartAt;
    std::vector<std::uint16_t> FlowAt;
};
} // namespace

LogicGraphSnapshot SnapshotOf(const LogicGraphRun& run, std::int64_t now, const World& world, VerbDispatcher& verbs)
{
    return run.Graph != nullptr ? SnapshotTaking(run, now, world, verbs).Take() : LogicGraphSnapshot{};
}
