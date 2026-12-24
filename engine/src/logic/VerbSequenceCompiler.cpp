#include <logic/VerbSequenceCompiler.h>

#include <authored/AuthoredArgumentMatch.h>
#include <authored/AuthoredLiteral.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/AuthoredSchema.h>
#include <authored/VerbRegistry.h>
#include <core/metadata/DataSchema.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>

namespace
{
class SequenceCompilation
{
public:
    SequenceCompilation(const VerbSequenceEnvironment& environment, std::vector<std::string>& diagnostics)
        : Env(environment)
        , Diagnostics(diagnostics)
    {
    }

    // Adds `desc` to the table after its children, and answers where it is.
    std::uint16_t Condition(const SequenceConditionDesc& desc, const std::string& where)
    {
        CompiledAuthoredCondition out;
        switch (desc.Kind)
        {
        case SequenceConditionKind::Entity: out.Resolved = EntityCondition(desc, where, out); break;
        case SequenceConditionKind::Tag: out.Resolved = TagCondition(desc, where, out); break;
        case SequenceConditionKind::Query: out.Resolved = QueryCondition(desc, where, out); break;
        case SequenceConditionKind::Compare: out.Resolved = Comparison(desc, where, out); break;
        case SequenceConditionKind::All: out.Kind = AuthoredConditionKind::All; break;
        case SequenceConditionKind::Any: out.Kind = AuthoredConditionKind::Any; break;
        case SequenceConditionKind::Not: out.Kind = AuthoredConditionKind::Not; break;
        case SequenceConditionKind::Unreadable: out.Resolved = false; break;
        }
        for (std::size_t i = 0; i < desc.Children.size(); ++i)
            out.Children.push_back(Condition(desc.Children[i], std::format("{} part {}", where, i + 1)));
        Conditions.push_back(std::move(out));
        return static_cast<std::uint16_t>(Conditions.size() - 1);
    }

    [[nodiscard]] std::vector<CompiledAuthoredCondition> TakeConditions() { return std::move(Conditions); }

    CompiledSequenceCommand Command(const SequenceCommandDesc& desc, std::size_t index)
    {
        const std::string where = std::format("command {} '{}'", index + 1, desc.Verb);
        CompiledSequenceCommand out;
        out.Verb = desc.Verb;
        out.OnFailure = desc.OnFailure;
        if (!desc.Readable)
            return out;
        if (Env.Bindings.Verbs == nullptr)
        {
            Report(where, "this World declares no verbs");
            return out;
        }

        const VerbBindingDesc binding = BindingOf(desc, index);

        std::vector<std::string> errors;
        bool ok = CompileVerbBinding(binding, Env.Bindings, out.Binding, errors);
        const VerbDefinition* verb = ok ? Env.Bindings.Verbs->Get(out.Binding.Verb) : nullptr;
        for (std::string& error : errors)
            Report(where, std::move(error));
        if (verb != nullptr && verb->Kind == VerbKind::Lease)
        {
            Report(where, "is a lease; a sequence invokes instant verbs");
            ok = false;
        }
        if (ok)
        {
            for (const VerbCompiledInput& input : out.Binding.Inputs)
            {
                const auto argument = std::ranges::find(desc.Arguments, input.Name, &SequenceArgumentDesc::Key);
                CompiledAuthoredValue value;
                if (argument == desc.Arguments.end() || input.Destinations.empty())
                    ok = false;
                else
                    ok = Value(argument->Value, input.Destinations.front().Expected,
                               std::format("{} argument '{}'", where, input.Name), value)
                        && ok;
                out.Inputs.push_back(std::move(value));
            }
        }
        if (!desc.As.empty())
            ok = NameResult(desc, verb, where, out) && ok;
        out.Resolved = ok;
        return out;
    }

