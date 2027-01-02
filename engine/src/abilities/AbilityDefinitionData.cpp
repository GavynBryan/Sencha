#include <abilities/AbilityDefinitionData.h>

#include <abilities/AbilityBindingNames.h>
#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityPressBuffer.h>
#include <abilities/AbilityValueNames.h>
#include <abilities/AbilityValueShape.h>
#include <authored/AuthoredDataRead.h>
#include <authored/VerbBindingData.h>
#include <core/assets/AssetPath.h>
#include <core/containers/GraphWalk.h>
#include <core/json/JsonWholeNumber.h>
#include <core/metadata/DataSchema.h>
#include <core/metadata/DataSchemaFields.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
    template<typename E>
    using Named = AbilityNamed<E>;

    constexpr std::array<Named<AbilityTimeDomain>, 2> kDomains{ {
        { "actor", AbilityTimeDomain::Actor },
        { "simulation", AbilityTimeDomain::Simulation },
    } };

    constexpr std::array<Named<AbilityTransitionTrigger>, 3> kTriggers{ {
        { "release", AbilityTransitionTrigger::Release },
        { "timeout", AbilityTransitionTrigger::Timeout },
        { "complete", AbilityTransitionTrigger::Complete },
    } };

    constexpr std::array<Named<AbilityCostTarget>, 2> kCostTargets{ {
        { "actor", AbilityCostTarget::Actor },
        { "source", AbilityCostTarget::Source },
    } };

    constexpr std::array<Named<AbilityCooldownStart>, 3> kCooldownStarts{ {
        { "on_start", AbilityCooldownStart::OnStart },
        { "on_commit", AbilityCooldownStart::OnCommit },
        { "on_end", AbilityCooldownStart::OnEnd },
    } };

    constexpr std::array<Named<AbilityPredictionLevel>, 3> kPredictions{ {
        { "none", AbilityPredictionLevel::None },
        { "presentation", AbilityPredictionLevel::Presentation },
        { "simulation", AbilityPredictionLevel::Simulation },
    } };

    // The members an op of each kind may have in a file, a lease's `lease` among them.
    constexpr std::array<std::string_view, 8> kInvokeMembers{
        "key", "op", "when", "verb", "arguments", "targets", "on_fail", "every_pulses",
    };
    constexpr std::array<std::string_view, 6> kQueryMembers{ "key", "op", "when", "query", "arguments", "into" };
    constexpr std::array<std::string_view, 6> kLeaseMembers{ "key", "lease", "when", "arguments", "targets", "scope" };
    constexpr std::array<std::string_view, 5> kSetMembers{ "key", "op", "when", "local", "from" };
    constexpr std::array<std::string_view, 5> kCommitMembers{ "key", "op", "when", "groups", "on_fail" };
    constexpr std::array<std::string_view, 6> kCueMembers{ "key", "op", "when", "cue", "at", "targets" };

    constexpr std::array<Named<AbilityConditionKind>, 14> kConditionKinds{ {
        { "tags", AbilityConditionKind::Tags },
        { "attribute", AbilityConditionKind::Attribute },
        { "local", AbilityConditionKind::Local },
        { "hit", AbilityConditionKind::Hit },
        { "entity", AbilityConditionKind::Entity },
        { "phase_ticks", AbilityConditionKind::PhaseTicks },
        { "pulse", AbilityConditionKind::Pulse },
        { "input", AbilityConditionKind::Input },
        { "query", AbilityConditionKind::Query },
        { "all", AbilityConditionKind::All },
        { "any", AbilityConditionKind::Any },
        { "not", AbilityConditionKind::Not },
        { "target_lost", AbilityConditionKind::TargetLost },
        { "compare", AbilityConditionKind::Compare },
    } };

    std::size_t SlotsOf(AbilityLocalType type)
    {
        return type == AbilityLocalType::Hit || type == AbilityLocalType::Entities ? 2 : 1;
    }

    // One pass over one document. Every reader reports where it was and keeps going,
    // so an author sees every problem at once.
    class Reader
    {
    public:
        Reader(std::vector<AbilityDiagnostic>& diagnostics, std::vector<AssetRef>& dependencies)
            : Out(diagnostics)
            , Dependencies(dependencies)
        {
        }

        void Report(AbilityDiagnosticSeverity severity, std::string code, std::string_view key, std::string path,
                    std::string message)
        {
            Out.push_back({ severity, std::move(code), std::string(key), std::move(path), std::move(message) });
        }

        void Error(std::string code, std::string_view key, std::string path, std::string message)
        {
            Report(AbilityDiagnosticSeverity::Error, std::move(code), key, std::move(path), std::move(message));
        }

        void Warn(std::string code, std::string_view key, std::string path, std::string message)
        {
            Report(AbilityDiagnosticSeverity::Warning, std::move(code), key, std::move(path), std::move(message));
        }

        // Fields an element does not know are mistakes worth naming: a misspelled
        // list would otherwise be silently empty.
        void CheckFields(const JsonValue& object, std::initializer_list<std::string_view> known,
                         std::string_view key, const std::string& path)
        {
            CheckFields(object, std::span(known.begin(), known.size()), key, path);
        }

        void CheckFields(const JsonValue& object, std::span<const std::string_view> known, std::string_view key,
                         const std::string& path)
        {
            if (!object.IsObject())
                return;
            for (const auto& [name, value] : object.AsObject())
                if (std::ranges::find(known, name) == known.end())
                    Error("schema", key, path + "." + name, std::format("'{}' is not a field here", name));
        }

        std::string Text(const JsonValue& object, std::string_view field, std::string_view key,
                         const std::string& path, bool required)
        {
            const JsonValue* value = object.Find(field);
            if (value == nullptr)
            {
                if (required)
                    Error("schema", key, path, std::format("'{}' is required", field));
                return {};
            }
            if (!value->IsString())
            {
                Error("schema", key, path + "." + std::string(field), std::format("'{}' is text", field));
                return {};
            }
            return value->AsString();
        }

        std::string Key(const JsonValue& object, const std::string& path)
        {
            std::string key = Text(object, "key", {}, path, true);
            if (!key.empty() && !IsValidStableKey(key))
                Error("schema", key, path + ".key", std::format("'{}' is not a stable key", key));
            return key;
        }

        std::uint32_t Count(const JsonValue& object, std::string_view field, std::string_view key,
                            const std::string& path, std::uint32_t fallback, std::uint32_t minimum)
        {
            const JsonValue* value = object.Find(field);
            if (value == nullptr)
                return fallback;
            const double number = value->IsNumber() ? value->AsNumber() : -1.0;
            if (!value->IsNumber() || number < minimum || number > 4.0e9
                || number != static_cast<double>(static_cast<std::uint32_t>(number)))
            {
                Error("schema", key, path + "." + std::string(field),
                      std::format("'{}' is a whole number of at least {}", field, minimum));
                return fallback;
            }
            return static_cast<std::uint32_t>(number);
        }

        template<typename E, std::size_t N>
        E Choice(const JsonValue& object, std::string_view field, const std::array<Named<E>, N>& choices,
                 std::string_view key, const std::string& path, E fallback)
        {
            const JsonValue* value = object.Find(field);
            if (value == nullptr)
                return fallback;
            if (value->IsString())
                for (const Named<E>& choice : choices)
                    if (choice.Name == value->AsString())
                        return choice.Value;
            Error("schema", key, path + "." + std::string(field), std::format("'{}' is not a choice of '{}'",
                                                                              value->IsString() ? value->AsString() : "",
                                                                              field));
            return fallback;
        }

        template<typename E, std::size_t N>
        std::optional<E> OptionalChoice(const JsonValue& object, std::string_view field,
                                        const std::array<Named<E>, N>& choices, std::string_view key,
                                        const std::string& path)
        {
            if (object.Find(field) == nullptr)
                return std::nullopt;
            return Choice(object, field, choices, key, path, choices.front().Value);
        }

        std::vector<std::string> Names(const JsonValue& object, std::string_view field, std::string_view key,
                                       const std::string& path)
        {
            std::vector<std::string> names;
            const JsonValue* list = object.Find(field);
            if (list == nullptr)
                return names;
            if (!list->IsArray())
            {
                Error("schema", key, path + "." + std::string(field), std::format("'{}' is a list of names", field));
                return names;
            }
            for (std::size_t i = 0; i < list->AsArray().size(); ++i)
            {
                const JsonValue& name = list->AsArray()[i];
                if (!name.IsString() || name.AsString().empty())
                    Error("schema", key, std::format("{}.{}[{}]", path, field, i), "a name");
                else
                    names.push_back(name.AsString());
            }
            return names;
        }

        AbilityTagQueryDecl TagQuery(const JsonValue& value, std::string_view key, const std::string& path)
        {
            AbilityTagQueryDecl query;
            if (!value.IsObject())
            {
                Error("schema", key, path, "a tag query is { all, any, none }");
                return query;
            }
            CheckFields(value, { "all", "any", "none" }, key, path);
            query.All = Names(value, "all", key, path);
            query.Any = Names(value, "any", key, path);
            query.None = Names(value, "none", key, path);
            return query;
        }

        // A tag condition: a tag query, and the tag parameters the actor must carry
        // ('all_params') and must not ('none_params').
        AbilityTagQueryDecl ConditionTags(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            if (!body.IsObject())
                return TagQuery(body, out.Key, path);
            out.ParameterAll = Names(body, "all_params", out.Key, path);
            out.ParameterNone = Names(body, "none_params", out.Key, path);
            JsonValue names = body;
            std::erase_if(names.AsObject(),
                          [](const auto& member) { return member.first == "all_params" || member.first == "none_params"; });
            return TagQuery(names, out.Key, path);
        }

        bool Value(const JsonValue& value, std::string_view key, const std::string& path, AbilityValueDecl& out)
        {
            if (value.IsNumber() || value.IsBool())
            {
                out.Source = AbilityValueSource::Constant;
                out.Constant.Source = VerbArgumentSource::Literal;
                out.Constant.Literal = value;
                return true;
            }
            if (!value.IsObject())
            {
                Error("schema", key, path, "a value is a number or one of {const}, {tag}, {data}, {asset}, "
                                           "{entity}, {port}, {local}, {param}");
                return false;
            }
            if (const JsonValue* port = value.Find("port"))
            {
                CheckFields(value, { "port" }, key, path);
                out.Source = AbilityValueSource::Port;
                const auto found = std::ranges::find_if(kAbilityPortNames, [&](const auto& p) {
                    return port->IsString() && p.Name == port->AsString();
                });
                if (found == kAbilityPortNames.end())
                {
                    Error("schema", key, path + ".port", "not a port");
                    return false;
                }
                out.Port = found->Value;
                return true;
            }
            if (const JsonValue* parameter = value.Find("param"))
            {
                CheckFields(value, { "param" }, key, path);
                out.Source = AbilityValueSource::Parameter;
                if (!parameter->IsString() || parameter->AsString().empty())
                {
                    Error("schema", key, path + ".param", "a parameter's key");
                    return false;
                }
                out.Parameter = parameter->AsString();
                return true;
            }
            if (const JsonValue* local = value.Find("local"))
            {
                CheckFields(value, { "local", "field" }, key, path);
                out.Source = AbilityValueSource::Local;
                if (!local->IsString() || local->AsString().empty())
                {
                    Error("schema", key, path + ".local", "a local's key");
                    return false;
                }
                out.Local = local->AsString();
                out.Field = Choice(value, "field", kAbilityHitFieldNames, key, path, AbilityHitField::None);
                return true;
            }
            std::string error;
            out.Source = AbilityValueSource::Constant;
            if (!ParseVerbBindingArgument(key, "value", value, out.Constant, Dependencies, error))
            {
                Error("schema", key, path, error);
                return false;
            }
            if (out.Constant.Source == VerbArgumentSource::Input)
            {
                Error("schema", key, path, "an ability's values come from a port or a local, not an input");
                return false;
            }
            return true;
        }

        std::vector<AbilityArgumentDecl> Arguments(const JsonValue& object, std::string_view key,
                                                   const std::string& path)
        {
            std::vector<AbilityArgumentDecl> arguments;
            const JsonValue* list = object.Find("arguments");
            if (list == nullptr)
                return arguments;
            if (!list->IsObject())
            {
                Error("schema", key, path + ".arguments", "arguments are { name: value }");
                return arguments;
            }
            for (const auto& [name, value] : list->AsObject())
            {
                AbilityArgumentDecl argument;
                argument.Name = name;
                if (Value(value, key, path + ".arguments." + name, argument.Value))
                    arguments.push_back(std::move(argument));
            }
            return arguments;
        }

        // A comparison: exactly one of the comparison keys, holding a number or a value.
        void Comparison(const JsonValue& object, AbilityConditionDecl& out, const std::string& path)
        {
            const AuthoredCompareName* chosen = nullptr;
            for (const AuthoredCompareName& compare : kAuthoredCompareNames)
            {
                if (object.Find(compare.Name) == nullptr)
                    continue;
                if (chosen != nullptr)
                    Error("schema", out.Key, path, "one comparison per condition");
                chosen = &compare;
            }
            if (chosen == nullptr)
            {
                Error("schema", out.Key, path, "a comparison: at_least, at_most, above, below, equals or not_equals");
                return;
            }
            out.Compare = chosen->Value;
            (void)Value(*object.Find(chosen->Name), out.Key, path + "." + std::string(chosen->Name), out.Value);
        }

        // `extra` and the comparison keys, and nothing else.
        void CheckComparedFields(const JsonValue& body, std::vector<std::string_view> extra, std::string_view key,
                                 const std::string& path)
        {
            for (const AuthoredCompareName& compare : kAuthoredCompareNames)
                extra.push_back(compare.Name);
            CheckFields(body, extra, key, path);
        }

        void ComparedNumber(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            CheckComparedFields(body, {}, out.Key, path);
            Comparison(body, out, path);
        }

        void ComparedAttribute(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            CheckComparedFields(body, { "name" }, out.Key, path);
            out.Name = Text(body, "name", out.Key, path, true);
            Comparison(body, out, path);
        }

        void ComparedLocal(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            CheckComparedFields(body, { "of" }, out.Key, path);
            out.Subject.Source = AbilityValueSource::Local;
            out.Subject.Local = Text(body, "of", out.Key, path, true);
            Comparison(body, out, path);
        }

        void ComparedValue(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            CheckComparedFields(body, { "of" }, out.Key, path);
            const JsonValue* of = body.Find("of");
            if (of == nullptr)
                Error("schema", out.Key, path, "a comparison names the value it compares ('of')");
            else if (Value(*of, out.Key, path + ".of", out.Subject) && out.Subject.Source == AbilityValueSource::Constant)
                Error("schema", out.Key, path + ".of", "'of' is a port, a local or a parameter; compare it with a constant");
            Comparison(body, out, path);
        }

        void NamedLocal(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            if (!body.IsString() || body.AsString().empty())
            {
                Error("schema", out.Key, path,
                      out.Kind == AbilityConditionKind::Hit ? "a hit condition names a hit local"
                                                            : "a lost target names the local holding it");
                return;
            }
            out.Subject.Source = AbilityValueSource::Local;
            out.Subject.Local = body.AsString();
        }

        void EntityCondition(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            CheckFields(body, { "of", "has", "tags" }, out.Key, path);
            if (const JsonValue* of = body.Find("of"))
                (void)Value(*of, out.Key, path + ".of", out.Subject);
            else
                Error("schema", out.Key, path, "an entity condition names the entity it checks ('of')");
            out.Components = Names(body, "has", out.Key, path);
            if (const JsonValue* tags = body.Find("tags"))
                out.Tags = TagQuery(*tags, out.Key, path + ".tags");
        }

        void InputCondition(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            if (!body.IsString() || (body.AsString() != "held" && body.AsString() != "not_held"))
                Error("schema", out.Key, path, "an input condition is 'held' or 'not_held'");
            else
                out.Held = body.AsString() == "held";
        }

        void QueryCondition(const JsonValue& body, AbilityConditionDecl& out, const std::string& path)
        {
            CheckComparedFields(body, { "name", "arguments" }, out.Key, path);
            out.Name = Text(body, "name", out.Key, path, true);
            out.Arguments = Arguments(body, out.Key, path);
            const bool compared = std::ranges::any_of(kAuthoredCompareNames, [&](const AuthoredCompareName& compare) {
                return body.Find(compare.Name) != nullptr;
            });
            if (compared)
                Comparison(body, out, path);
        }

        void Child(const JsonValue& body, const std::string& path, std::size_t depth, AbilityConditionDecl& out)
        {
            AbilityConditionDecl child;
            if (Condition(body, path, depth, child))
                out.Children.push_back(std::move(child));
        }

        void Group(const JsonValue& body, AbilityConditionDecl& out, const std::string& path, std::size_t depth)
        {
            if (depth + 1 >= kAbilityConditionDepth)
                Error("capacity", out.Key, path, std::format("conditions nest at most {} deep", kAbilityConditionDepth));
            else if (out.Kind == AbilityConditionKind::Not)
                Child(body, path, depth + 1, out);
            else if (!body.IsArray() || body.AsArray().empty())
                Error("schema", out.Key, path, "a list of conditions");
            else
                for (std::size_t i = 0; i < body.AsArray().size(); ++i)
                    Child(body.AsArray()[i], std::format("{}[{}]", path, i), depth + 1, out);
        }

        const Named<AbilityConditionKind>* ConditionKindOf(const JsonValue& value, std::string_view key,
                                                           const std::string& path)
        {
            const Named<AbilityConditionKind>* kind = nullptr;
            for (const auto& candidate : kConditionKinds)
            {
                if (value.Find(candidate.Name) == nullptr)
                    continue;
                if (kind != nullptr)
                    Error("schema", key, path, "a condition has exactly one kind");
                kind = &candidate;
            }
            if (kind == nullptr)
                Error("schema", key, path, "a condition names its kind: tags, attribute, local, hit, entity, "
                                           "phase_ticks, pulse, input, query, compare, target_lost, all, any or not");
            return kind;
        }

        bool Condition(const JsonValue& value, const std::string& path, std::size_t depth, AbilityConditionDecl& out)
        {
            if (!value.IsObject())
            {
                Error("schema", {}, path, "a condition is an object with a key and one kind");
                return false;
            }
            out.Path = path;
            out.Key = Key(value, path);
            const Named<AbilityConditionKind>* kind = ConditionKindOf(value, out.Key, path);
            if (kind == nullptr)
                return false;
            CheckFields(value, { "key", kind->Name }, out.Key, path);
            out.Kind = kind->Value;
            const JsonValue& body = *value.Find(kind->Name);
            const std::string bodyPath = path + "." + std::string(kind->Name);
            switch (out.Kind)
            {
            case AbilityConditionKind::Tags: out.Tags = ConditionTags(body, out, bodyPath); break;
            case AbilityConditionKind::Attribute: ComparedAttribute(body, out, bodyPath); break;
            case AbilityConditionKind::Local: ComparedLocal(body, out, bodyPath); break;
            case AbilityConditionKind::Hit:
            case AbilityConditionKind::TargetLost: NamedLocal(body, out, bodyPath); break;
            case AbilityConditionKind::Entity: EntityCondition(body, out, bodyPath); break;
            case AbilityConditionKind::PhaseTicks:
            case AbilityConditionKind::Pulse: ComparedNumber(body, out, bodyPath); break;
            case AbilityConditionKind::Input: InputCondition(body, out, bodyPath); break;
            case AbilityConditionKind::Query: QueryCondition(body, out, bodyPath); break;
            case AbilityConditionKind::Compare: ComparedValue(body, out, bodyPath); break;
            case AbilityConditionKind::All:
            case AbilityConditionKind::Any:
            case AbilityConditionKind::Not: Group(body, out, bodyPath, depth); break;
            }
            return true;
        }

        std::vector<AbilityConditionDecl> Conditions(const JsonValue& object, std::string_view field,
                                                     const std::string& path)
        {
            std::vector<AbilityConditionDecl> conditions;
            const JsonValue* list = object.Find(field);
            if (list == nullptr)
                return conditions;
            const std::string listPath = path + "." + std::string(field);
            if (!list->IsArray())
            {
                Error("schema", {}, listPath, "a list of conditions");
                return conditions;
            }
            for (std::size_t i = 0; i < list->AsArray().size(); ++i)
            {
                AbilityConditionDecl condition;
                if (Condition(list->AsArray()[i], std::format("{}[{}]", listPath, i), 0, condition))
                    conditions.push_back(std::move(condition));
            }
            return conditions;
        }

        std::optional<AbilityConditionDecl> When(const JsonValue& object, const std::string& path)
        {
            const JsonValue* when = object.Find("when");
            if (when == nullptr)
                return std::nullopt;
            AbilityConditionDecl condition;
            if (!Condition(*when, path + ".when", 0, condition))
                return std::nullopt;
            return condition;
        }

        bool Op(const JsonValue& value, const std::string& path, AbilityOpDecl& out)
        {
            if (!value.IsObject())
            {
                Error("schema", {}, path, "an op is an object");
                return false;
            }
            out.Path = path;
            out.Key = Key(value, path);
            out.When = When(value, path);
            if (AbilityOpKindOf(value) == AbilityOpKind::Lease)
            {
                out.Kind = AbilityOpKind::Lease;
                CheckFields(value, AbilityOpMembers(out.Kind), out.Key, path);
                out.Operation = Text(value, "lease", out.Key, path, true);
                out.Arguments = Arguments(value, out.Key, path);
                out.Targets = Text(value, "targets", out.Key, path, false);
                if (const std::string scope = Text(value, "scope", out.Key, path, false); scope == "activation")
                    out.ForActivation = true;
                else if (!scope.empty() && scope != "phase")
                    Error("schema", out.Key, path, "a hold's scope is 'phase' or 'activation'");
                return true;
            }
            out.Kind = Choice(value, "op", kAbilityOpKindNames, out.Key, path, AbilityOpKind::Invoke);
            if (value.Find("op") == nullptr)
                Error("schema", out.Key, path, "an op names its kind ('op') or the lease it holds ('lease')");
            CheckFields(value, AbilityOpMembers(out.Kind), out.Key, path);
            switch (out.Kind)
            {
            case AbilityOpKind::Invoke:
                out.Operation = Text(value, "verb", out.Key, path, true);
                out.Arguments = Arguments(value, out.Key, path);
                out.Targets = Text(value, "targets", out.Key, path, false);
                out.OnFail = OnFail(value, out.Key, path);
                out.EveryPulses = Count(value, "every_pulses", out.Key, path, 1, 1);
                break;
            case AbilityOpKind::Query:
                out.Operation = Text(value, "query", out.Key, path, true);
                out.Arguments = Arguments(value, out.Key, path);
                out.Local = Text(value, "into", out.Key, path, true);
                break;
            case AbilityOpKind::Set:
                out.Local = Text(value, "local", out.Key, path, true);
                if (const JsonValue* from = value.Find("from"))
                    (void)Value(*from, out.Key, path + ".from", out.From);
                else
                    Error("schema", out.Key, path, "'from' is required");
                break;
            case AbilityOpKind::Commit:
            {
                out.Groups = Names(value, "groups", out.Key, path);
                if (out.Groups.empty())
                    Error("schema", out.Key, path, "a commit names the cost groups it pays");
                out.OnFail = OnFail(value, out.Key, path);
                break;
            }
            case AbilityOpKind::Cue:
                out.Cue = Text(value, "cue", out.Key, path, true);
                out.Targets = Text(value, "targets", out.Key, path, false);
                if (const JsonValue* at = value.Find("at"))
                {
                    AbilityValueDecl where;
                    if (Value(*at, out.Key, path + ".at", where))
                        out.At = std::move(where);
                }
                break;
            case AbilityOpKind::Lease:
                break;
            }
            return true;
        }

        std::optional<AbilityOnFail> OnFail(const JsonValue& value, std::string_view key, const std::string& path)
        {
            const std::string onFail = Text(value, "on_fail", key, path, false);
            if (onFail == "end")
                return AbilityOnFail::End;
            if (onFail == "continue")
                return AbilityOnFail::Continue;
            if (!onFail.empty())
                Error("schema", key, path + ".on_fail", "'end' or 'continue'");
            return std::nullopt;
        }

        std::vector<AbilityOpDecl> Ops(const JsonValue& object, std::string_view field, const std::string& path)
        {
            std::vector<AbilityOpDecl> ops;
            const JsonValue* list = object.Find(field);
            if (list == nullptr)
                return ops;
            const std::string listPath = path + "." + std::string(field);
            if (!list->IsArray())
            {
                Error("schema", {}, listPath, "a list of ops");
                return ops;
            }
            for (std::size_t i = 0; i < list->AsArray().size(); ++i)
            {
                AbilityOpDecl op;
                if (Op(list->AsArray()[i], std::format("{}[{}]", listPath, i), op))
                    ops.push_back(std::move(op));
            }
            return ops;
        }

        AbilityPhaseDecl Phase(const JsonValue& value, const std::string& path)
        {
            AbilityPhaseDecl phase;
            phase.Path = path;
            if (!value.IsObject())
            {
                Error("schema", {}, path, "a phase is an object");
                return phase;
            }
            phase.Key = Key(value, path);
            CheckFields(value, { "key", "name", "timing", "enter", "while", "hold", "exit", "present", "continue", "then" },
                        phase.Key, path);
            phase.Name = Text(value, "name", phase.Key, path, false);
            if (const JsonValue* timing = value.Find("timing"))
            {
                const std::string timingPath = path + ".timing";
                CheckFields(*timing, { "domain", "progress_ticks" }, phase.Key, timingPath);
                phase.Domain = Choice(*timing, "domain", kDomains, phase.Key, timingPath, AbilityTimeDomain::Actor);
                phase.ProgressTicks = Count(*timing, "progress_ticks", phase.Key, timingPath, 0, 1);
            }
            phase.Enter = Ops(value, "enter", path);
            if (const JsonValue* pulse = value.Find("while"))
            {
                const std::string pulsePath = path + ".while";
                CheckFields(*pulse, { "every", "first", "ops" }, phase.Key, pulsePath);
                AbilityPulseDecl declared;
                declared.Every = Count(*pulse, "every", phase.Key, pulsePath, 1, 1);
                const std::string first = Text(*pulse, "first", phase.Key, pulsePath, false);
                if (!first.empty() && first != "on_entry" && first != "after_interval")
                    Error("schema", phase.Key, pulsePath + ".first", "'on_entry' or 'after_interval'");
                declared.FirstOnEntry = first != "after_interval";
                declared.Ops = Ops(*pulse, "ops", pulsePath);
                phase.While = std::move(declared);
            }
            phase.Hold = Ops(value, "hold", path);
            phase.Exit = Ops(value, "exit", path);
            if (const JsonValue* present = value.Find("present"); present != nullptr && present->IsArray())
            {
                for (std::size_t i = 0; i < present->AsArray().size(); ++i)
                {
                    const JsonValue& entry = present->AsArray()[i];
                    const std::string entryPath = std::format("{}.present[{}]", path, i);
                    AbilityPresentDecl declared;
                    declared.Key = Key(entry, entryPath);
                    CheckFields(entry, { "key", "cue" }, declared.Key, entryPath);
                    declared.Cue = Text(entry, "cue", declared.Key, entryPath, true);
                    phase.Present.push_back(std::move(declared));
                }
            }
            phase.Continue = Conditions(value, "continue", path);
            if (const JsonValue* then = value.Find("then"); then != nullptr && then->IsArray())
            {
                for (std::size_t i = 0; i < then->AsArray().size(); ++i)
                {
                    const JsonValue& entry = then->AsArray()[i];
                    const std::string entryPath = std::format("{}.then[{}]", path, i);
                    AbilityTransitionDecl transition;
                    transition.Path = entryPath;
                    transition.Key = Key(entry, entryPath);
                    CheckFields(entry, { "key", "on", "ticks", "when", "to" }, transition.Key, entryPath);
                    transition.Trigger = Choice(entry, "on", kTriggers, transition.Key, entryPath,
                                                AbilityTransitionTrigger::Immediate);
                    transition.Ticks = Count(entry, "ticks", transition.Key, entryPath, 0, 1);
                    if (transition.Trigger == AbilityTransitionTrigger::Timeout && transition.Ticks == 0)
                        Error("schema", transition.Key, entryPath, "a timeout waits at least one tick ('ticks')");
                    transition.When = When(entry, entryPath);
                    transition.To = Text(entry, "to", transition.Key, entryPath, true);
                    if (transition.To == "end")
                        transition.To.clear();
                    phase.Then.push_back(std::move(transition));
                }
            }
            return phase;
        }

        AbilityBindingDecl Binding(const JsonValue& value, const std::string& path)
        {
            AbilityBindingDecl binding;
            CheckFields(value, { "action", "policy", "priority", "consume", "when_blocked", "context", "on_interrupt",
                                 "buffer_ticks" },
                        {}, path);
            if (const JsonValue* action = value.Find("action"))
            {
                if (action->IsString() && !action->AsString().empty())
                    binding.Action = action->AsString();
                else
                    Error("schema", {}, path + ".action", "an input action's name");
            }
            binding.Policy = OptionalChoice(value, "policy", kAbilityInputPolicyNames, {}, path);
            if (const JsonValue* priority = value.Find("priority"))
            {
                if (const std::optional<std::int32_t> whole = JsonWholeNumber<std::int32_t>(*priority))
                    binding.Priority = *whole;
                else
                    Error("schema", {}, path + ".priority", "a whole number");
            }
            binding.Consume = OptionalChoice(value, "consume", kAbilityConsumeNames, {}, path);
            binding.WhenBlocked = OptionalChoice(value, "when_blocked", kAbilityWhenBlockedNames, {}, path);
            if (const JsonValue* context = value.Find("context"))
                binding.Context = TagQuery(*context, {}, path + ".context");
            binding.OnInterrupt = OptionalChoice(value, "on_interrupt", kAbilityInterruptNames, {}, path);
            if (const JsonValue* buffer = value.Find("buffer_ticks"))
            {
                const std::optional<std::uint16_t> whole = JsonWholeNumber<std::uint16_t>(*buffer);
                if (!whole || *whole > kAbilityBufferTicksMost)
                    Error("schema", {}, path + ".buffer_ticks", std::format("a whole number, 0 to {}", kAbilityBufferTicksMost));
                else if (*whole > 0 && binding.Consume == AbilityConsume::Observe)
                    Error("schema", {}, path + ".buffer_ticks", "only an exclusive binding waits: an observer hears every press at once");
                else
                    binding.BufferTicks = *whole;
            }
            return binding;
        }

        std::string DataReference(const JsonValue& value, std::string_view key, const std::string& path)
        {
            const JsonValue* data = value.IsObject() ? value.Find("data") : nullptr;
            if (data == nullptr || !data->IsString() || !data->AsString().starts_with(kAssetPathPrefix))
            {
                Error("schema", key, path, "a reference is { \"data\": \"asset://...\" }");
                return {};
            }
            Dependencies.push_back(AssetRef{ .Type = AssetType::Data, .Path = data->AsString() });
            return data->AsString();
        }

        std::vector<AuthoredParameterValue> GrantParameters(const JsonValue& list, std::string_view key,
                                                            const std::string& path)
        {
            std::vector<AuthoredParameterValue> parameters;
            std::string problem;
            if (!CheckAndReadAuthoredData(list, parameters, problem, "parameters"))
                Error("schema", key, path, std::move(problem));
            return parameters;
        }

        // Read one at a time, so an error is reported against its own parameter.
        std::vector<AuthoredParameter> Parameters(const JsonValue& data)
        {
            std::vector<AuthoredParameter> parameters;
            const JsonValue* list = data.Find("parameters");
            if (list == nullptr || !list->IsArray())
                return parameters;
            for (const JsonValue& entry : list->AsArray())
            {
                const std::string path = AbilityParameterPath(parameters.size());
                AuthoredParameter parameter;
                std::string problem;
                if (!CheckAndReadAuthoredData(entry, parameter, problem, "parameter"))
                {
                    const JsonValue* key = entry.Find("key");
                    parameter.Key = key != nullptr && key->IsString() ? key->AsString() : std::string{};
                    Error("schema", parameter.Key, path, std::move(problem));
                }
                parameters.push_back(std::move(parameter));
            }
            if (parameters.size() > kAbilityParameterCapacity)
                Error("capacity", {}, "$.data.parameters",
                      std::format("an ability declares at most {} parameters", kAbilityParameterCapacity));
            return parameters;
        }

        void GrantEntries(const JsonValue& list, const std::string& path, std::vector<AbilityGrantDeclaration>& out)
        {
            if (!list.IsArray())
            {
                Error("schema", {}, path, "a list of grant entries");
                return;
            }
            std::unordered_set<std::string> keys;
            for (std::size_t i = 0; i < list.AsArray().size(); ++i)
            {
                const JsonValue& entry = list.AsArray()[i];
                const std::string entryPath = std::format("{}[{}]", path, i);
                AbilityGrantDeclaration grant;
                grant.Key = Key(entry, entryPath);
                CheckFields(entry, { "key", "ability", "binding", "parameters" }, grant.Key, entryPath);
                if (!grant.Key.empty() && !keys.insert(grant.Key).second)
                    Error("key_duplicate", grant.Key, entryPath, std::format("two grants share the key '{}'", grant.Key));
                if (const JsonValue* ability = entry.Find("ability"))
                    grant.Ability = DataReference(*ability, grant.Key, entryPath + ".ability");
                else
                    Error("schema", grant.Key, entryPath, "'ability' is required");
                if (const JsonValue* binding = entry.Find("binding"))
                    grant.Override = Binding(*binding, entryPath + ".binding");
                if (const JsonValue* parameters = entry.Find("parameters"))
                    grant.Parameters = GrantParameters(*parameters, grant.Key, entryPath + ".parameters");
                out.push_back(std::move(grant));
            }
        }

        void Root(const JsonValue& data, AbilityDeclaration& out)
        {
            const std::string root = "$.data";
            CheckFields(data,
                        { "display", "input_default", "activation", "continuation", "cancel_on", "owned_tags",
                          "cancel_tags", "instances", "locals", "parameters", "costs", "cooldown", "phases",
                          "prediction", "lifetime" },
                        {}, root);
            if (const JsonValue* display = data.Find("display"))
            {
                CheckFields(*display, { "name", "category" }, {}, root + ".display");
                out.DisplayName = Text(*display, "name", {}, root + ".display", false);
                out.Category = Text(*display, "category", {}, root + ".display", false);
            }
            if (const JsonValue* input = data.Find("input_default"))
                out.InputDefault = Binding(*input, root + ".input_default");
            out.Activation = Conditions(data, "activation", root);
            out.Continuation = Conditions(data, "continuation", root);
            out.CancelOn = Conditions(data, "cancel_on", root);
            out.OwnedTags = Names(data, "owned_tags", {}, root);
            if (out.OwnedTags.size() > kAbilityOwnedTagCapacity)
                Error("capacity", {}, root + ".owned_tags",
                      std::format("an ability owns at most {} tags", kAbilityOwnedTagCapacity));
            out.CancelTags = Names(data, "cancel_tags", {}, root);
            const std::uint32_t instances = Count(data, "instances", {}, root, 1, 1);
            if (instances > kAbilityLiveRecordCapacity)
                Error("capacity", {}, root + ".instances",
                      std::format("at most {} instances run at once", kAbilityLiveRecordCapacity));
            out.Instances = static_cast<std::uint8_t>(std::min<std::uint32_t>(instances, kAbilityLiveRecordCapacity));

            if (const JsonValue* locals = data.Find("locals"); locals != nullptr && locals->IsArray())
            {
                for (std::size_t i = 0; i < locals->AsArray().size(); ++i)
                {
                    const JsonValue& entry = locals->AsArray()[i];
                    const std::string path = std::format("{}.locals[{}]", root, i);
                    AbilityLocalDecl local;
                    local.Path = path;
                    local.Key = Key(entry, path);
                    CheckFields(entry, { "key", "name", "type" }, local.Key, path);
                    local.Name = Text(entry, "name", local.Key, path, false);
                    local.Type = Choice(entry, "type", kAbilityLocalTypeNames, local.Key, path, AbilityLocalType::Float);
                    if (entry.Find("type") == nullptr)
                        Error("schema", local.Key, path, "'type' is required");
                    out.Locals.push_back(std::move(local));
                }
            }

            out.Parameters = Parameters(data);

            if (const JsonValue* costs = data.Find("costs"); costs != nullptr && costs->IsArray())
            {
                for (std::size_t i = 0; i < costs->AsArray().size(); ++i)
                {
                    const JsonValue& entry = costs->AsArray()[i];
                    const std::string path = std::format("{}.costs[{}]", root, i);
                    AbilityCostGroupDecl group;
                    group.Path = path;
                    group.Key = Key(entry, path);
                    CheckFields(entry, { "key", "name", "when", "repeat", "target", "effects", "resources" }, group.Key, path);
                    group.Name = Text(entry, "name", group.Key, path, false);
                    group.Timing =
                        Choice(entry, "when", kAbilityCostTimingNames, group.Key, path, AbilityCostGroupDecl{}.Timing);
                    group.Repeat =
                        Choice(entry, "repeat", kAbilityCostRepeatNames, group.Key, path, AbilityCostGroupDecl{}.Repeat);
                    group.Target = Choice(entry, "target", kCostTargets, group.Key, path, AbilityCostTarget::Actor);
                    if (const JsonValue* resources = entry.Find("resources"); resources != nullptr && resources->IsArray())
                        for (std::size_t r = 0; r < resources->AsArray().size(); ++r)
                        {
                            const JsonValue& held = resources->AsArray()[r];
                            AbilityCostResourceDecl resource;
                            resource.Path = std::format("{}.resources[{}]", path, r);
                            resource.Key = Key(held, resource.Path);
                            CheckFields(held, { "key", "provider", "arguments" }, resource.Key, resource.Path);
                            resource.Provider = Text(held, "provider", resource.Key, resource.Path, true);
                            resource.Arguments = Arguments(held, resource.Key, resource.Path);
                            group.Resources.push_back(std::move(resource));
                        }
                    if (const JsonValue* effects = entry.Find("effects"); effects != nullptr && effects->IsArray())
                        for (std::size_t e = 0; e < effects->AsArray().size(); ++e)
                            if (std::string effect = DataReference(effects->AsArray()[e], group.Key,
                                                                   std::format("{}.effects[{}]", path, e));
                                !effect.empty())
                                group.Effects.push_back(std::move(effect));
                    if (group.Effects.empty() && group.Resources.empty())
                        Error("schema", group.Key, path, "a cost group names the effects or resources it pays");
                    out.Costs.push_back(std::move(group));
                }
            }

            if (const JsonValue* cooldown = data.Find("cooldown"))
            {
                const std::string path = root + ".cooldown";
                CheckFields(*cooldown, { "effect", "start", "group" }, {}, path);
                AbilityCooldownDecl declared;
                if (const JsonValue* effect = cooldown->Find("effect"))
                    declared.Effect = DataReference(*effect, {}, path + ".effect");
                else
                    Error("schema", {}, path, "'effect' is required");
                declared.Start = Choice(*cooldown, "start", kCooldownStarts, {}, path, AbilityCooldownStart::OnStart);
                declared.Group = Text(*cooldown, "group", {}, path, declared.Start == AbilityCooldownStart::OnCommit);
                out.Cooldown = std::move(declared);
            }

            if (const JsonValue* phases = data.Find("phases"); phases != nullptr && phases->IsArray())
                for (std::size_t i = 0; i < phases->AsArray().size(); ++i)
                    out.Phases.push_back(Phase(phases->AsArray()[i], std::format("{}.phases[{}]", root, i)));
            if (out.Phases.empty())
                Error("schema", {}, root + ".phases", "an ability has at least one phase");

            out.Prediction = Choice(data, "prediction", kPredictions, {}, root, AbilityPredictionLevel::Presentation);
            if (const JsonValue* lifetime = data.Find("lifetime"))
            {
                CheckFields(*lifetime, { "on_reload" }, {}, root + ".lifetime");
                const std::string onReload = Text(*lifetime, "on_reload", {}, root + ".lifetime", false);
                if (!onReload.empty() && onReload != "cancel" && onReload != "keep")
                    Error("schema", {}, root + ".lifetime.on_reload", "'cancel' or 'keep'");
                out.CancelOnReload = onReload != "keep";
            }
        }

    private:
        std::vector<AbilityDiagnostic>& Out;
        std::vector<AssetRef>& Dependencies;
    };

    // The checks that read the whole declaration: references between elements and
    // the shape of the phase graph.
    class Checker
    {
    public:
        Checker(const AbilityDeclaration& declaration, Reader& reader)
            : Declared(declaration)
            , Report(reader)
        {
        }

        void Run()
        {
            Keys();
            Locals();
            Costs();
            for (const AbilityConditionDecl& condition : Declared.Activation)
                CheckCondition(condition, nullptr);
            for (const AbilityConditionDecl& condition : Declared.Continuation)
                CheckCondition(condition, nullptr);
            for (const AbilityConditionDecl& condition : Declared.CancelOn)
                CheckCondition(condition, nullptr);
            Phases();
            CheckEveryPhaseIsReached();
            CheckNoLoopWithinATick();
        }

    private:
        void Unique(std::unordered_set<std::string>& seen, const std::string& key, const std::string& path,
                    std::string_view kind)
        {
            if (!key.empty() && !seen.insert(key).second)
                Report.Error("key_duplicate", key, path, std::format("two {} share the key '{}'", kind, key));
        }

        void ConditionKeys(const AbilityConditionDecl& condition)
        {
            Unique(ConditionSeen, condition.Key, condition.Path, "conditions");
            for (const AbilityConditionDecl& child : condition.Children)
                ConditionKeys(child);
        }

        void OpKeys(const std::vector<AbilityOpDecl>& ops)
        {
            for (const AbilityOpDecl& op : ops)
            {
                Unique(OpSeen, op.Key, op.Path, "ops");
                if (op.When)
                    ConditionKeys(*op.When);
            }
        }

        void Keys()
        {
            std::unordered_set<std::string> phases, transitions, locals, groups, presents;
            for (const auto* list : { &Declared.Activation, &Declared.Continuation, &Declared.CancelOn })
                for (const AbilityConditionDecl& condition : *list)
                    ConditionKeys(condition);
            for (const AbilityLocalDecl& local : Declared.Locals)
                Unique(locals, local.Key, local.Path, "locals");
            std::unordered_set<std::string> parameters;
            for (std::size_t i = 0; i < Declared.Parameters.size(); ++i)
                Unique(parameters, Declared.Parameters[i].Key, AbilityParameterPath(i), "parameters");
            for (const AbilityCostGroupDecl& group : Declared.Costs)
                Unique(groups, group.Key, group.Path, "cost groups");
            for (const AbilityPhaseDecl& phase : Declared.Phases)
            {
                Unique(phases, phase.Key, phase.Path, "phases");
                OpKeys(phase.Enter);
                if (phase.While)
                    OpKeys(phase.While->Ops);
                OpKeys(phase.Hold);
                OpKeys(phase.Exit);
                for (const AbilityPresentDecl& present : phase.Present)
                    Unique(presents, present.Key, phase.Path, "presentations");
                for (const AbilityConditionDecl& condition : phase.Continue)
                    ConditionKeys(condition);
                for (const AbilityTransitionDecl& transition : phase.Then)
                {
                    Unique(transitions, transition.Key, transition.Path, "transitions");
                    if (transition.When)
                        ConditionKeys(*transition.When);
                }
            }
        }

        void Locals()
        {
            std::size_t slots = 0;
            std::size_t lists = 0;
            for (const AbilityLocalDecl& local : Declared.Locals)
            {
                slots += SlotsOf(local.Type);
                lists += local.Type == AbilityLocalType::Entities ? 1 : 0;
                LocalTypes.emplace(local.Key, local.Type);
            }
            if (slots > kAbilityLocalSlotCapacity)
                Report.Error("capacity", {}, "$.data.locals",
                             std::format("{} local slots declared; limit {} (a hit or an entity list takes two)", slots,
                                         kAbilityLocalSlotCapacity));
            if (lists > 1)
                Report.Error("capacity", {}, "$.data.locals", "one entities local per ability");
        }

        void Costs()
        {
            if (Declared.Costs.size() > kAbilityCostGroupCapacity)
                Report.Error("capacity", {}, "$.data.costs",
                             std::format("{} cost groups declared; limit {}", Declared.Costs.size(),
                                         kAbilityCostGroupCapacity));
            std::unordered_set<std::string> resources;
            for (const AbilityCostGroupDecl& group : Declared.Costs)
            {
                Groups.emplace(group.Key, &group);
                for (const AbilityCostResourceDecl& resource : group.Resources)
                {
                    Unique(resources, resource.Key, resource.Path, "cost resources");
                    for (const AbilityArgumentDecl& argument : resource.Arguments)
                        CheckGiven(argument.Value, resource.Key, resource.Path + ".arguments." + argument.Name, nullptr,
                                   "an argument");
                }
            }
            if (Declared.Cooldown && Declared.Cooldown->Start == AbilityCooldownStart::OnCommit)
            {
                const auto found = Groups.find(Declared.Cooldown->Group);
                if (found == Groups.end())
                    Report.Error("group_unknown", Declared.Cooldown->Group, "$.data.cooldown.group",
                                 std::format("no cost group '{}'", Declared.Cooldown->Group));
                else if (found->second->Timing != AbilityCostTiming::Commit)
                    Report.Error("cost_shape", found->first, "$.data.cooldown.group",
                                 "a cooldown that starts on a commit names a group paid by a commit");
            }
        }

        const AbilityLocalType* TypeOf(const std::string& local) const
        {
            const auto found = LocalTypes.find(local);
            return found != LocalTypes.end() ? &found->second : nullptr;
        }

        // Whether the value is an entity that may be stale or absent when read.
        static bool IsEntityFromLocal(const AbilityValueDecl& value, const AbilityLocalType* type)
        {
            if (value.Source == AbilityValueSource::Port)
                return value.Port == AbilityPort::Target || value.Port == AbilityPort::Source;
            if (value.Source != AbilityValueSource::Local || type == nullptr)
                return false;
            return *type == AbilityLocalType::Entity
                || (*type == AbilityLocalType::Hit && value.Field == AbilityHitField::Entity);
        }

        static bool SameSource(const AbilityValueDecl& a, const AbilityValueDecl& b)
        {
            return a.Source == b.Source && a.Port == b.Port && a.Local == b.Local && a.Field == b.Field;
        }

        // A guard counts when it is the op's condition or one of a top-level `all`'s.
        static bool Guards(const std::optional<AbilityConditionDecl>& when,
                           const std::function<bool(const AbilityConditionDecl&)>& matches)
        {
            if (!when)
                return false;
            if (matches(*when))
                return true;
            if (when->Kind != AbilityConditionKind::All)
                return false;
            return std::ranges::any_of(when->Children, matches);
        }

        // Whether what a value names is there, and of a kind it can be read as.
        bool CheckReadable(const AbilityValueDecl& value, const std::string& key, const std::string& path,
                           const AbilityOpDecl* op)
        {
            if (value.Source == AbilityValueSource::Port && value.Port == AbilityPort::Target
                && (op == nullptr || op->Targets.empty()))
                Report.Error("port_unknown", key, path, "'target' is only a port of an op with 'targets'");
            if (value.Source == AbilityValueSource::Parameter
                && std::ranges::find(Declared.Parameters, value.Parameter, &AuthoredParameter::Key)
                       == Declared.Parameters.end())
                Report.Error("param_unknown", key, path, std::format("no parameter '{}'", value.Parameter));
            if (value.Source != AbilityValueSource::Local)
                return true;
            const AbilityLocalType* type = TypeOf(value.Local);
            if (type == nullptr)
            {
                Report.Error("local_unknown", key, path, std::format("no local '{}'", value.Local));
                return false;
            }
            if (value.Field != AbilityHitField::None && *type != AbilityLocalType::Hit)
                Report.Error("local_type", key, path, std::format("'{}' is not a hit, so it has no fields", value.Local));
            if (*type == AbilityLocalType::Entities)
                Report.Error("local_type", key, path,
                             std::format("'{}' is an entity list, which an op reaches through 'targets'", value.Local));
            return true;
        }

        // An op acts on what it is given, so a value that may be missing is guarded by its condition.
        void CheckGiven(const AbilityValueDecl& value, const std::string& key, const std::string& path,
                        const AbilityOpDecl* op, std::string_view role)
        {
            if (!CheckReadable(value, key, path, op) || op == nullptr || value.Source != AbilityValueSource::Local)
                return;
            const AbilityLocalType* type = TypeOf(value.Local);
            if (*type == AbilityLocalType::Hit && value.Field != AbilityHitField::Entity)
            {
                const bool guarded = Guards(op->When, [&](const AbilityConditionDecl& condition) {
                    return condition.Kind == AbilityConditionKind::Hit && condition.Subject.Local == value.Local;
                });
                if (!guarded)
                    Report.Error("unguarded_maybe_empty", key, path,
                                 std::format("{} comes from '{}', which may not have struck anything; add "
                                             "'when: hit {}'",
                                             role, value.Local, value.Local));
            }
            if (IsEntityFromLocal(value, type))
            {
                const bool guarded = Guards(op->When, [&](const AbilityConditionDecl& condition) {
                    return condition.Kind == AbilityConditionKind::Entity && SameSource(condition.Subject, value);
                });
                if (!guarded)
                    Report.Error("unguarded_recipient", key, path,
                                 std::format("{} may name an entity that is gone; add an 'entity' guard on it", role));
            }
        }

        // all_params and none_params name tag parameters the ability declares.
        void CheckTagParameters(const AbilityConditionDecl& condition)
        {
            for (const auto* names : { &condition.ParameterAll, &condition.ParameterNone })
                for (const std::string& name : *names)
                {
                    const auto found = std::ranges::find(Declared.Parameters, name, &AuthoredParameter::Key);
                    if (found == Declared.Parameters.end())
                        Report.Error("param_unknown", condition.Key, condition.Path,
                                     std::format("no parameter '{}'", name));
                    else if (found->Type != AuthoredParameterType::Tag)
                        Report.Error("param_type", condition.Key, condition.Path,
                                     std::format("'{}' is not a tag parameter", name));
                }
        }

        // A local, hit or target-lost condition reads a local of the kind it compares.
        void CheckLocalSubject(const AbilityConditionDecl& condition)
        {
            const AbilityLocalType* type = TypeOf(condition.Subject.Local);
            if (type == nullptr)
                Report.Error("local_unknown", condition.Key, condition.Path,
                             std::format("no local '{}'", condition.Subject.Local));
            else if (condition.Kind == AbilityConditionKind::TargetLost && *type != AbilityLocalType::Entity
                     && *type != AbilityLocalType::Hit)
                Report.Error("local_type", condition.Key, condition.Path,
                             std::format("'{}' does not hold one entity to lose", condition.Subject.Local));
            else if (condition.Kind == AbilityConditionKind::Hit && *type != AbilityLocalType::Hit)
                Report.Error("local_type", condition.Key, condition.Path,
                             std::format("'{}' is not a hit", condition.Subject.Local));
            else if (condition.Kind == AbilityConditionKind::Local
                     && (*type == AbilityLocalType::Hit || *type == AbilityLocalType::Entities
                         || *type == AbilityLocalType::Vec3 || *type == AbilityLocalType::Entity))
                Report.Error("local_type", condition.Key, condition.Path,
                             std::format("'{}' is not a number to compare", condition.Subject.Local));
        }

        void CheckEntitySubject(const AbilityConditionDecl& condition, const AbilityOpDecl* op)
        {
            if (condition.Subject.Source == AbilityValueSource::Port)
                (void)CheckReadable(condition.Subject, condition.Key, condition.Path, op);
            if (condition.Subject.Source != AbilityValueSource::Local)
                return;
            const AbilityLocalType* type = TypeOf(condition.Subject.Local);
            if (type == nullptr)
                Report.Error("local_unknown", condition.Key, condition.Path,
                             std::format("no local '{}'", condition.Subject.Local));
            else if (!IsEntityFromLocal(condition.Subject, type))
                Report.Error("local_type", condition.Key, condition.Path,
                             std::format("'{}' does not hold an entity", condition.Subject.Local));
        }

        void CheckCondition(const AbilityConditionDecl& condition, const AbilityOpDecl* op)
        {
            switch (condition.Kind)
            {
            case AbilityConditionKind::Local:
            case AbilityConditionKind::Hit:
            case AbilityConditionKind::TargetLost: CheckLocalSubject(condition); break;
            case AbilityConditionKind::Entity: CheckEntitySubject(condition, op); break;
            case AbilityConditionKind::PhaseTicks:
            case AbilityConditionKind::Pulse:
                if (Phase == nullptr)
                    Report.Error("schema", condition.Key, condition.Path,
                                 "phase ticks and pulses are a phase's; this condition is outside one");
                break;
            case AbilityConditionKind::Compare:
                (void)CheckReadable(condition.Subject, condition.Key, condition.Path, op);
                break;
            case AbilityConditionKind::Tags: CheckTagParameters(condition); break;
            default:
                break;
            }
            (void)CheckReadable(condition.Value, condition.Key, condition.Path, op);
            for (const AbilityArgumentDecl& argument : condition.Arguments)
                CheckGiven(argument.Value, condition.Key, condition.Path + ".arguments." + argument.Name, op,
                           "'" + argument.Name + "'");
            for (const AbilityConditionDecl& child : condition.Children)
                CheckCondition(child, op);
        }

        void CheckCommit(const AbilityOpDecl& op, bool inPulse)
        {
            for (const std::string& name : op.Groups)
            {
                const auto found = Groups.find(name);
                if (found == Groups.end())
                {
                    Report.Error("group_unknown", op.Key, op.Path, std::format("no cost group '{}'", name));
                    continue;
                }
                const AbilityCostGroupDecl& group = *found->second;
                if (CanCommitPay(group.Timing, group.Repeat, inPulse))
                {
                    if (group.Repeat == AbilityCostRepeat::Once && !OnceCommitters.emplace(name, op.Key).second
                        && OnceCommitters[name] != op.Key)
                        Report.Warn("commit_twice", op.Key, op.Path,
                                    std::format("'{}' is paid once, but more than one commit names it", name));
                }
                else if (group.Timing == AbilityCostTiming::Start)
                    Report.Error("cost_shape", op.Key, op.Path,
                                 std::format("'{}' is paid at start, not by a commit", name));
                else if (inPulse)
                    Report.Error("commit_repeat", op.Key, op.Path,
                                 std::format("a commit inside 'while' pays '{}' every pulse, so it needs "
                                             "repeat: per_pulse",
                                             name));
                else
                    Report.Error("commit_repeat", op.Key, op.Path,
                                 std::format("'{}' is per_pulse, so only a commit inside 'while' pays it", name));
            }
        }

        void CheckOp(const AbilityOpDecl& op, std::string_view list, bool inPulse)
        {
            if (op.When)
                CheckCondition(*op.When, &op);
            if (op.EveryPulses != 1 && !inPulse)
                Report.Error("schema", op.Key, op.Path + ".every_pulses", "only an op in 'while' runs on some of its pulses");
            const bool inHold = list == "hold";
            if (inHold != (op.Kind == AbilityOpKind::Lease))
                Report.Error("schema", op.Key, op.Path,
                             inHold ? "a phase holds only leases" : "a lease is held by a phase's 'hold' list");
            if (!op.Targets.empty())
            {
                const AbilityLocalType* type = TypeOf(op.Targets);
                if (type == nullptr || *type != AbilityLocalType::Entities)
                    Report.Error("local_type", op.Key, op.Path + ".targets",
                                 std::format("'{}' is not an entities local", op.Targets));
            }
            for (const AbilityArgumentDecl& argument : op.Arguments)
                CheckGiven(argument.Value, op.Key, op.Path + ".arguments." + argument.Name, &op,
                           "'" + argument.Name + "'");
            switch (op.Kind)
            {
            case AbilityOpKind::Query:
            case AbilityOpKind::Set:
                if (TypeOf(op.Local) == nullptr)
                    Report.Error("local_unknown", op.Key, op.Path, std::format("no local '{}'", op.Local));
                if (op.Kind == AbilityOpKind::Set)
                {
                    CheckGiven(op.From, op.Key, op.Path + ".from", &op, "the value");
                    const AbilityLocalType* type = TypeOf(op.Local);
                    if (type != nullptr && !CanSetAbilityLocal(*type))
                        Report.Error("local_type", op.Key, op.Path,
                                     std::format("'{}' is written by a query, not set", op.Local));
                }
                break;
            case AbilityOpKind::Commit:
                CheckCommit(op, inPulse);
                break;
            case AbilityOpKind::Cue:
                if (op.At)
                    CheckGiven(*op.At, op.Key, op.Path + ".at", &op, "the cue's place");
                break;
            default:
                break;
            }
        }

        // A commit pays before the ops after it run; an invoke there that ends the activation
        // when refused leaves the cost paid for nothing. It belongs before the commit.
        void CheckPaidBeforeRefusal(const std::vector<AbilityOpDecl>& ops)
        {
            bool paid = false;
            for (const AbilityOpDecl& op : ops)
            {
                if (op.Kind == AbilityOpKind::Commit)
                    paid = true;
                else if (paid && op.Kind == AbilityOpKind::Invoke && op.OnFail == AbilityOnFail::End)
                    Report.Warn("refused_after_commit", op.Key, op.Path,
                                "a refusal here ends the activation after a commit has paid; put this invoke "
                                "before the commit");
            }
        }

        void Phases()
        {
            if (Declared.Phases.size() > kAbilityPhaseCapacity)
                Report.Error("capacity", {}, "$.data.phases",
                             std::format("{} phases declared; limit {}", Declared.Phases.size(), kAbilityPhaseCapacity));
            for (std::size_t i = 0; i < Declared.Phases.size(); ++i)
                PhaseIndex.emplace(Declared.Phases[i].Key, i);
            for (const AbilityPhaseDecl& phase : Declared.Phases)
            {
                Phase = &phase;
                for (const AbilityOpDecl& op : phase.Enter)
                    CheckOp(op, "enter", false);
                CheckPaidBeforeRefusal(phase.Enter);
                if (phase.While)
                {
                    for (const AbilityOpDecl& op : phase.While->Ops)
                        CheckOp(op, "while", true);
                    CheckPaidBeforeRefusal(phase.While->Ops);
                }
                for (const AbilityOpDecl& op : phase.Hold)
                    CheckOp(op, "hold", false);
                for (const AbilityOpDecl& op : phase.Exit)
                    CheckOp(op, "exit", false);
                CheckPaidBeforeRefusal(phase.Exit);
                for (const AbilityConditionDecl& condition : phase.Continue)
                    CheckCondition(condition, nullptr);
                if (phase.Then.empty())
                    Report.Error("no_exit", phase.Key, phase.Path,
                                 std::format("'{}' has no release, timeout, condition or end", phase.Name));
                for (const AbilityTransitionDecl& transition : phase.Then)
                {
                    if (transition.When)
                        CheckCondition(*transition.When, nullptr);
                    if (!transition.To.empty() && !PhaseIndex.contains(transition.To))
                        Report.Error("phase_unknown", transition.Key, transition.Path,
                                     std::format("no phase '{}'", transition.To));
                }
            }
            Phase = nullptr;
        }

        template<typename Taken>
        [[nodiscard]] std::vector<std::vector<std::size_t>> PhasesAfterEach(Taken taken) const
        {
            std::vector<std::vector<std::size_t>> after(Declared.Phases.size());
            for (std::size_t i = 0; i < after.size(); ++i)
                for (const AbilityTransitionDecl& transition : Declared.Phases[i].Then)
                    if (const auto to = PhaseIndex.find(transition.To); to != PhaseIndex.end() && taken(transition))
                        after[i].push_back(to->second);
            return after;
        }

        void CheckEveryPhaseIsReached()
        {
            const std::vector<bool> reached = ReachableFrom(
                std::array<std::size_t, 1>{ 0 }, PhasesAfterEach([](const AbilityTransitionDecl&) { return true; }));
            for (std::size_t i = 0; i < reached.size(); ++i)
                if (!reached[i])
                    Report.Warn("unreachable", Declared.Phases[i].Key, Declared.Phases[i].Path,
                                std::format("'{}' can never be entered", Declared.Phases[i].Name));
        }

        // A release, once it has happened, stays true for the rest of the activation,
        // so a release transition can be taken again in the tick it led back to.
        [[nodiscard]] static bool TakenInTheSameTick(const AbilityTransitionDecl& transition)
        {
            return transition.Trigger == AbilityTransitionTrigger::Immediate
                || transition.Trigger == AbilityTransitionTrigger::Release;
        }

        [[nodiscard]] const AbilityTransitionDecl& SameTickTransition(std::size_t from, std::size_t to) const
        {
            return *std::ranges::find_if(Declared.Phases[from].Then, [&](const AbilityTransitionDecl& transition) {
                return transition.To == Declared.Phases[to].Key && TakenInTheSameTick(transition);
            });
        }

        void CheckNoLoopWithinATick()
        {
            const std::vector<std::size_t> loop = FindLoop(PhasesAfterEach(TakenInTheSameTick));
            if (loop.empty())
                return;
            bool released = false;
            for (std::size_t i = 0; i < loop.size(); ++i)
                released = released
                    || SameTickTransition(loop[i], loop[(i + 1) % loop.size()]).Trigger
                        == AbilityTransitionTrigger::Release;
            const AbilityTransitionDecl& back = SameTickTransition(loop.back(), loop.front());
            Report.Error("zero_time_cycle", back.Key, back.Path,
                         std::format("'{}' can return to '{}' within one tick{}", Declared.Phases[loop.back()].Name,
                                     Declared.Phases[loop.front()].Name,
                                     released ? " once its input is released" : ""));
        }

        const AbilityDeclaration& Declared;
        Reader& Report;
        std::unordered_set<std::string> ConditionSeen;
        std::unordered_set<std::string> OpSeen;
        std::unordered_map<std::string, AbilityLocalType> LocalTypes;
        std::unordered_map<std::string, const AbilityCostGroupDecl*> Groups;
        std::unordered_map<std::string, std::string> OnceCommitters;
        std::unordered_map<std::string, std::size_t> PhaseIndex;
        const AbilityPhaseDecl* Phase = nullptr;
    };

    DataFieldSchema Field(DataFieldKind kind, std::string key, std::string label, std::string summary = {})
    {
        DataFieldSchema field = MakeDataField(kind, std::move(key), std::move(label), std::move(summary));
        field.Required = false;
        return field;
    }

    DataFieldSchema KeyedRecord(std::string key, std::string label)
    {
        DataFieldSchema record = Field(DataFieldKind::Record, std::move(key), std::move(label));
        DataFieldSchema stable = MakeDataField(DataFieldKind::StableKey, "key", "Key");
        record.Children.push_back(std::move(stable));
        return record;
    }

    template<typename E, std::size_t N>
    DataFieldSchema Choices(std::string key, std::string label, const std::array<Named<E>, N>& choices)
    {
        DataFieldSchema field = Field(DataFieldKind::Enum, std::move(key), std::move(label));
        for (const Named<E>& choice : choices)
            field.EnumChoices.push_back({ std::string(choice.Name), std::string(choice.Name), {} });
        return field;
    }

    // The editor's view of the format. Operation arguments and comparison values
    // are typed by the operation they feed, so the schema leaves them open and the
    // compiler checks them.
    DataFieldSchema TagList(std::string key, std::string label)
    {
        DataFieldSchema list = Field(DataFieldKind::Array, std::move(key), std::move(label));
        list.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "tag", "Tag"));
        return list;
    }

    DataFieldSchema TagQuerySchema(std::string key, std::string label)
    {
        DataFieldSchema query = Field(DataFieldKind::Record, std::move(key), std::move(label));
        query.Children = { TagList("all", "All of"), TagList("any", "Any of"), TagList("none", "None of") };
        return query;
    }

    DataFieldSchema BindingSchema(std::string key, std::string label)
    {
        DataFieldSchema binding = Field(DataFieldKind::Record, std::move(key), std::move(label));
        binding.Children.push_back(Field(DataFieldKind::String, "action", "Action"));
        binding.Children.push_back(Choices("policy", "Policy", kAbilityInputPolicyNames));
        binding.Children.push_back(Field(DataFieldKind::Int, "priority", "Priority"));
        binding.Children.push_back(Choices("consume", "Consume", kAbilityConsumeNames));
        binding.Children.push_back(Choices("when_blocked", "When refused", kAbilityWhenBlockedNames));
        binding.Children.push_back(TagQuerySchema("context", "Context"));
        binding.Children.push_back(Choices("on_interrupt", "On interruption", kAbilityInterruptNames));
        DataFieldSchema buffer = Field(DataFieldKind::Int, "buffer_ticks", "Press buffer (ticks)",
                                       "How long a press that could not start this yet still can.");
        buffer.Numeric.Minimum = 0.0;
        buffer.Numeric.Maximum = kAbilityBufferTicksMost;
        binding.Children.push_back(std::move(buffer));
        return binding;
    }

    DataSchema MakeSchema()
    {
        const auto tagList = [](std::string key, std::string label) { return TagList(std::move(key), std::move(label)); };
        DataFieldSchema tagQuery = TagQuerySchema("tags", "Tags");
        for (const auto& [key, label] : { std::pair{ "all_params", "All of the tag parameters" },
                                          std::pair{ "none_params", "None of the tag parameters" } })
        {
            DataFieldSchema names = Field(DataFieldKind::Array, key, label);
            names.Children.push_back(MakeDataField(DataFieldKind::String, "param", "Parameter"));
            tagQuery.Children.push_back(std::move(names));
        }

        DataFieldSchema condition = KeyedRecord("condition", "Condition");
        condition.Children.push_back(tagQuery);
        condition.Children.push_back(Field(DataFieldKind::String, "hit", "Struck", "A hit local that struck something."));
        DataFieldSchema input = Field(DataFieldKind::Enum, "input", "Input");
        input.EnumChoices = { { "held", "Held", {} }, { "not_held", "Not held", {} } };
        condition.Children.push_back(std::move(input));

        DataFieldSchema op = KeyedRecord("op", "Op");
        op.Children.push_back(Choices("op", "Kind", kAbilityOpKindNames));
        op.Children.push_back(Field(DataFieldKind::String, "verb", "Verb"));
        op.Children.push_back(Field(DataFieldKind::String, "query", "Query"));
        op.Children.push_back(Field(DataFieldKind::String, "lease", "Lease"));
        op.Children.push_back(Field(DataFieldKind::String, "into", "Into", "The local a query writes."));
        op.Children.push_back(Field(DataFieldKind::String, "local", "Local", "The local a set writes."));
        op.Children.push_back(Field(DataFieldKind::String, "targets", "Targets",
                                    "An entities local. The op is done once for each in it, as Target. A cue with no "
                                    "place of its own is given at each."));
        DataFieldSchema scope = Field(DataFieldKind::Enum, "scope", "Scope",
                                      "How long it is held. Left out, until its phase ends.");
        scope.EnumChoices = { { "phase", "Until its phase ends", {} }, { "activation", "Until the ability ends", {} } };
        op.Children.push_back(std::move(scope));
        op.Children.push_back(Field(DataFieldKind::GameplayTag, "cue", "Cue"));
        DataFieldSchema groups = Field(DataFieldKind::Array, "groups", "Costs",
                                       "The cost groups it pays, all of them or none.");
        groups.Children.push_back(MakeDataField(DataFieldKind::String, "group", "Cost group"));
        op.Children.push_back(std::move(groups));
        DataFieldSchema onFail = Field(DataFieldKind::Enum, "on_fail", "If refused",
                                       "Left out, a refused commit ends the ability and a refused verb does not.");
        onFail.EnumChoices = { { "end", "End the ability", {} }, { "continue", "Go on", {} } };
        op.Children.push_back(std::move(onFail));
        DataFieldSchema everyPulses = Field(DataFieldKind::Int, "every_pulses", "Every pulses",
                                            "In 'while': a verb runs on the first pulse and on each so many after it.");
        everyPulses.Numeric.Minimum = 1.0;
        op.Children.push_back(std::move(everyPulses));

        DataFieldSchema transition = KeyedRecord("transition", "Transition");
        transition.Children.push_back(Choices("on", "On", kTriggers));
        DataFieldSchema ticks = Field(DataFieldKind::Int, "ticks", "Ticks");
        ticks.Numeric.Minimum = 1.0;
        transition.Children.push_back(std::move(ticks));
        transition.Children.push_back(Field(DataFieldKind::String, "to", "To", "The phase it goes to."));

        DataFieldSchema timing = Field(DataFieldKind::Record, "timing", "Timing");
        timing.Children.push_back(Choices("domain", "Clock", kDomains));
        DataFieldSchema progress = Field(DataFieldKind::Int, "progress_ticks", "Progress ticks",
                                         "How many ticks phase.progress takes to reach one.");
        progress.Numeric.Minimum = 1.0;
        timing.Children.push_back(std::move(progress));

        DataFieldSchema pulse = Field(DataFieldKind::Record, "while", "Repeat");
        DataFieldSchema every = Field(DataFieldKind::Int, "every", "Every", "Ticks between pulses.");
        every.Numeric.Minimum = 1.0;
        pulse.Children.push_back(std::move(every));
        DataFieldSchema first = Field(DataFieldKind::Enum, "first", "First pulse");
        first.EnumChoices = { { "on_entry", "On entry", {} }, { "after_interval", "After one interval", {} } };
        pulse.Children.push_back(std::move(first));
        pulse.Children.push_back(DataField::Cards("ops", "Ops", op));

        DataFieldSchema present = KeyedRecord("present", "Presentation");
        present.Children.push_back(Field(DataFieldKind::GameplayTag, "cue", "Cue"));

        DataFieldSchema phase = KeyedRecord("phase", "Phase");
        phase.Children.push_back(Field(DataFieldKind::String, "name", "Name"));
        phase.Children.push_back(std::move(timing));
        phase.Children.push_back(DataField::Cards("enter", "On entry", op));
        phase.Children.push_back(std::move(pulse));
        phase.Children.push_back(DataField::Cards("hold", "Held", op));
        phase.Children.push_back(DataField::Cards("exit", "On exit", op));
        phase.Children.push_back(DataField::Cards("present", "Presented", present));
        phase.Children.push_back(DataField::Cards("continue", "Continues while", condition));
        phase.Children.push_back(DataField::Cards("then", "Then", transition));

        DataFieldSchema local = KeyedRecord("local", "Local");
        local.Children.push_back(Field(DataFieldKind::String, "name", "Name"));
        local.Children.push_back(Choices("type", "Type", kAbilityLocalTypeNames));

        DataFieldSchema effect = Field(DataFieldKind::Record, "effect", "Effect");
        DataFieldSchema effectRef = MakeDataField(DataFieldKind::DataAssetRef, "data", "Effect");
        effectRef.Reference.DataSubtype = "effect.definition";
        effect.Children.push_back(effectRef);

        DataFieldSchema cost = KeyedRecord("cost", "Cost group");
        cost.Children.push_back(Field(DataFieldKind::String, "name", "Name"));
        cost.Children.push_back(Choices("when", "Paid", kAbilityCostTimingNames));
        cost.Children.push_back(Choices("repeat", "Repeat", kAbilityCostRepeatNames));
        cost.Children.push_back(Choices("target", "Effects paid by", kCostTargets));
        cost.Children.push_back(DataField::Cards("effects", "Effects", effect, "data"));
        DataFieldSchema resource = KeyedRecord("resource", "Resource");
        resource.Children.push_back(
            Field(DataFieldKind::String, "provider", "Provider", "The registered cost provider that pays it."));
        resource.Children.push_back(Field(DataFieldKind::Record, "arguments", "Arguments"));
        cost.Children.push_back(DataField::Cards("resources", "Resources", resource, "provider"));

        DataFieldSchema cooldown = Field(DataFieldKind::Record, "cooldown", "Cooldown");
        DataFieldSchema cooldownEffect = effect;
        cooldownEffect.Required = true;
        cooldown.Children.push_back(std::move(cooldownEffect));
        cooldown.Children.push_back(Choices("start", "Starts", kCooldownStarts));
        cooldown.Children.push_back(Field(DataFieldKind::String, "group", "Group", "The cost group whose commit starts it."));

        DataFieldSchema binding = BindingSchema("input_default", "Input");

        DataFieldSchema display = Field(DataFieldKind::Record, "display", "Display");
        display.Children = { Field(DataFieldKind::String, "name", "Name"), Field(DataFieldKind::String, "category", "Category") };

        DataFieldSchema instances = Field(DataFieldKind::Int, "instances", "Instances", "How many may run at once.");
        instances.Numeric.Minimum = 1.0;
        instances.Numeric.Maximum = static_cast<double>(kAbilityLiveRecordCapacity);

        DataFieldSchema lifetime = Field(DataFieldKind::Record, "lifetime", "Lifetime");
        DataFieldSchema onReload = Field(DataFieldKind::Enum, "on_reload", "On reload");
        onReload.EnumChoices = { { "cancel", "Cancel", {} }, { "keep", "Keep", {} } };
        lifetime.Children.push_back(std::move(onReload));

        DataFieldSchema ownedTags = tagList("owned_tags", "Owned tags");
        DataFieldSchema cancelTags = tagList("cancel_tags", "Cancels abilities owning");

        DataSchema schema;
        schema.TypeName = std::string(kAbilityDefinitionType);
        schema.DisplayName = "Ability";
        schema.Description = "Something an actor does: when it may start, the phases it runs, and what it costs.";
        schema.AllowUnknownFields = true;
        schema.Root.Kind = DataFieldKind::Record;
        schema.Root.Children = {
            std::move(display),
            std::move(binding),
            DataField::Cards("activation", "Starts only if", condition),
            DataField::Cards("continuation", "Continues while", condition),
            DataField::Cards("cancel_on", "Cancelled when", condition),
            std::move(ownedTags),
            std::move(cancelTags),
            std::move(instances),
            DataField::Cards("locals", "Locals", local, "name"),
            AuthoredParametersField("parameters", "Parameters"),
            DataField::Cards("costs", "Costs", cost, "name"),
            std::move(cooldown),
            DataField::Cards("phases", "Phases", phase, "name"),
            Choices("prediction", "Prediction", kPredictions),
            std::move(lifetime),
        };
        return schema;
    }

    DataAssetCompileResult Compile(const JsonValue& data)
    {
        auto declaration = std::make_shared<AbilityDeclaration>();
        std::vector<AssetRef> dependencies;
        std::vector<AbilityDiagnostic> diagnostics;
        if (!CompileAbilityDeclaration(data, *declaration, dependencies, diagnostics))
        {
            const auto error = std::ranges::find(diagnostics, AbilityDiagnosticSeverity::Error,
                                                 &AbilityDiagnostic::Severity);
            return { {}, {}, std::format("{} {}", error->Path, error->Message) };
        }
        return { std::move(declaration), std::move(dependencies), {} };
    }
}

