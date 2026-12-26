#pragma once

#include <authored/BindingDependencyStamp.h>
#include <logic/decision/DecisionProfile.h>
#include <logic/decision/DecisionStateGraph.h>
#include <logic/decision/DecisionTactic.h>
#include <logic/decision/LeasedBinding.h>
#include <logic/selection/SelectionTable.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// One tactic as an agent uses it: compiled with the parameters it gives, and again when the file changes.
class TacticBinding
{
public:
    TacticBinding() = default;
    explicit TacticBinding(std::vector<AuthoredParameterValue> given)
        : Given(std::move(given))
    {
    }

    bool BindFrom(const DataAssetCache& cache, DataAssetHandle asset, std::vector<std::string>& errors);
    // True when it rebound.
    bool Refresh(const DataAssetCache& cache, std::vector<std::string>& errors);
    // Null when the last bind failed.
    [[nodiscard]] const DecisionTactic* Tactic() const { return Bound.has_value() ? &*Bound : nullptr; }

private:
    std::vector<AuthoredParameterValue> Given;
    DataAssetStamp Asset;
    std::optional<DecisionTactic> Bound;
};

// The selection table a profile's tactics make: an option for each, which must meet the tactic's needs and scores what
// the profile prefers, and one for each exit's conditions. DecisionStateGraph says where each stands.
class TacticTable
{
public:
    TacticTable() = default;
    explicit TacticTable(const DecisionProfile& profile);

    // Rebound when it was made again, or could not be. One tactic that does not bind leaves no table.
    LeasedBindingStep Update(RuntimeAssets& assets, const AuthoredQueryRegistry* queries,
                             const GameplayTagRegistry* tags, std::vector<std::string>& errors);

    // Null when the last bind failed.
    [[nodiscard]] const SelectionTable* Table() const { return Bound.has_value() ? &*Bound : nullptr; }
    // Only while there is a table.
    [[nodiscard]] const DecisionAction& ActionOf(std::size_t option) const { return Tactics[option].Leased.Get().Tactic()->Action; }
    [[nodiscard]] const DecisionStateGraph& StateGraph() const { return Graph; }

private:
    struct ListedTactic
    {
        LeasedBinding<DecisionTacticDesc, TacticBinding> Leased;
        // Why it last did not bind, kept for when something else makes the table again.
        std::vector<std::string> Problems;
    };

    // False with the reasons in `errors` when a tactic is missing or asks too much.
    bool Compose(SelectionTableDesc& out, std::vector<std::string>& errors) const;

    std::string Name;
    DecisionStateGraph Graph;
    // In the graph's order.
    std::vector<ListedTactic> Tactics;
    CatalogStamp Queries;
    // Its options' claims and tags are resolved anew when a tag appears.
    TagVocabularyStamp Tags;
    bool Tried = false;
    std::optional<SelectionTable> Bound;
};