    [[nodiscard]] std::uint32_t ResultCount() const { return static_cast<std::uint32_t>(Results.size()); }

private:
    static VerbBindingDesc BindingOf(const SequenceCommandDesc& desc, std::size_t index)
    {
        VerbBindingDesc binding;
        binding.Key = std::format("sequence.command.{}", index + 1);
        binding.KeyId = MakeVerbBindingKey(binding.Key);
        binding.VerbName = desc.Verb;
        for (const SequenceArgumentDesc& argument : desc.Arguments)
        {
            if (argument.Value.IsPlainConstant())
                binding.Give(argument.Key, argument.Value.Constant);
            else
                binding.TakeAsInput(argument.Key);
        }
        return binding;
    }

    struct NamedResult
    {
        std::string Name;
        DataFieldSchema Field;
    };

    bool EntityCondition(const SequenceConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out)
    {
        out.Kind = AuthoredConditionKind::Entity;
        bool ok = EntityPort(desc.Port, where, out.Subject);
        for (const std::string& identity : desc.Components)
        {
            const ComponentId component = Env.Components != nullptr
                ? Env.Components->GetComponentIdByType(MakeComponentTypeId(identity))
                : InvalidComponentId;
            if (component == InvalidComponentId)
            {
                Report(where, std::format("no component '{}'", identity));
                ok = false;
                continue;
            }
            out.Components.push_back(component);
        }
        out.HasTags = !desc.Tags.Empty();
        return (!out.HasTags || Tags(desc.Tags, where, out.Tags)) && ok;
    }

    bool TagCondition(const SequenceConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out)
    {
        out.Kind = AuthoredConditionKind::Tag;
        const bool ok = PortOf(desc.Port, DataFieldKind::GameplayTag, "a gameplay tag", where, out.Subject);
        if (desc.Tags.Empty())
        {
            Report(where, "a tag condition names the tags it matches");
            return false;
        }
        return Tags(desc.Tags, where, out.Tags) && ok;
    }

    bool QueryCondition(const SequenceConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out)
    {
        out.Kind = AuthoredConditionKind::Compare;
        out.Subject.Source = AuthoredValueSource::Query;
        const AuthoredQueryDefinition* query = FindQuery(desc.Query, where, out.Subject.Query);
        if (query == nullptr)
            return false;
        const bool ok = QueryArguments(*query, desc.Arguments, where, out.Subject.Arguments);
        const DataFieldKind answer = UnwrapDataField(query->Result).Kind;
        if (answer != DataFieldKind::Bool && answer != DataFieldKind::Int && answer != DataFieldKind::Float)
        {
            Report(where, std::format("'{}' answers neither true or false nor a number", desc.Query));
            return false;
        }
        if (answer != DataFieldKind::Bool && !desc.RequireAuthored)
        {
            Report(where, std::format("'{}' answers a number; 'require' says which", desc.Query));
            return false;
        }
        const auto bound = [&out](AuthoredCompare compare, double number) {
            if (!std::isfinite(number))
                return;
            CompiledAuthoredComparison& comparison = out.Comparisons.emplace_back();
            comparison.Compare = compare;
            comparison.With.Constant = AuthoredValue::Float(number);
        };
        bound(AuthoredCompare::AtLeast, desc.Require.Min);
        bound(AuthoredCompare::AtMost, desc.Require.Max);
        return ok;
    }

    bool Comparison(const SequenceConditionDesc& desc, const std::string& where, CompiledAuthoredCondition& out)
    {
        out.Kind = AuthoredConditionKind::Compare;
        if (desc.Value.Source == SequenceValueSource::Constant)
        {
            Report(where, "'value' is a port or a query's answer; compare it with a constant instead");
            return false;
        }
        const std::optional<DataFieldSchema> subject = Produced(desc.Value, where, out.Subject);
        if (!subject || !Modifiers(desc.Value, *subject, where, out.Subject))
            return false;
        bool ok = true;
        for (const SequenceComparisonDesc& comparison : desc.Comparisons)
            ok = ComparedWith(comparison, *subject, where, out.Comparisons.emplace_back()) && ok;
        return ok;
    }

