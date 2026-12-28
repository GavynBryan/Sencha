#include "rehearsal/RehearsedVerbs.h"

#include "rehearsal/RehearsalStandIns.h"
#include "rehearsal/RehearsedValues.h"

#include <algorithm>
#include <utility>

RehearsedVerbs::RehearsedVerbs(RehearsalStandIns& standIns, const RehearsedValues& values, VerbDispatcher& verbs)
    : StandIns(standIns)
    , Verbs(verbs.Registry())
    , Values(values)
{
    for (const VerbId verb : Verbs.Live())
        Bound.push_back(verbs.Bind(verb, *this));
}

RehearsedVerbs::Hold* RehearsedVerbs::HeldBy(const VerbInvocation& invocation)
{
    const auto held = std::ranges::find_if(Holds, [&](const Hold& hold) {
        return hold.Verb == invocation.Verb && hold.Owner == invocation.Owner;
    });
    return held != Holds.end() ? &*held : nullptr;
}

VerbAnswer RehearsedVerbs::Invoke(const VerbInvocation& invocation)
{
    if (invocation.Step == LeaseStep::Probe)
    {
        const Hold* held = HeldBy(invocation);
        return VerbAnswerOf(held != nullptr ? held->Stands : LeaseStanding::Failed);
    }
    if (invocation.Step == LeaseStep::Release)
    {
        if (const Hold* held = HeldBy(invocation))
            Holds.erase(Holds.begin() + (held - Holds.data()));
        return {};
    }
    return DoAsAsked(invocation);
}

VerbAnswer RehearsedVerbs::DoAsAsked(const VerbInvocation& invocation)
{
    const VerbDefinition& verb = *Verbs.Get(invocation.Verb);
    RehearsedCall call{ .Name = verb.Name,
                        .Given = StandIns.ArgumentsText(verb.Arguments.Children, invocation.Arguments->Values()) };
    Hold* held = HeldBy(invocation);
    if (invocation.Step != LeaseStep::Update || held == nullptr || held->Call != call)
        LatelyAsked.push_back(call);
    const std::optional<std::uint16_t>* decided = Refusals.For(call);
    const std::optional<std::uint16_t> refusal = decided != nullptr ? *decided : std::nullopt;
    const VerbAnswer answer = refusal ? VerbAnswer(VerbAdmission::Refused, *refusal) : VerbAnswer{};
    if (Asked* asked = Calls.Note({ .Call = call, .Verb = invocation.Verb }))
        asked->Answer = answer;
    if (!answer.Accepted())
        return answer;
    if (invocation.Result != nullptr)
        *invocation.Result = MakeResult(call, verb);
    if (invocation.Step == LeaseStep::Acquire || invocation.Step == LeaseStep::Update)
    {
        Hold taken{ .Call = std::move(call), .Verb = invocation.Verb, .Owner = invocation.Owner };
        if (held != nullptr)
            *held = std::move(taken);
        else
            Holds.push_back(std::move(taken));
    }
    return answer;
}

AuthoredValue RehearsedVerbs::MakeResult(const RehearsedCall& call, const VerbDefinition& verb)
{
    if (const RehearsedAnswer* decided = Results.For(call))
        return decided->Value;
    // Whoever a verb answers with was not there before: something it made.
    if (const DataFieldSchema& result = UnwrapDataField(*verb.Result); result.Kind == DataFieldKind::Entity)
    {
        IsOverMade = MadeSoFar == kMostMade;
        if (IsOverMade)
            return AuthoredValue::Entity(EntityId{});
        ++MadeSoFar;
        const EntityId made = StandIns.Make(verb.Name);
        (void)StandIns.Give(made, result.Reference.ComponentIdentity);
        return AuthoredValue::Entity(made);
    }
    return Values.StartingValueOf(*verb.Result);
}

bool RehearsedVerbs::Settle(const RehearsedCall& call, std::optional<std::uint32_t> which, LeaseStanding stands)
{
    std::uint32_t same = 0;
    bool any = false;
    for (Hold& hold : Holds)
    {
        if (hold.Stands != LeaseStanding::Held || !call.Covers(hold.Call))
            continue;
        ++same;
        if (which && same != *which)
            continue;
        hold.Stands = stands;
        any = true;
    }
    return any;
}
