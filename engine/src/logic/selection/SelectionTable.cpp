#include <logic/selection/SelectionTable.h>

#include <assets/data/DataAssetCache.h>
#include <authored/AuthoredQueryRegistry.h>
#include <gameplay_tags/GameplayTagQueryNames.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <format>

namespace
{
    template<typename Names>
    std::optional<std::uint8_t> IndexIn(const Names& names, std::string_view name)
    {
        const auto found = std::ranges::find(names, name);
        if (found == names.end())
            return std::nullopt;
        return static_cast<std::uint8_t>(found - names.begin());
    }

    [[nodiscard]] bool IsNumeric(DataFieldKind kind)
    {
        return kind == DataFieldKind::Bool || kind == DataFieldKind::Int || kind == DataFieldKind::Float;
    }

    // The query `desc` asks, bound; the querier asks for itself unless `desc` says who asks.
    bool BindQuestion(const SelectionConsiderationDesc& desc, const AuthoredQueryRegistry* queries,
                      const GameplayTagRegistry* tags, SelectionQuestion& out, std::string_view subject, std::vector<std::string>& errors)
    {
        if (queries == nullptr)
        {
            errors.push_back(std::format("{}: no authored query catalog to resolve '{}' against", subject, desc.Query));
            return false;
        }
        out.Query = desc.Query;
        std::vector<std::string_view> arguments;
        for (const SelectionEntityArgument& argument : desc.EntityArguments)
        {
            arguments.push_back(argument.Argument);
            out.Entities.push_back(argument.Entity);
        }
        const AuthoredQueryDefinition* definition = queries->Get(queries->Find(desc.Query));
        const std::optional<std::string_view> asker = definition != nullptr ? AskerArgumentOf(*definition) : std::nullopt;
        if (asker && desc.Constants.Find(*asker) == nullptr && std::ranges::find(arguments, *asker) == arguments.end())
        {
            arguments.push_back(*asker);
            out.Entities.push_back(0);
        }
        out.EntitySlots.resize(arguments.size());
        return CompileAuthoredQueryCall(*queries, tags, desc.Query, desc.Constants, arguments, out.EntitySlots,
                                        subject, out.Call, errors);
    }

    // What the rule needs of the answer: a number, and a curve unless it is already 0 or 1.
    bool RuleFitsAnswer(const SelectionConsiderationDesc& desc, DataFieldKind answer, std::string_view subject,
                        std::vector<std::string>& errors)
    {
        if (!IsNumeric(answer))
        {
            errors.push_back(std::format("{}: '{}' answers with a value no curve can score", subject, desc.Query));
            return false;
        }
        if (desc.Rule.Mode == ConsiderationMode::Score && !desc.Rule.Curve && answer != DataFieldKind::Bool)
        {
            errors.push_back(std::format("{}: scoring '{}' needs a curve", subject, desc.Query));
            return false;
        }
        return true;
    }

    [[nodiscard]] bool AsksTheSame(const SelectionQuestion& a, const SelectionQuestion& b)
    {
        return a.Call.Query.Slot == b.Call.Query.Slot && a.EntitySlots == b.EntitySlots && a.Entities == b.Entities
            && std::ranges::equal(a.Call.Arguments.Values(), b.Call.Arguments.Values());
    }

    std::uint32_t FindOrAddQuestion(std::vector<SelectionQuestion>& questions, SelectionQuestion question)
    {
        const auto found = std::ranges::find_if(
            questions, [&](const SelectionQuestion& asked) { return AsksTheSame(asked, question); });
        const auto index = static_cast<std::uint32_t>(found - questions.begin());
        if (found == questions.end())
            questions.push_back(std::move(question));
        return index;
    }

    bool BindInterrupt(const GameplayTagQueryNames& names, const GameplayTagRegistry* tags, GameplayTagQuery& out,
                       std::vector<std::string>& errors)
    {
        if (tags == nullptr)
        {
            errors.push_back("interrupt: no tag registry to resolve tags against");
            return false;
        }
        std::vector<std::string> missing;
        out = ResolveTagQuery(names, *tags, missing);
        for (const std::string& name : missing)
            errors.push_back(std::format("interrupt: '{}' is not a registered gameplay tag", name));
        return missing.empty();
    }

