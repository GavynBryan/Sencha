#pragma once

#include "DecisionStateGraph.h"
#include "LeasedBinding.h"
#include "TacticTable.h"

#include <abilities/AbilityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/selection/SelectionTable.h>
#include <spatial/candidates/CandidateEvaluation.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class CandidateScratch;

// One tactic an agent chooses among, bound.
struct BoundDecisionOption
{
    std::string Name{};
    // With its state's name, which no other option of the profile shares.
    std::string TableName{};
    DecisionAction Action{};
    AbilityId Ability{};
    GameplayTagId ClaimTag{};
    // What the game knows it by.
    std::vector<GameplayTagId> Tags{};
    // What it claims exists. One that is not usable is never chosen.
    bool Usable = false;
    // The bind of the profile that last changed what an agent running it runs or claims.
    std::uint32_t ChangedIn = 0;
    bool WarnedNotGranted = false;
};

struct BoundDecisionProfile
{
    // A copy, found by content: a profile loaded again can sit at a freed one's address.
    DecisionProfile Profile;
    TacticTable Tactics;
    bool WarnedBlind = false;
    GameplayTagId Hostile;
    // The table's first options: those after them are exits' conditions.
    std::vector<BoundDecisionOption> Options;
    DecisionStateGraph Graph;
    // Counts binds, so that a trace is read only with the table it was made from.
    std::uint32_t Revision = 0;

    // Null when the table last failed to bind.
    [[nodiscard]] const SelectionTable* BoundTable() const { return Tactics.Table(); }
    // Null for no option.
    [[nodiscard]] const DecisionAction* ActionOf(std::uint32_t option) const
    {
        return option < Options.size() ? &Options[option].Action : nullptr;
    }
};

// Whether an agent that runs one goes on when told to run the other: the same ability, under the same claim.
[[nodiscard]] bool RunsTheSame(const DecisionAction& a, const DecisionAction& b);

// "Decision profile 'soldier'".
[[nodiscard]] std::string DecisionProfileText(const DecisionProfile& profile);

// Binds what decision profiles name -- tactics, queries, tags, abilities, place
// evaluations -- into the World, and logs what does not fit together, each fault
// once a binding. docs/gameplay/decision-agent.md, "When content does not fit".
class DecisionBindings
{
public:
    // Reads each of these for as long as it lives. A place evaluation must fit `places`.
    DecisionBindings(const DecisionAgents::Services& services, const DecisionHooks& hooks,
                     const CandidateScratch& places);

    // Finding a profile's binding compares every field, so during a pass each is found once and remembered by the
    // profile's address. Outside one, where assets reload, nothing is remembered.
    void BeginPass();
    void EndPass();

    // Null while one of the profile's tactics is not loaded or does not bind.
    [[nodiscard]] BoundDecisionProfile* Bind(const World& world, const DecisionProfile* profile);
    // Null until Bind has been asked for it.
    [[nodiscard]] BoundDecisionProfile* Find(const DecisionProfile* profile);
    // The action's position with its parameters given. Null while the evaluation is not loaded or does not bind.
    [[nodiscard]] const CandidateEvaluation* BindPlace(const World& world, const DecisionAction& action);
    // Whether `agent` holds the option's ability; the first of a profile's agents that does not is logged.
    [[nodiscard]] bool IsGranted(const World& world, EntityId agent, BoundDecisionProfile& profile,
                                 std::uint32_t option) const;

    // A profile whose hostile tag its agent's sight sensor does not look for never sees a target.
    void WarnIfBlindToHostile(const World& world, EntityId agent, BoundDecisionProfile& profile) const;

    // Releases every lease.
    void Close();

private:
    // A place evaluation the profiles name, bound once for each set of parameters they give it.
    struct BoundPlace
    {
        std::string Path;
        LeasedBinding<CandidateEvaluationDesc, CandidateEvaluationBinding> Evaluation;
    };

    struct MatchedProfile
    {
        const DecisionProfile* Profile = nullptr;
        BoundDecisionProfile* Bound = nullptr;
        bool Refreshed = false;
    };

    // Null for a profile never bound.
    [[nodiscard]] MatchedProfile* Match(const DecisionProfile& profile);
    void Refresh(const World& world, BoundDecisionProfile& bound);
    void Resolve(const World& world, BoundDecisionProfile& bound, const SelectionTable& table);
    void ResolveTactics(const World& world, BoundDecisionProfile& bound, const SelectionTable& table) const;
    void ReportStateProblems(const BoundDecisionProfile& bound, const SelectionTable& table) const;
    void ReportTagsPastTheMost(const BoundDecisionProfile& bound) const;
    [[nodiscard]] BoundDecisionOption ResolveOption(const World& world, const DecisionProfile& profile,
                                                    std::string name, const DecisionAction& action) const;
    [[nodiscard]] GameplayTagId ResolveTag(const World& world, const DecisionProfile& profile, std::string_view what,
                                           std::string_view tag) const;
    [[nodiscard]] BoundPlace* FindPlace(const DecisionAction& action);
    void AddPlace(const DecisionAction& action);
    void ReportPlace(const BoundPlace& place) const;
    void Report(std::string message) const;

    const DecisionAgents::Services& Use;
    const DecisionHooks& Hooks;
    const CandidateScratch& PlaceScratch;
    std::vector<std::unique_ptr<BoundDecisionProfile>> Profiles;
    std::vector<MatchedProfile> Matches;
    bool InPass = false;
    std::vector<BoundPlace> Places;
    std::vector<std::string> Errors;
};
