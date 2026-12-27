#pragma once

#include "rehearsal/RehearsedCalls.h"

#include <authored/AuthoredValue.h>
#include <authored/VerbDispatcher.h>
#include <ecs/LeaseOwner.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

class RehearsalStandIns;
class RehearsedValues;

// Stands behind every verb there is while a graph is rehearsed. It does nothing: it says yes, or what was decided it
// should, and keeps what is held until that is let go.
class RehearsedVerbs
{
public:
    // How many entities the verbs of one run make to answer with. From then on they answer with nobody.
    static constexpr std::size_t kMostMade = 1024;

    struct Hold
    {
        RehearsedCall Call;
        VerbId Verb;
        LeaseOwner Owner;
        LeaseStanding Stands = LeaseStanding::Held;
    };
    // What came of the last time a verb was asked to do this.
    struct Asked
    {
        RehearsedCall Call;
        VerbId Verb;
        VerbAnswer Answer{};
    };

    // Stands behind `verbs` for as long as it lives, which has to be the shorter of the two.
    RehearsedVerbs(RehearsalStandIns& standIns, const RehearsedValues& values, VerbDispatcher& verbs);
    RehearsedVerbs(const RehearsedVerbs&) = delete;
    RehearsedVerbs& operator=(const RehearsedVerbs&) = delete;

    VerbAnswer Invoke(const VerbInvocation& invocation);

    // The code of the reason it refuses with, or none for one that accepts; and what it answers then.
    DecisionsByCall<std::optional<std::uint16_t>> Refusals;
    DecisionsByCall<RehearsedAnswer> Results;
    // What is still held that `call` covers is over: the one numbered `which` of them, from 1, or all of them. False when there
    // is none.
    bool Settle(const RehearsedCall& call, std::optional<std::uint32_t> which, LeaseStanding stands);

    [[nodiscard]] std::span<const Hold> Held() const { return Holds; }
    [[nodiscard]] const RehearsedCallList<Asked>& AskedSoFar() const { return Calls; }
    // Every time one was asked since this was last called, in order. A hold told again what it has already is not among them.
    [[nodiscard]] std::vector<RehearsedCall> TakeAsked() { return std::exchange(LatelyAsked, {}); }
    [[nodiscard]] bool WantedToMakeMore() const { return IsOverMade; }

private:
    [[nodiscard]] Hold* HeldBy(const VerbInvocation& invocation);
    VerbAnswer DoAsAsked(const VerbInvocation& invocation);
    // Makes whoever it answers with, where that is someone new.
    [[nodiscard]] AuthoredValue MakeResult(const RehearsedCall& call, const VerbDefinition& verb);

    RehearsalStandIns& StandIns;
    const VerbRegistry& Verbs;
    const RehearsedValues& Values;
    std::vector<Hold> Holds;
    RehearsedCallList<Asked> Calls;
    std::vector<RehearsedCall> LatelyAsked;
    std::size_t MadeSoFar = 0;
    bool IsOverMade = false;
    std::vector<VerbBindingToken> Bound;
};
