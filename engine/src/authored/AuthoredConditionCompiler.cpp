#include <authored/AuthoredValueCompiler.h>

#include <authored/AuthoredComparison.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace
{
bool AnswersANumber(const DataFieldSchema& result)
{
    return result.Kind == DataFieldKind::Int || result.Kind == DataFieldKind::Float;
}

void AddBound(AuthoredCompare compare, double number, CompiledAuthoredCondition& out)
{
    if (!std::isfinite(number))
        return;
    CompiledAuthoredComparison& comparison = out.Comparisons.emplace_back();
    comparison.Compare = compare;
    comparison.With.Constant = AuthoredValue::Float(number);
}
} // namespace

std::uint16_t AuthoredValueCompiler::Condition(const AuthoredConditionDesc& desc, const std::string& where)
{
    CompiledAuthoredCondition out;
    switch (desc.Form)
    {
    case AuthoredConditionForm::Entity: out.Resolved = EntityCondition(desc, where, out); break;
    case AuthoredConditionForm::Tag: out.Resolved = TagCondition(desc, where, out); break;
    case AuthoredConditionForm::Gone:
        out.Kind = AuthoredConditionKind::Gone;
        out.Resolved = ValueOfKind(desc.Subject, DataFieldKind::Entity, "an entity", where, out.Subject);
        break;
    case AuthoredConditionForm::Query: out.Resolved = QueryCondition(desc, where, out); break;
    case AuthoredConditionForm::Compare: out.Resolved = Comparison(desc, where, out); break;
    case AuthoredConditionForm::All: out.Kind = AuthoredConditionKind::All; break;
    case AuthoredConditionForm::Any: out.Kind = AuthoredConditionKind::Any; break;
    case AuthoredConditionForm::Not: out.Kind = AuthoredConditionKind::Not; break;
    case AuthoredConditionForm::Unreadable: out.Resolved = false; break;
    }
    for (std::size_t i = 0; i < desc.Children.size(); ++i)
        out.Children.push_back(Condition(desc.Children[i], std::format("{} part {}", where, i + 1)));
    return AddCondition(std::move(out));
}

std::vector<std::uint16_t> AuthoredValueCompiler::EachCondition(std::span<const AuthoredConditionDesc> desc,
                                                                std::string_view noun)
{
    std::vector<std::uint16_t> conditions;
    for (std::size_t i = 0; i < desc.size(); ++i)
        conditions.push_back(Condition(desc[i], std::format("{} {}", noun, i + 1)));
    return conditions;
}

std::uint16_t AuthoredValueCompiler::AddCondition(CompiledAuthoredCondition condition)
{
    Conditions.push_back(std::move(condition));
    return static_cast<std::uint16_t>(Conditions.size() - 1);
}

bool AuthoredValueCompiler::AllResolved(std::span<const std::uint16_t> conditions) const
{
    return std::ranges::all_of(conditions, [this](std::uint16_t condition) {
        return Conditions[condition].Resolved && AllResolved(Conditions[condition].Children);
    });
}

bool AuthoredValueCompiler::Tags(const GameplayTagQueryNames& names, std::string_view where, GameplayTagQuery& out)
{
    if (Env.Bindings.Tags == nullptr)
        return Report(where, "this World has no gameplay tags");
    std::vector<std::string> missing;
    out = ResolveTagQuery(names, *Env.Bindings.Tags, missing);
    for (const std::string& tag : missing)
        Report(where, std::format("no gameplay tag '{}'", tag));
    return missing.empty();
}

ComponentId AuthoredValueCompiler::ComponentOf(std::string_view identity, std::string_view where)
{
    const ComponentId component = Env.Components != nullptr
        ? Env.Components->GetComponentIdByType(MakeComponentTypeId(identity))
        : InvalidComponentId;
    if (component == InvalidComponentId)
        Report(where, std::format("no component '{}'", identity));
    return component;
}

bool AuthoredValueCompiler::EntityCondition(const AuthoredConditionDesc& desc, const std::string& where,
                                            CompiledAuthoredCondition& out)
{
    out.Kind = AuthoredConditionKind::Entity;
    bool ok = ValueOfKind(desc.Subject, DataFieldKind::Entity, "an entity", where, out.Subject);
    for (const std::string& identity : desc.Components)
    {
        const ComponentId component = ComponentOf(identity, where);
        if (component == InvalidComponentId)
            ok = false;
        else
            out.Components.push_back(component);
    }
    out.HasTags = !desc.Tags.Empty();
    return (!out.HasTags || Tags(desc.Tags, where, out.Tags)) && ok;
}

bool AuthoredValueCompiler::TagCondition(const AuthoredConditionDesc& desc, const std::string& where,
                                         CompiledAuthoredCondition& out)
{
    out.Kind = AuthoredConditionKind::Tag;
    const bool ok = ValueOfKind(desc.Subject, DataFieldKind::GameplayTag, "a gameplay tag", where, out.Subject);
    if (desc.Tags.Empty())
        return Report(where, "a tag condition names the tags it matches");
    return Tags(desc.Tags, where, out.Tags) && ok;
}

bool AuthoredValueCompiler::QueryCondition(const AuthoredConditionDesc& desc, const std::string& where,
                                           CompiledAuthoredCondition& out)
{
    out.Kind = AuthoredConditionKind::Compare;
    const std::optional<DataFieldSchema> answer = Produced(desc.Subject, where, out.Subject);
    if (!answer)
        return false;
    if (answer->Kind != DataFieldKind::Bool && !AnswersANumber(*answer))
        return Report(where, std::format("'{}' answers neither true or false nor a number", desc.Subject.Query));
    if (answer->Kind != DataFieldKind::Bool && !desc.Require)
        return Report(where, std::format("'{}' answers a number; 'require' says which", desc.Subject.Query));
    const ValueBounds bounds = desc.Require.value_or(ValueBounds::Exactly(1.0));
    AddBound(AuthoredCompare::AtLeast, bounds.Min, out);
    AddBound(AuthoredCompare::AtMost, bounds.Max, out);
    return true;
}

bool AuthoredValueCompiler::Comparison(const AuthoredConditionDesc& desc, const std::string& where,
                                       CompiledAuthoredCondition& out)
{
    out.Kind = AuthoredConditionKind::Compare;
    if (desc.Subject.Form == AuthoredValueForm::Constant)
        return Report(where, "'value' is a port or a query's answer; compare it with a constant instead");
    const std::optional<DataFieldSchema> subject = Produced(desc.Subject, where, out.Subject);
    if (!subject || !Modifiers(desc.Subject, *subject, where, out.Subject))
        return false;
    bool ok = true;
    for (const AuthoredComparisonDesc& comparison : desc.Comparisons)
        ok = ComparedWith(comparison, *subject, where, out.Comparisons.emplace_back()) && ok;
    return ok;
}

bool AuthoredValueCompiler::ComparedWith(const AuthoredComparisonDesc& desc, const DataFieldSchema& subject,
                                         const std::string& where, CompiledAuthoredComparison& out)
{
    out.Compare = desc.Compare;
    const bool constant = desc.With.Form == AuthoredValueForm::Constant;
    const std::optional<DataFieldSchema> with =
        constant ? std::optional(AuthoredComparandOf(subject)) : Produced(desc.With, where, out.With);
    if (!with)
        return false;
    if (const std::string_view refusal = AuthoredComparisonRefusal(subject, desc.Compare, *with); !refusal.empty())
        return Report(where, refusal);
    return constant ? Value(desc.With, *with, where, out.With) : Modifiers(desc.With, *with, where, out.With);
}