bool ParseAbilityGrantEntries(const JsonValue& list,
                              const std::string& path,
                              std::vector<AbilityGrantDeclaration>& out,
                              std::vector<AssetRef>& dependencies,
                              std::vector<AbilityDiagnostic>& diagnostics)
{
    const std::size_t before = diagnostics.size();
    Reader(diagnostics, dependencies).GrantEntries(list, path, out);
    return diagnostics.size() == before;
}

DataFieldSchema AbilityGrantEntriesSchema(std::string key, std::string label)
{
    DataFieldSchema entry = KeyedRecord("grant", "Grant");
    DataFieldSchema ability = MakeDataField(DataFieldKind::Record, "ability", "Ability");
    DataFieldSchema reference = MakeDataField(DataFieldKind::DataAssetRef, "data", "Ability");
    reference.Reference.DataSubtype = std::string(kAbilityDefinitionType);
    ability.Children.push_back(std::move(reference));
    entry.Children.push_back(std::move(ability));
    entry.Children.push_back(BindingSchema("binding", "Binding"));
    entry.Children.push_back(AuthoredParameterValuesField("parameters", "Settings", "ability.data"));
    return DataField::Cards(std::move(key), std::move(label), std::move(entry));
}

std::optional<AbilityOpKind> AbilityOpKindOf(const JsonValue& op)
{
    if (op.Find("lease") != nullptr)
        return AbilityOpKind::Lease;
    const JsonValue* kind = op.Find("op");
    return kind != nullptr && kind->IsString() ? FindAbilityNamed(kAbilityOpKindNames, kind->AsString()) : std::nullopt;
}

