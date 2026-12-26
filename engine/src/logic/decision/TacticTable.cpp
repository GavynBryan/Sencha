#include <logic/decision/TacticTable.h>

#include <assets/data/DataAssetCache.h>
#include <authored/AuthoredQueryRegistry.h>
#include <core/text/JoinText.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <format>

namespace
{
    constexpr std::string_view kTacticType = DataTypeDefinition<DecisionTactic>::TypeName;

    void AddConsiderations(const std::vector<DecisionRule>& rules, SelectionOptionDesc& option)
    {
        for (const DecisionRule& rule : rules)
            option.Considerations.push_back(rule.Consideration);
    }

    bool AsksFewEnough(std::string_view what, const SelectionOptionDesc& option, std::vector<std::string>& errors)
    {
        if (option.Considerations.size() <= kMaxSelectionConsiderations)
            return true;
        errors.push_back(std::format("{} asks {} questions, and {} is the most", what, option.Considerations.size(),
                                     kMaxSelectionConsiderations));
        return false;
    }
}

bool TacticBinding::BindFrom(const DataAssetCache& cache, DataAssetHandle asset, std::vector<std::string>& errors)
{
    Asset = DataAssetStamp::Of(cache, asset);
    Bound.reset();
    const auto* desc = cache.TryGet<DecisionTacticDesc>(asset, kTacticType);
    if (desc == nullptr)
    {
        errors.push_back("it is another type of file");
        return false;
    }
    if (Given.empty())
    {
        Bound = desc->Tactic;
        return true;
    }
    DecisionTactic tactic;
    if (!CompileDecisionTactic(*desc->Authored, Given, tactic, errors))
        return false;
    Bound = std::move(tactic);
    return true;
}

bool TacticBinding::Refresh(const DataAssetCache& cache, std::vector<std::string>& errors)
{
    if (Asset.Matches(cache))
        return false;
    (void)BindFrom(cache, Asset.Asset, errors);
    return true;
}

TacticTable::TacticTable(const DecisionProfile& profile)
    : Name(profile.Name)
    , Graph(MakeDecisionStateGraph(profile))
{
    for (const DecisionTacticUse& use : Graph.Tactics)
        Tactics.push_back({ .Leased = { use.Tactic, kTacticType, TacticBinding(use.Parameters) },
                            .Problems = { "it did not load" } });
}

LeasedBindingStep TacticTable::Update(RuntimeAssets& assets, const AuthoredQueryRegistry* queries,
                                      const GameplayTagRegistry* tags, std::vector<std::string>& errors)
{
    bool moved = !std::exchange(Tried, true) || (queries != nullptr && !Queries.Matches(*queries))
        || (tags != nullptr && !Tags.Matches(*tags));
    for (ListedTactic& tactic : Tactics)
    {
        std::vector<std::string> problems;
        if (tactic.Leased.Update(assets, problems) != LeasedBindingStep::Rebound)
            continue;
        tactic.Problems = std::move(problems);
        moved = true;
    }
    if (!moved)
        return LeasedBindingStep::Unchanged;
    Queries = queries != nullptr ? CatalogStamp::Of(*queries) : CatalogStamp{};
    Tags = tags != nullptr ? TagVocabularyStamp::Of(*tags) : TagVocabularyStamp{};
    Bound.reset();
    SelectionTableDesc desc;
    SelectionTable table;
    if (Compose(desc, errors) && BindSelectionTable(desc, queries, tags, table, errors))
        Bound = std::move(table);
    return LeasedBindingStep::Rebound;
}

bool TacticTable::Compose(SelectionTableDesc& out, std::vector<std::string>& errors) const
{
    out.Name = Name;
    out.Entities.assign(kDecisionEntities.begin(), kDecisionEntities.end());
    bool ok = true;
    for (std::size_t index = 0; index < Tactics.size(); ++index)
    {
        const DecisionTacticUse& use = Graph.Tactics[index];
        const std::string& name = Graph.TacticNames[index];
        const DecisionTactic* tactic = Tactics[index].Leased.Get().Tactic();
        if (tactic == nullptr)
        {
            errors.push_back(std::format("tactic '{}' ('{}'): {}", name, use.Tactic, JoinText(Tactics[index].Problems, "; ")));
            ok = false;
            continue;
        }
        SelectionOptionDesc& option = out.Options.emplace_back();
        option.Name = name;
        option.CommitSeconds = use.HoldFor;
        AddConsiderations(tactic->Needs, option);
        AddConsiderations(use.Prefers, option);
        ok = AsksFewEnough(std::format("tactic '{}'", name), option, errors) && ok;
    }
    for (const SelectionOptionDesc& condition : Graph.Conditions)
    {
        out.Options.push_back(condition);
        ok = AsksFewEnough(std::format("the {}", condition.Name), condition, errors) && ok;
    }
    return ok;
}