    bool BindOption(const SelectionOptionDesc& desc, std::string_view subject, const AuthoredQueryRegistry* queries,
                    const GameplayTagRegistry* tags, std::vector<SelectionQuestion>& questions, SelectionOption& out, std::vector<std::string>& errors)
    {
        out.Name = desc.Name;
        out.CommitSeconds = desc.CommitSeconds;
        bool ok = true;
        for (std::size_t index = 0; index < desc.Considerations.size(); ++index)
        {
            const SelectionConsiderationDesc& consideration = desc.Considerations[index];
            const std::string where = std::format("{} consideration {}", subject, index);
            SelectionQuestion question;
            if (!BindQuestion(consideration, queries, tags, question, where, errors)
                || !RuleFitsAnswer(consideration, queries->Get(question.Call.Query.Slot)->Result.Kind, where, errors))
            {
                ok = false;
                continue;
            }
            if (!consideration.Rule.WeighsNothing())
                out.Considerations.push_back({ FindOrAddQuestion(questions, std::move(question)), consideration.Rule });
        }
        return ok;
    }
}

std::optional<std::uint8_t> SelectionTable::FindEntity(std::string_view name) const
{
    return IndexIn(Entities_, name);
}

std::optional<std::uint32_t> SelectionTable::FindOption(std::string_view name) const
{
    const auto found = std::ranges::find(Options_, name, &SelectionOption::Name);
    if (found == Options_.end())
        return std::nullopt;
    return static_cast<std::uint32_t>(found - Options_.begin());
}

bool BindSelectionTable(const SelectionTableDesc& desc, const AuthoredQueryRegistry* queries,
                        const GameplayTagRegistry* tags, SelectionTable& out, std::vector<std::string>& errors)
{
    SelectionTable bound;
    bound.Name_ = desc.Name;
    bound.Entities_ = desc.Entities;
    bound.SwitchMargin_ = desc.SwitchMargin;
    bound.Mode_ = desc.Mode;
    bound.BandWidth_ = desc.BandWidth;

    bound.HasInterrupt = !desc.Interrupt.Empty();
    bool ok = !bound.HasInterrupt || BindInterrupt(desc.Interrupt, tags, bound.Interrupt_, errors);
    for (std::size_t index = 0; index < desc.Options.size(); ++index)
    {
        const std::string subject = std::format("option {} '{}'", index, desc.Options[index].Name);
        ok = BindOption(desc.Options[index], subject, queries, tags, bound.Questions_, bound.Options_.emplace_back(), errors)
            && ok;
    }

    if (!ok)
        return false;
    out = std::move(bound);
    return true;
}

bool SelectionTableBinding::BindFrom(const DataAssetCache& cache, DataAssetHandle asset,
                                     const AuthoredQueryRegistry* queries, const GameplayTagRegistry* tags,
                                     std::vector<std::string>& errors)
{
    Asset = DataAssetStamp::Of(cache, asset);
    Queries = queries != nullptr ? CatalogStamp::Of(*queries) : CatalogStamp{};
    Tags = tags != nullptr ? TagVocabularyStamp::Of(*tags) : TagVocabularyStamp{};
    Bound.reset();

    const auto* desc = cache.TryGet<SelectionTableDesc>(asset, kSelectionTableTypeName);
    if (desc == nullptr)
    {
        errors.push_back(std::format("'{}' is not a resident selection table", cache.GetName(asset)));
        return false;
    }
    SelectionTable table;
    if (!BindSelectionTable(*desc, queries, tags, table, errors))
        return false;
    Bound = std::move(table);
    return true;
}

bool SelectionTableBinding::Refresh(const DataAssetCache& cache, const AuthoredQueryRegistry* queries,
                                    const GameplayTagRegistry* tags, std::vector<std::string>& errors)
{
    bool changed = !Asset.Matches(cache);
    if (queries != nullptr)
        changed = changed || !Queries.Matches(*queries);
    if (tags != nullptr)
        changed = changed || !Tags.Matches(*tags);
    if (!changed)
        return false;
    (void)BindFrom(cache, Asset.Asset, queries, tags, errors);
    return true;
}