std::span<const std::string_view> AbilityOpMembers(AbilityOpKind kind)
{
    switch (kind)
    {
    case AbilityOpKind::Invoke: break;
    case AbilityOpKind::Query: return kQueryMembers;
    case AbilityOpKind::Lease: return kLeaseMembers;
    case AbilityOpKind::Set: return kSetMembers;
    case AbilityOpKind::Commit: return kCommitMembers;
    case AbilityOpKind::Cue: return kCueMembers;
    }
    return kInvokeMembers;
}

bool CanCommitPay(AbilityCostTiming timing, AbilityCostRepeat repeat, bool inPulse)
{
    return timing == AbilityCostTiming::Commit && inPulse == (repeat == AbilityCostRepeat::PerPulse);
}

std::string AbilityParameterPath(std::size_t index)
{
    return std::format("$.data.parameters[{}]", index);
}

bool CompileAbilityDeclaration(const JsonValue& data,
                               AbilityDeclaration& out,
                               std::vector<AssetRef>& dependencies,
                               std::vector<AbilityDiagnostic>& diagnostics)
{
    const std::size_t before = diagnostics.size();
    out = AbilityDeclaration{};
    Reader reader(diagnostics, dependencies);
    if (!data.IsObject())
    {
        reader.Error("schema", {}, "$.data", "an ability is an object");
        return false;
    }
    reader.Root(data, out);
    Checker(out, reader).Run();
    return std::none_of(diagnostics.begin() + static_cast<std::ptrdiff_t>(before), diagnostics.end(),
                        [](const AbilityDiagnostic& diagnostic) {
                            return diagnostic.Severity == AbilityDiagnosticSeverity::Error;
                        });
}

void RegisterAbilityDefinitionData(DataAssetTypeRegistry& types, DataSchemaRegistry& schemas)
{
    if (!types.Register({ std::string(kAbilityDefinitionType), 1, Compile }))
        return;
    if (!schemas.Register(MakeSchema()))
        (void)types.Unregister(kAbilityDefinitionType);
}
