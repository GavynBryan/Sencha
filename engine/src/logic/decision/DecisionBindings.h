#pragma once

#include "LeasedBinding.h"

#include <abilities/AbilityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/selection/SelectionTable.h>
#include <spatial/candidates/CandidateEvaluation.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class CandidateScratch;
class DecisionSlots;

enum class DecisionEntityRole : std::uint8_t
{
    Self,
    Target,
    None,
};

// One option of a table and what its profile carries it out with.
struct BoundDecisionOption
{
    const DecisionOptionPlan* Plan = nullptr;
    AbilityId Ability;
    GameplayTagId ClaimTag;
    // It has a plan, and all it reads and claims exists. One that is not sound is never chosen.
    bool Usable = false;
    bool WarnedNotGranted = false;
};

struct BoundDecisionProfile
{
    // A copy, found by content: a profile loaded again can sit at a freed one's address.
    DecisionProfile Profile;
    LeasedBinding<SelectionTableDesc, SelectionTableBinding> Table;
    bool WarnedBlind = false;
    GameplayTagId Hostile;
    // In the table's order; an input nothing supplies is null.
    std::vector<const DecisionInput*> Inputs;
    std::vector<DecisionEntityRole> Entities;
    std::vector<BoundDecisionOption> Options;

    // Null when the table last failed to bind.
    [[nodiscard]] const SelectionTable* BoundTable() const { return Table.Get().Table(); }
    // Null for no option, or one the profile has no plan for.
    [[nodiscard]] const DecisionOptionPlan* PlanOf(std::uint32_t option) const
    {
        return option < Options.size() ? Options[option].Plan : nullptr;
    }
};

// Binds what decision profiles name -- tables, inputs, tags, abilities, place
// evaluations -- into the World, and logs what does not fit together, each fault
// once a binding. docs/gameplay/decision-agent.md, "When content does not fit".
class DecisionBindings
{
public:
    // Reads each of these for as long as it lives. A place evaluation must fit `places`.
    DecisionBindings(const DecisionAgents::Services& services, const DecisionHooks& hooks, const DecisionSlots& slots,
                     const CandidateScratch& places);

    void RegisterInput(std::string name, DecisionInput input);

    // Finding a profile's binding compares every field, so during a pass each is found once and remembered by the
    // profile's address. Outside one, where assets reload, nothing is remembered.
    void BeginPass();
    void EndPass();

    // Null while the profile's table is not loaded or does not bind.
    [[nodiscard]] BoundDecisionProfile* Bind(const World& world, const DecisionProfile* profile);
    // Null until Bind has been asked for it.
    [[nodiscard]] BoundDecisionProfile* Find(const DecisionProfile* profile);
    // Null while the evaluation is not loaded or does not bind.
    [[nodiscard]] const CandidateEvaluation* BindPlace(const World& world, std::string_view path);
    // Whether `agent` holds the option's ability; the first of a profile's agents that does not is logged.
    [[nodiscard]] bool IsGranted(const World& world, EntityId agent, BoundDecisionProfile& profile,
                                 std::uint32_t option) const;

    // A profile whose hostile tag its agent's sight sensor does not look for never sees a target.
    void WarnIfBlindToHostile(const World& world, EntityId agent, BoundDecisionProfile& profile) const;

    // Releases every lease.
    void Close();

private:
    // A place evaluation the profiles name, bound once however many name it.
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
    void ResolveInputs(BoundDecisionProfile& bound, const SelectionTable& table) const;
    void ResolveEntities(BoundDecisionProfile& bound, const SelectionTable& table) const;
    [[nodiscard]] BoundDecisionOption ResolveOption(const World& world, const BoundDecisionProfile& bound,
                                                    const SelectionTable& table, const SelectionOption& option) const;
    [[nodiscard]] GameplayTagId ResolveTag(const World& world, const SelectionTable& table, std::string_view what,
                                           std::string_view tag) const;
    void AddPlaces(const DecisionProfile& profile);
    void ReportPlace(const BoundPlace& place) const;
    void Report(std::string message) const;

    const DecisionAgents::Services& Use;
    const DecisionHooks& Hooks;
    const DecisionSlots& Slots;
    const CandidateScratch& PlaceScratch;
    std::unordered_map<std::string, DecisionInput> Inputs;
    std::vector<std::unique_ptr<BoundDecisionProfile>> Profiles;
    std::vector<MatchedProfile> Matches;
    bool InPass = false;
    std::vector<BoundPlace> Places;
    std::vector<std::string> Errors;
};