    bool ComparedWith(const SequenceComparisonDesc& desc, const DataFieldSchema& subject, const std::string& where,
                      CompiledAuthoredComparison& out)
    {
        out.Compare = desc.Compare;
        const bool constant = desc.With.Source == SequenceValueSource::Constant;
        const std::optional<DataFieldSchema> with =
            constant ? std::optional(AuthoredComparandOf(subject)) : Produced(desc.With, where, out.With);
        if (!with)
            return false;
        if (const std::string_view refusal = AuthoredComparisonRefusal(subject, desc.Compare, *with); !refusal.empty())
        {
            Report(where, std::string(refusal));
            return false;
        }
        return constant ? Value(desc.With, *with, where, out.With) : Modifiers(desc.With, *with, where, out.With);
    }

    bool NameResult(const SequenceCommandDesc& desc, const VerbDefinition* verb, std::string_view where,
                    CompiledSequenceCommand& out)
    {
        if (std::ranges::find(Results, desc.As, &NamedResult::Name) != Results.end())
        {
            Report(where, std::format("result '{}' is already named by an earlier command", desc.As));
            return false;
        }
        if (verb == nullptr)
            return false;
        if (!verb->Result.has_value())
        {
            Report(where, std::format("'{}' declares no result to name", desc.Verb));
            return false;
        }
        out.Result = static_cast<std::uint32_t>(Results.size());
        Results.push_back(NamedResult{ desc.As, *verb->Result });
        return true;
    }

    void Report(std::string_view where, std::string message)
    {
        Diagnostics.push_back(std::format("{}: {}", where, message));
    }

    const SequencePort* Port(std::string_view name, std::string_view where, std::uint16_t& out)
    {
        const auto found = std::ranges::find(Env.Ports, name, &SequencePort::Name);
        if (found == Env.Ports.end())
        {
            Report(where, std::format("no port '{}'", name));
            return nullptr;
        }
        out = static_cast<std::uint16_t>(found - Env.Ports.begin());
        return &*found;
    }

    bool PortOf(std::string_view name, DataFieldKind kind, std::string_view noun, std::string_view where,
                CompiledAuthoredValue& out)
    {
        out.Source = AuthoredValueSource::Input;
        const SequencePort* port = Port(name, where, out.Input);
        if (port == nullptr)
            return false;
        if (port->Kind != kind)
        {
            Report(where, std::format("port '{}' is not {}", name, noun));
            return false;
        }
        return true;
    }

    bool EntityPort(std::string_view name, std::string_view where, CompiledAuthoredValue& out)
    {
        return PortOf(name, DataFieldKind::Entity, "an entity", where, out);
    }

    bool Tags(const GameplayTagQueryNames& names, std::string_view where, GameplayTagQuery& out)
    {
        if (Env.Bindings.Tags == nullptr)
        {
            Report(where, "this World has no gameplay tags");
            return false;
        }
        std::vector<std::string> missing;
        out = ResolveTagQuery(names, *Env.Bindings.Tags, missing);
        for (const std::string& tag : missing)
            Report(where, std::format("no gameplay tag '{}'", tag));
        return missing.empty();
    }

    const AuthoredQueryDefinition* FindQuery(const std::string& name, std::string_view where,
                                             AuthoredQueryHandle& handle)
    {
        handle = Env.Queries != nullptr ? Env.Queries->Resolve(name) : AuthoredQueryHandle{};
        const AuthoredQueryDefinition* query = handle.Slot.IsValid() ? Env.Queries->Get(handle.Slot) : nullptr;
        if (query == nullptr)
            Report(where, std::format("no query '{}'", name));
        return query;
    }

