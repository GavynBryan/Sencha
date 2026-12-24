#include <logic/graph/LogicGraphSnapshot.h>

#include "GraphStep.h"
#include "LogicGraphPaths.h"
#include "LogicGraphTick.h"

#include <authored/VerbRegistry.h>
#include <authored/VerbDispatcher.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
constexpr std::uint16_t kNoPart = 0xFFFF;

// Puts what a snapshot says into a run that was reset, by the names of things.
class LogicGraphReturn
{
public:
    LogicGraphReturn(LogicGraphRun& run, const LogicGraphSnapshot& from, const LogicGraphHost& host,
                     LogicGraphScratch& scratch, std::vector<std::string>& restarts)
        : Run(run)
        , Table(run.Graph->Table)
        , From(from)
        , Host(host)
        , Tick(run, host, scratch)
        , Holding(run, host, scratch)
        , Restarts(restarts)
        , PartAt(from.Parts.size(), kNoPart)
        , FlowAt(from.Flows.size(), kNoLogicFlow)
        , OrderBefore(std::exchange(run.NextOrder, run.NextOrder + from.Flows.size()))
    {
    }

    void Do()
    {
        ReturnEvents();
        if (!From.IsStarted())
            return;
        ReturnChoices();
        ReturnValues();
        ReturnPart(0, 0, kNoLogicFlow);
        StartNewVariables();
        ReturnHolds();
        for (const Restart& restart : ToRestart)
            StartAgain(restart);
        Holding.Look();
    }

private:
    struct Restart
    {
        std::uint16_t Part = 0;
        // None for one that starts from its beginning.
        std::uint16_t State = kNoLogicState;
    };

    [[nodiscard]] std::int64_t LastTick() const { return Host.Now() - 1; }

    void ReturnEvents()
    {
        Run.Inbox = From.Events;
        Run.NextSerial = Run.Inbox.size();
        for (std::size_t i = 0; i < Run.Inbox.size(); ++i)
        {
            Run.Inbox[i].Serial = i + 1;
            Run.Inbox[i].Tick += LastTick();
        }
    }

    void ReturnChoices()
    {
        Run.Choices.Drawn = From.Drawn;
        for (const LogicGraphSnapshot::Choice& choice : From.Choices)
            if (const auto found = std::ranges::find(Table.Choices, choice.Step); found != Table.Choices.end())
                Run.Choices.Places[static_cast<std::size_t>(found - Table.Choices.begin())] = choice.Place;
    }

    void ReturnValues()
    {
        Given.assign(Run.Values.size(), false);
        for (const LogicGraphSnapshot::Value& value : From.Values)
        {
            const auto name = std::ranges::find(Table.InputNames, value.Input.Key, &LogicInputName::Key);
            if (name == Table.InputNames.end() || !Takes(name->Field, value.Is))
                continue;
            const LogicInputPlace& place = Table.Inputs[static_cast<std::size_t>(name - Table.InputNames.begin())];
            const std::optional<std::uint16_t> instance = LogicInstanceAt(Table, place.Frame, value.Input.At);
            if (!instance)
                continue;
            Run.Values[place.First + *instance] = value.Is;
            Given[place.First + *instance] = true;
        }
    }

    [[nodiscard]] bool Takes(const DataFieldSchema& field, const AuthoredValue& value) const
    {
        return AuthoredValueSatisfiesField(WithEntitiesHere(value, Host.Entities), field);
    }

    // Part `part` of the run as part `saved` of the snapshot was, with the graphs its flows run.
    void ReturnPart(std::uint16_t saved, std::uint16_t part, std::uint16_t runBy)
    {
        const LogicGraphSnapshot::Part& was = From.Parts[saved];
        LogicPartRun& run = Run.Parts[part];
        PartAt[saved] = part;
        run.Is = LogicPartRun::Status::Running;
        run.RunBy = runBy;
        run.Instigator = was.Instigator;
        run.Entered = LastTick() + was.Entered;
        const std::vector<CompiledLogicState>& states = Run.PartOf(run).States;
        const auto state = std::ranges::find(states, was.State, &CompiledLogicState::Key);
        if (state == states.end())
        {
            Restarts.push_back(std::format("it starts from its beginning: state '{}' is gone", was.State));
            ToRestart.push_back({ .Part = part });
            return;
        }
        run.State = static_cast<std::uint16_t>(state - states.begin());
        if (const std::optional<std::string> gone = ReturnFlowsOf(saved))
        {
            Restarts.push_back(std::format("state '{}' starts again: {}", was.State, *gone));
            ToRestart.push_back({ .Part = part, .State = run.State });
            return;
        }
        ReturnGraphsRunIn(saved);
    }

