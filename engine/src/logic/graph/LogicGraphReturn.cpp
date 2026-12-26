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
        , Records(scratch.Records)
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
        FillInWhatIsNew();
        ReturnHolds();
        for (std::uint16_t part = 0; part < Run.Parts.size(); ++part)
            if (GoesOn(part))
                Tick.RecordStanding(part);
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
            if (value.Input.Key.empty() || name == Table.InputNames.end() || !Takes(name->Field, value.Is))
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
        KeepLogicGraphRecord(Run, Host, { .Did = LogicGraphDid::CameBack, .Part = part, .Instance = run.Instance },
                             Records);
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
                return std::format("step '{}' is gone or changed", From.Flows[i].Step.Key);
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
        if (!IsIn(state, step, state.FirstHold) || Run.StepOf(step).Kind->What.Name != was.Kind)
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
        const bool started = std::ranges::count(From.Flows, index, &LogicGraphSnapshot::Flow::Parent) > 0;
        const bool runs = std::ranges::count(From.Parts, index, &LogicGraphSnapshot::Part::RunBy) > 0;
        if (From.Flows[index].Ready)
            return started || runs ? std::nullopt : std::optional(LogicFlow::Status::Ready);
        const LogicStepPart part = Run.StepOf(step).Kind->Part;
        if (part == LogicStepPart::Wait)
            return LogicFlow::Status::Waiting;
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
        const CompiledLogicStep& step = Run.StepOf(join);
        const std::vector<CompiledLogicBranch>& branches = LogicBodyOf<CompiledLogicJoin>(step).Branches;
        const auto branch = std::ranges::find_if(branches, [&](const CompiledLogicBranch& started) {
            const std::uint16_t head = step.Exits[started.Starts];
            return head != kNoLogicStep && Run.StepOf(head).Key == was.Branch;
        });
        return branch != branches.end() ? std::optional(static_cast<std::uint16_t>(branch - branches.begin()))
                                        : std::nullopt;
    }

    // A slot or a variable the graph did not have then, or had as something else, is given what it would have been.
    // Outer parts come first: what they have fills the slots of those inside.
    void FillInWhatIsNew()
    {
        for (const std::uint16_t part : PartAt)
        {
            if (part == kNoPart)
                continue;
            const LogicPartRun& run = Run.Parts[part];
            const CompiledLogicGraphPart& graph = Run.PartOf(run);
            const auto isNew = [&](std::uint16_t input) {
                return !Given[Table.PlaceOf(input, graph.Frame, run.Instance)];
            };
            if (run.RunBy != kNoLogicFlow)
                for (const CompiledLogicSlot& slot : graph.Slots)
                    if (isNew(slot.Input))
                        Tick.FillSlot(run.RunBy, slot);
            for (const CompiledLogicVariable& variable : graph.Variables)
                if (isNew(variable.Input))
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
            if (hold.Is != LogicHold::Status::Free && std::ranges::find(kept, hold.Number) != kept.end())
                continue;
            while (std::ranges::find(kept, next) != kept.end())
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
        const bool over = was.Is == LogicHold::Status::Completed || was.Is == LogicHold::Status::Failed;
        if (From.Holding == nullptr)
        {
            (void)Holding.GiveAsBefore(*hold, { .Given = was.Given });
            hold->Is = over ? was.Is : LogicHold::Status::Waiting;
            return;
        }
        const CompiledLogicSteps& before = From.Holding->Table;
        const CompiledVerbCall& call =
            LogicBodyOf<CompiledLogicHold>(before.Steps[FindLogicStepAt(before, was.Step.Key)]).Call;
        const bool same = Holding.GiveAsBefore(*hold, { .Steps = &before, .Call = &call, .Given = was.Given });
        hold->Is = same ? was.Is : LogicHold::Status::Waiting;
        if (same)
            kept.push_back(was.Lease);
    }

    // Whether the part is in the state it was in, with everything in it as it was.
    [[nodiscard]] bool GoesOn(std::uint16_t part) const
    {
        const LogicPartRun& run = Run.Parts[part];
        return run.Is == LogicPartRun::Status::Running && run.State != kNoLogicState
            && std::ranges::find(ToRestart, part, &Restart::Part) == ToRestart.end();
    }

    // What the state it goes on in holds now and did not then.
    void HoldWhatIsNew(std::uint16_t part)
    {
        if (!GoesOn(part))
            return;
        const CompiledLogicState& state = Run.StateOf(Run.Parts[part]);
        for (std::uint16_t step = state.FirstHold; step < state.EndStep; ++step)
        {
            if (Run.StepOf(step).Body == nullptr)
                continue;
            if (LogicHold* hold = Holding.ClaimForState(part, step))
                hold->Is = LogicHold::Status::Waiting;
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
    std::vector<LogicGraphRecord>& Records;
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
        FillLogicGraphSlots(run, host, scratch.Records);
    LogicGraphReturn(run, snapshot, host, scratch, restarts).Do();
}