    bool QueryArguments(const AuthoredQueryDefinition& query, const std::vector<SequenceArgumentDesc>& given,
                        std::string_view where, std::vector<CompiledAuthoredValue>& out)
    {
        if (QueryDepth == kAuthoredQueryDepth)
        {
            Report(where, std::format("queries are asked with each other's answers at most {} deep", kAuthoredQueryDepth));
            return false;
        }
        ++QueryDepth;
        std::vector<std::string_view> names;
        for (const SequenceArgumentDesc& argument : given)
            names.push_back(argument.Key);
        std::vector<std::string_view> undeclared;
        const std::vector<AuthoredArgumentSlot> slots = MatchAuthoredArguments(query.Arguments, names, undeclared);
        for (const std::string_view name : undeclared)
            Report(where, std::format("'{}' takes no argument '{}'", query.Name, name));
        bool ok = undeclared.empty();
        for (const AuthoredArgumentSlot& slot : slots)
        {
            const DataFieldSchema& field = *slot.Field;
            CompiledAuthoredValue value;
            if (slot.Given)
            {
                ok = Value(given[*slot.Given].Value, field, std::format("{} argument '{}'", where, field.Key), value)
                    && ok;
            }
            else
            {
                std::vector<std::string> errors;
                if (!CompileAuthoredDefault(field, where, field.Key, value.Constant, errors))
                    ok = false;
                for (std::string& error : errors)
                    Report(where, std::move(error));
            }
            out.push_back(std::move(value));
        }
        --QueryDepth;
        return ok;
    }

    // A modifier acts on the kind of value it is given.
    bool Modifiers(const SequenceValueDesc& desc, const DataFieldSchema& field, const std::string& where,
                   CompiledAuthoredValue& out)
    {
        if (!desc.Frame.empty())
        {
            if (!IsVector3Field(field))
            {
                Report(where, "only a direction can be given in an entity's frame");
                return false;
            }
            CompiledAuthoredValue frame;
            if (!EntityPort(desc.Frame, where, frame))
                return false;
            out.Frame = frame.Input;
        }
        if (desc.Scale)
        {
            if (field.Kind != DataFieldKind::Float && field.Kind != DataFieldKind::Vector)
            {
                Report(where, "only a number or a vector can be scaled");
                return false;
            }
            out.Scale = static_cast<float>(*desc.Scale);
        }
        return true;
    }

    // Makes `out` the member of `whole` that `desc` names, or all of it, and answers its field.
    // Null, for the caller to report, when there is no such member.
    static const DataFieldSchema* SelectMember(const SequenceValueDesc& desc, const DataFieldSchema& whole,
                                           CompiledAuthoredValue& out)
    {
        const DataFieldSchema& produced = UnwrapDataField(whole);
        if (desc.Member.empty())
            return &produced;
        const auto member = std::ranges::find(produced.Children, desc.Member, &DataFieldSchema::Key);
        if (produced.Kind != DataFieldKind::Record || member == produced.Children.end())
            return nullptr;
        out.Member = static_cast<std::int32_t>(member - produced.Children.begin());
        return &*member;
    }

    std::optional<DataFieldSchema> FromPort(const SequenceValueDesc& desc, const std::string& where,
                                            CompiledAuthoredValue& out)
    {
        out.Source = AuthoredValueSource::Input;
        const SequencePort* port = Port(desc.Name, where, out.Input);
        return port != nullptr ? std::optional(SequencePortField(*port)) : std::nullopt;
    }

    std::optional<DataFieldSchema> FromResult(const SequenceValueDesc& desc, const std::string& where,
                                              CompiledAuthoredValue& out)
    {
        out.Source = AuthoredValueSource::Input;
        const auto named = std::ranges::find(Results, desc.Name, &NamedResult::Name);
        if (named == Results.end())
        {
            Report(where, std::format("no earlier command names a result '{}'", desc.Name));
            return std::nullopt;
        }
        out.Input = static_cast<std::uint16_t>(Env.Ports.size() + static_cast<std::size_t>(named - Results.begin()));
        const DataFieldSchema* produced = SelectMember(desc, named->Field, out);
        if (produced == nullptr)
        {
            Report(where, std::format("result '{}' has no member '{}'", desc.Name, desc.Member));
            return std::nullopt;
        }
        return *produced;
    }