    void ReturnGraphsRunIn(std::uint16_t saved)
    {
        for (std::size_t i = 0; i < From.Flows.size(); ++i)
        {
            const std::uint16_t flow = FlowAt[i];
            if (From.Flows[i].Part != saved || flow == kNoLogicFlow || Run.Flows[flow].Is != LogicFlow::Status::Joining
                || Run.StepOf(Run.Flows[flow].At).Kind->Part != LogicStepPart::RunGraph)
                continue;
            const std::uint16_t part = PartRunBy(Run.Flows[flow]);
            const auto inside =
                std::ranges::find(From.Parts, static_cast<std::uint16_t>(i), &LogicGraphSnapshot::Part::RunBy);
            if (inside != From.Parts.end())
                ReturnPart(static_cast<std::uint16_t>(inside - From.Parts.begin()), part, flow);
        }
    }

    [[nodiscard]] std::uint16_t PartRunBy(const LogicFlow& flow) const
    {
        const CompiledGraphStep& step = LogicBodyOf<CompiledGraphStep>(Run.StepOf(flow.At));
        return static_cast<std::uint16_t>(Run.Graph->Parts[step.Part].FirstRun + flow.Instance);
    }

    // Every flow of a part, or none of them and why.
    std::optional<std::string> ReturnFlowsOf(std::uint16_t saved)
    {
        std::vector<std::pair<std::size_t, LogicFlow>> flows;
        for (std::size_t i = 0; i < From.Flows.size(); ++i)
        {
            if (From.Flows[i].Part != saved)
                continue;
            std::optional<LogicFlow> flow = FlowFrom(i, PartAt[saved]);
            if (!flow)
                return std::format("step '{}' is gone", From.Flows[i].Step.Key);
            flows.emplace_back(i, std::move(*flow));
        }
        if (static_cast<std::size_t>(std::ranges::count(Run.Flows, LogicFlow::Status::Free, &LogicFlow::Is)) < flows.size())
            return "it now has room for fewer flows";
        for (auto& [i, flow] : flows)
        {
            const auto free = std::ranges::find(Run.Flows, LogicFlow::Status::Free, &LogicFlow::Is);
            FlowAt[i] = static_cast<std::uint16_t>(free - Run.Flows.begin());
            // One it was started by began before it did.
            if (From.Flows[i].Parent != kNoLogicFlow)
            {
                flow.Parent = FlowAt[From.Flows[i].Parent];
                ++Run.Flows[flow.Parent].Children;
            }
            *free = std::move(flow);
        }
        return std::nullopt;
    }

    [[nodiscard]] bool IsIn(const CompiledLogicState& state, std::uint16_t step, std::uint16_t end) const
    {
        return step != kNoLogicStep && step >= state.FirstStep && step < end;
    }

    [[nodiscard]] std::optional<LogicFlow> FlowFrom(std::size_t index, std::uint16_t part) const
    {
        const LogicGraphSnapshot::Flow& was = From.Flows[index];
        const CompiledLogicState& state = Run.StateOf(Run.Parts[part]);
        const std::uint16_t step = FindLogicStepAt(Table, was.Step.Key);
        if (!IsIn(state, step, state.FirstHold) || Run.StepOf(step).Kind->Member != was.Kind)
            return std::nullopt;
        const std::optional<std::uint16_t> instance = LogicInstanceAt(Table, Run.StepOf(step).Frame, was.Step.At);
        const std::optional<LogicFlow::Status> status = StatusOf(index, step);
        const std::optional<std::uint16_t> branch = BranchFrom(was);
        if (!instance || !status || !branch)
            return std::nullopt;
        LogicFlow flow{
            .Is = *status,
            .At = step,
            .Began = was.Began.empty() ? kNoLogicStep : FindLogicStepAt(Table, was.Began),
            .Part = part,
            .Instance = *instance,
            .Branch = *branch,
            .ListAt = was.ListAt,
            .List = was.List,
            .Order = OrderBefore + index + 1,
            .Since = LastTick() + was.Since,
            .Until = Run.Now + was.RemainingTicks,
            .After = was.Heard.value_or(kNoLogicEvent),
            .Instigator = was.Instigator,
        };
        if (*status != LogicFlow::Status::Leaving)
            return flow;
        const std::vector<CompiledLogicState>& states = Run.PartOf(Run.Parts[part]).States;
        const auto to = std::ranges::find(states, was.GoesTo, &CompiledLogicState::Key);
        flow.GoesTo = static_cast<std::uint16_t>(to - states.begin());
        return to != states.end() ? std::optional(std::move(flow)) : std::nullopt;
    }

