#include <logic/decision/DecisionAgentLacks.h>

#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <navigation/NavAgent.h>
#include <perception/HearingSensor.h>
#include <spatial/sight/SightComponents.h>

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

namespace
{
    constexpr std::string_view kAllyQueries = "decision.allies.";

    class LackFinder
    {
    public:
        LackFinder(const World& world, EntityId agent, const DecisionProfile& profile, const TacticTable& tactics)
            : Entities(world)
            , Agent(agent)
            , Profile(profile)
            , Tactics(tactics)
        {
        }

        std::vector<DecisionAgentLack> Find()
        {
            AskSenses();
            if (Tactics.Table() == nullptr)
                return std::move(Lacks);
            for (std::size_t tactic = 0; tactic < Tactics.StateGraph().Tactics.size(); ++tactic)
                AskAbility(Tactics.ActionOf(tactic).Ability, Tactics.StateGraph().TacticNames[tactic]);
            AskBuildProfile();
            AskGroup();
            return std::move(Lacks);
        }

    private:
        void AskSenses()
        {
            const GameplayTagRegistry* tags = Entities.TryGetResource<GameplayTagRegistry>();
            const bool canSense = Entities.IsRegistered<SightSensor>() || Entities.IsRegistered<HearingSensor>();
            const GameplayTagId hostile = tags != nullptr ? tags->FindTag(Profile.Hostile) : GameplayTagId{};
            if (!canSense || !hostile.IsValid())
                return;
            const SightSensor* sight = Entities.TryGetIfRegistered<SightSensor>(Agent);
            if (sight == nullptr)
            {
                if (Entities.TryGetIfRegistered<HearingSensor>(Agent) == nullptr && !InGroup())
                    Add(DecisionAgentLackKind::Senses, {}, "has no sensor and no group to tell it of a target, so it never has one");
                return;
            }
            if (sight->LooksFor.IsValid() && !tags->IsDescendantOf(hostile, sight->LooksFor)
                && !tags->IsDescendantOf(sight->LooksFor, hostile))
                Add(DecisionAgentLackKind::SightOfHostile, Profile.Hostile,
                    std::format("is hostile to '{}', but its sight sensor looks only for '{}', so it never sees a target",
                                Profile.Hostile, tags->GetName(sight->LooksFor)));
        }

        void AskAbility(const std::string& path, std::string_view tactic)
        {
            if (std::ranges::find(Asked, path) != Asked.end())
                return;
            Asked.push_back(path);
            const AbilityRegistry* abilities = Entities.TryGetResource<AbilityRegistry>();
            if (abilities == nullptr)
                return;
            const AbilityId ability = abilities->Find(path);
            const AbilityDefinition* definition = abilities->Get(ability);
            if (definition == nullptr)
            {
                Add(DecisionAgentLackKind::UndefinedAbility, path,
                    std::format("runs '{}' by tactic '{}', which is not a defined ability, so it never chooses that tactic",
                                path, tactic));
                return;
            }
            if (Entities.TryGetIfRegistered<AbilityGrants>(Agent) == nullptr)
                AskComponent(ComponentTypeKey<AbilityGrants>::Name, path);
            else if (!IsAbilityGranted(Entities, Agent, ability))
                Add(DecisionAgentLackKind::Ability, path,
                    std::format("is not granted '{}', which tactic '{}' runs, so it never chooses that tactic", path, tactic));
            for (const std::string& component : definition->ActorComponents)
                AskComponent(component, path);
        }

        void AskComponent(std::string_view component, std::string_view ability)
        {
            const ComponentId id = Entities.GetComponentIdByType(MakeComponentTypeId(component));
            const bool known = std::ranges::find(Lacks, component, &DecisionAgentLack::Subject) != Lacks.end();
            if (id != InvalidComponentId && !Entities.HasComponent(Agent, id) && !known)
                Add(DecisionAgentLackKind::Component, std::string(component),
                    std::format("has no '{}', which '{}' needs", component, ability));
        }

        void AskBuildProfile()
        {
            const NavAgent* walker = Entities.TryGetIfRegistered<NavAgent>(Agent);
            const GameplayTagRegistry* tags = Entities.TryGetResource<GameplayTagRegistry>();
            if (walker == nullptr || tags == nullptr || tags->FindTag(walker->Profile.View()).IsValid())
                return;
            Add(DecisionAgentLackKind::BuildProfile, {},
                walker->Profile.View().empty()
                    ? "names no navigation build profile, so it cannot walk anywhere"
                    : std::format("walks navigation build profile '{}', which is not a registered gameplay tag",
                                  walker->Profile.View()));
        }

        void AskGroup()
        {
            if (InGroup())
                return;
            const std::vector<DecisionTacticUse>& tactics = Tactics.StateGraph().Tactics;
            for (std::size_t tactic = 0; tactic < tactics.size(); ++tactic)
                if (!Tactics.ActionOf(tactic).Claim.Tag.empty())
                {
                    Add(DecisionAgentLackKind::Group, {},
                        std::format("is in no group, so nothing limits how many choose tactic '{}' at once, though it claims a place",
                                    Tactics.StateGraph().TacticNames[tactic]));
                    return;
                }
            for (const SelectionQuestion& question : Tactics.Table()->Questions())
                if (question.Query.starts_with(kAllyQueries))
                {
                    Add(DecisionAgentLackKind::Group, {},
                        std::format("is in no group, so '{}' never finds it an ally", question.Query));
                    return;
                }
        }

        [[nodiscard]] bool InGroup() const { return DecisionAgents::GroupOf(Entities, Agent).IsValid(); }

        void Add(DecisionAgentLackKind kind, std::string subject, std::string text)
        {
            Lacks.push_back({ .Kind = kind, .Subject = std::move(subject), .Text = std::move(text) });
        }

        const World& Entities;
        EntityId Agent;
        const DecisionProfile& Profile;
        const TacticTable& Tactics;
        std::vector<std::string> Asked;
        std::vector<DecisionAgentLack> Lacks;
    };
}

std::vector<DecisionAgentLack> FindDecisionAgentLacks(const World& world, EntityId agent, const DecisionProfile& profile,
                                                      const TacticTable& tactics)
{
    return LackFinder(world, agent, profile, tactics).Find();
}