    std::optional<DataFieldSchema> FromQuery(const SequenceValueDesc& desc, const std::string& where,
                                             CompiledAuthoredValue& out)
    {
        out.Source = AuthoredValueSource::Query;
        const AuthoredQueryDefinition* query = FindQuery(desc.Name, where, out.Query);
        if (query == nullptr)
            return std::nullopt;
        const bool asked = QueryArguments(*query, desc.Arguments, where, out.Arguments);
        const DataFieldSchema* produced = SelectMember(desc, query->Result, out);
        if (produced == nullptr)
            Report(where, std::format("'{}' answers no member '{}'", desc.Name, desc.Member));
        return asked && produced != nullptr ? std::optional(*produced) : std::nullopt;
    }

    // Compiles a value that is not a constant, and answers what kind of value it reads.
    std::optional<DataFieldSchema> Produced(const SequenceValueDesc& desc, const std::string& where,
                                            CompiledAuthoredValue& out)
    {
        switch (desc.Source)
        {
        case SequenceValueSource::Port: return FromPort(desc, where, out);
        case SequenceValueSource::Result: return FromResult(desc, where, out);
        case SequenceValueSource::Query: return FromQuery(desc, where, out);
        case SequenceValueSource::Constant: break;
        }
        return std::nullopt;
    }

    static std::string MisfitOf(const SequenceValueDesc& desc)
    {
        switch (desc.Source)
        {
        case SequenceValueSource::Port: return std::format("port '{}' is not the kind this argument takes", desc.Name);
        case SequenceValueSource::Result:
            return std::format("result '{}' is a different kind than this argument takes", desc.Name);
        default: return std::format("'{}' answers a different kind than this argument takes", desc.Name);
        }
    }

    // What a value produces must be what `expected` takes.
    bool Value(const SequenceValueDesc& desc, const DataFieldSchema& expected, const std::string& where,
               CompiledAuthoredValue& out)
    {
        if (!Modifiers(desc, UnwrapDataField(expected), where, out))
            return false;
        if (desc.Source == SequenceValueSource::Constant)
        {
            std::vector<std::string> errors;
            const bool ok = CompileAuthoredConstant(desc.Constant, expected, Env.Bindings, where, out.Constant, errors);
            for (std::string& error : errors)
                Report(where, std::move(error));
            return ok;
        }
        const std::optional<DataFieldSchema> produced = Produced(desc, where, out);
        if (produced && !AuthoredFieldTakes(expected, *produced))
        {
            Report(where, MisfitOf(desc));
            return false;
        }
        return produced.has_value();
    }

    const VerbSequenceEnvironment& Env;
    std::vector<std::string>& Diagnostics;
    std::vector<NamedResult> Results;
    std::vector<CompiledAuthoredCondition> Conditions;
    std::uint32_t QueryDepth = 0;
};
} // namespace

void CompileVerbSequence(const VerbSequenceDesc& desc,
                         const VerbSequenceEnvironment& environment,
                         CompiledVerbSequence& out,
                         std::vector<std::string>& diagnostics)
{
    out = {};
    SequenceCompilation compilation(environment, diagnostics);
    out.Ports = static_cast<std::uint16_t>(environment.Ports.size());
    for (std::size_t i = 0; i < desc.Conditions.size(); ++i)
        out.Required.push_back(compilation.Condition(desc.Conditions[i], std::format("condition {}", i + 1)));
    out.Conditions = compilation.TakeConditions();
    for (std::size_t i = 0; i < desc.Commands.size(); ++i)
        out.Commands.push_back(compilation.Command(desc.Commands[i], i));
    out.Results = compilation.ResultCount();
}