    [[nodiscard]] std::optional<LogicFlow::Status> StatusOf(std::size_t index, std::uint16_t step) const
    {
        if (!From.Flows[index].GoesTo.empty())
            return LogicFlow::Status::Leaving;
        const LogicStepPart part = Run.StepOf(step).Kind->Part;
        if (part == LogicStepPart::Wait)
            return LogicFlow::Status::Waiting;
        const bool started = std::ranges::contains(From.Flows, static_cast<std::uint16_t>(index),
                                                   &LogicGraphSnapshot::Flow::Parent);
        const bool runs = std::ranges::contains(From.Parts, static_cast<std::uint16_t>(index),
                                                &LogicGraphSnapshot::Part::RunBy);
        if ((part == LogicStepPart::RunGraph && runs) || (part == LogicStepPart::Join && started))
            return LogicFlow::Status::Joining;
        return std::nullopt;
    }

    // Which branch of the step that started it a flow is, as that step has them now.
    [[nodiscard]] std::optional<std::uint16_t> BranchFrom(const LogicGraphSnapshot::Flow& was) const
    {
        if (was.Parent == kNoLogicFlow)
            return 0;
        const std::uint16_t join = FindLogicStepAt(Table, From.Flows[was.Parent].Step.Key);
        if (join == kNoLogicStep || Run.StepOf(join).Kind->Part != LogicStepPart::Join)
            return std::nullopt;
        const std::vector<CompiledLogicBranch>& branches = LogicBodyOf<CompiledLogicJoin>(Run.StepOf(join)).Branches;
        const auto branch = std::ranges::find_if(branches, [&](const CompiledLogicBranch& started) {
            return started.Head != kNoLogicStep && Run.StepOf(started.Head).Key == was.Branch;
        });
        return branch != branches.end() ? std::optional(static_cast<std::uint16_t>(branch - branches.begin()))
                                        : std::nullopt;
    }

    // A variable the graph did not have then, or had as something else, starts as it would have.
    void StartNewVariables()
    {
        for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
        {
            const LogicPartRun& run = Run.Parts[part];
            if (run.Is != LogicPartRun::Status::Running)
                continue;
            for (const CompiledLogicVariable& variable : Run.PartOf(run).Variables)
                if (!Given[Table.PlaceOf(variable.Input, Run.PartOf(run).Frame, run.Instance)])
                    Tick.SetVariable(part, variable);
        }
    }

    void ReturnHolds()
    {
        std::vector<std::uint16_t> kept;
        for (const LogicGraphSnapshot::Hold& was : From.Holds)
            ReturnHold(was, kept);
        Holding.LetGoOfOthers(kept);
        // Every other hold has a number no lease that was kept goes by.
        std::uint16_t next = 0;
        for (LogicHold& hold : Run.Holds)
        {
            if (hold.Is != LogicHold::Status::Free && std::ranges::contains(kept, hold.Number))
                continue;
            while (std::ranges::contains(kept, next))
                ++next;
            hold.Number = next++;
        }
        for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
            HoldWhatIsNew(part);
    }

    // The hold `was` is of now, with whose it is; none when it is not what it was, or nobody's.
    [[nodiscard]] LogicHold* FindHold(const LogicGraphSnapshot::Hold& was)
    {
        const std::uint16_t part = PartAt[was.Part];
        const std::uint16_t flow = was.Flow != kNoLogicFlow ? FlowAt[was.Flow] : kNoLogicFlow;
        const std::uint16_t step = FindLogicStepAt(Table, was.Step.Key);
        if (part == kNoPart || Run.Parts[part].State == kNoLogicState || (was.Flow == kNoLogicFlow) != (flow == kNoLogicFlow))
            return nullptr;
        const CompiledLogicState& state = Run.StateOf(Run.Parts[part]);
        if (!IsIn(state, step, state.EndStep) || Run.StepOf(step).Kind->Part != LogicStepPart::Hold)
            return nullptr;
        const CompiledLogicHold& body = LogicBodyOf<CompiledLogicHold>(Run.StepOf(step));
        const std::optional<std::uint16_t> instance = LogicInstanceAt(Table, Run.StepOf(step).Frame, was.Step.At);
        const VerbDefinition* verb = Host.Verbs.Registry().Get(body.Call.Binding.Verb);
        if (!instance || verb == nullptr || verb->Name != was.Verb)
            return nullptr;
        LogicHold& hold = Run.Holds[body.First + *instance];
        hold.Step = step;
        hold.Instance = *instance;
        hold.Part = part;
        hold.Flow = flow;
        return &hold;
    }

    void ReturnHold(const LogicGraphSnapshot::Hold& was, std::vector<std::uint16_t>& kept)
    {
        LogicHold* hold = FindHold(was);
        if (hold == nullptr)
            return;
        hold->Instigator = was.Instigator;
        hold->Number = was.Lease;
        hold->Given.clear();
        for (const AuthoredValue& given : was.Given)
            hold->Given.emplace_back().Constant = given;
        hold->Is = LogicHold::Status::Waiting;
        if (!AsksForWhatItDid(was, LogicBodyOf<CompiledLogicHold>(Run.StepOf(hold->Step)), hold->Given))
            return;
        // After a load only what is over stays as it was; the rest is taken again.
        const bool leased = From.Holding != nullptr;
        if (leased || was.Is == LogicHold::Status::Completed || was.Is == LogicHold::Status::Failed)
            hold->Is = was.Is;
        if (leased)
            kept.push_back(was.Lease);
    }

    // What a save says it was given is all there is to go by.
    [[nodiscard]] bool AsksForWhatItDid(const LogicGraphSnapshot::Hold& was, const CompiledLogicHold& asks,
                                        const std::vector<CompiledAuthoredValue>& given) const
    {
        if (From.Holding == nullptr)
            return true;
        const std::uint16_t step = FindLogicStepAt(From.Holding->Table, was.Step.Key);
        return AsksForTheSameLease(
            { .Binding = LogicBodyOf<CompiledLogicHold>(From.Holding->Table.Steps[step]).Call.Binding, .Given = given },
            { .Binding = asks.Call.Binding, .Given = given });
    }

    // What the state it goes on in holds now and did not then.
    void HoldWhatIsNew(std::uint16_t part)
    {
        const LogicPartRun& run = Run.Parts[part];
        if (run.Is != LogicPartRun::Status::Running || run.State == kNoLogicState
            || std::ranges::contains(ToRestart, part, &Restart::Part))
            return;
        const CompiledLogicState& state = Run.StateOf(run);
        for (std::uint16_t step = state.FirstHold; step < state.EndStep; ++step)
        {
            if (Run.StepOf(step).Body == nullptr)
                continue;
            LogicHold& hold = Run.Holds[LogicBodyOf<CompiledLogicHold>(Run.StepOf(step)).First + run.Instance];
            if (hold.Is != LogicHold::Status::Free)
                continue;
            hold.Is = LogicHold::Status::Waiting;
            hold.Step = step;
            hold.Instance = run.Instance;
            hold.Part = part;
            hold.Instigator = run.Instigator;
        }
    }

    void StartAgain(const Restart& restart)
    {
        const LogicPartRun run = Run.Parts[restart.Part];
        if (restart.State == kNoLogicState)
            Tick.StartPart(restart.Part, run.RunBy, run.Instigator);
        else
            Tick.EnterState(restart.Part, restart.State, run.Instigator);
    }

    LogicGraphRun& Run;
    const CompiledLogicSteps& Table;
    const LogicGraphSnapshot& From;
    const LogicGraphHost& Host;
    LogicGraphTick Tick;
    LogicGraphHolding Holding;
    std::vector<std::string>& Restarts;
    // Where each part and flow of the snapshot is in the run.
    std::vector<std::uint16_t> PartAt;
    std::vector<std::uint16_t> FlowAt;
    std::uint64_t OrderBefore = 0;
    std::vector<bool> Given;
    std::vector<Restart> ToRestart;
};
} // namespace

void GoOnFromSnapshot(LogicGraphRun& run, const LogicGraphSnapshot& snapshot, const LogicGraphHost& host,
                      LogicGraphScratch& scratch, std::vector<std::string>& restarts)
{
    if (snapshot.IsEmpty())
        return;
    if (snapshot.Ended)
    {
        run.Parts.front().Is = LogicPartRun::Status::Ended;
        run.Inbox.clear();
        return;
    }
    if (snapshot.IsStarted())
    {
        FillLogicGraphSlots(run, host, scratch.Records);
        scratch.Records.push_back(
            { .Tick = host.Tick, .Self = run.Self, .Graph = run.Graph, .Did = LogicGraphDid::CameBack });
    }
    LogicGraphReturn(run, snapshot, host, scratch, restarts).Do();
}
