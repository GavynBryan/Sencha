#include <abilities/AbilityDefinitionResolve.h>

#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityGrantEntries.h>
#include <attributes/AttributeRegistry.h>
#include <authored/AuthoredComparison.h>
#include <authored/AuthoredLiteral.h>
#include <authored/AuthoredArgumentMatch.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/VerbRegistry.h>
#include <authored/WorldVocabulary.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>
#include <effects/EffectRegistry.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <format>
#include <unordered_map>
#include <utility>

namespace
{
    enum class Shape : std::uint8_t
    {
        Bool,
        Number,
        Vector,
        Entity,
        Hit,
        Entities,
        Text,
        Tag,
    };

    // A refused commit ends the activation unless it says otherwise; any other op goes on.
    bool EndsOnFail(const AbilityOpDecl& declared)
    {
        if (declared.OnFail)
            return *declared.OnFail == AbilityOnFail::End;
        return declared.Kind == AbilityOpKind::Commit;
    }

    bool Fits(Shape shape, const DataFieldSchema& expected)
    {
        const DataFieldSchema& field = UnwrapDataField(expected);
        switch (field.Kind)
        {
        case DataFieldKind::Bool: return shape == Shape::Bool;
        case DataFieldKind::Int:
        case DataFieldKind::Float: return shape == Shape::Number;
        case DataFieldKind::Vector: return field.VectorLength == 3 && shape == Shape::Vector;
        case DataFieldKind::Entity: return shape == Shape::Entity;
        case DataFieldKind::String: return shape == Shape::Text;
        case DataFieldKind::GameplayTag: return shape == Shape::Tag;
        default: return false;
        }
    }

    std::optional<AbilityLocalType> LocalTypeFor(const DataFieldSchema& result, AbilityHitLayout* hit = nullptr)
    {
        switch (result.Kind)
        {
        case DataFieldKind::Bool: return AbilityLocalType::Bool;
        case DataFieldKind::Int: return AbilityLocalType::Int;
        case DataFieldKind::Float: return AbilityLocalType::Float;
        case DataFieldKind::Vector:
            return result.VectorLength == 3 ? std::optional(AbilityLocalType::Vec3) : std::nullopt;
        case DataFieldKind::Entity: return AbilityLocalType::Entity;
        case DataFieldKind::Array:
            return result.Children.size() == 1 && result.Children.front().Kind == DataFieldKind::Entity
                ? std::optional(AbilityLocalType::Entities)
                : std::nullopt;
        case DataFieldKind::Record:
        {
            // A hit is any record with these members, wherever they stand; others are not read.
            const auto member = [&result](std::string_view key, DataFieldKind kind) -> std::optional<std::uint8_t> {
                for (std::size_t i = 0; i < result.Children.size() && i <= 0xff; ++i)
                    if (result.Children[i].Key == key && result.Children[i].Kind == kind)
                        return static_cast<std::uint8_t>(i);
                return std::nullopt;
            };
            const std::optional<std::uint8_t> struck = member("hit", DataFieldKind::Bool);
            const std::optional<std::uint8_t> entity = member("entity", DataFieldKind::Entity);
            const std::optional<std::uint8_t> point = member("point", DataFieldKind::Vector);
            const std::optional<std::uint8_t> normal = member("normal", DataFieldKind::Vector);
            if (!struck || !entity || !point || !normal)
                return std::nullopt;
            if (hit != nullptr)
                *hit = AbilityHitLayout{ .Hit = *struck, .Entity = *entity, .Point = *point, .Normal = *normal,
                                         .Up = member("up", DataFieldKind::Vector) };
            return AbilityLocalType::Hit;
        }
        default: return std::nullopt;
        }
    }

    DataFieldSchema FieldFor(AbilityLocalType type)
    {
        DataFieldSchema field;
        switch (type)
        {
        case AbilityLocalType::Bool: field.Kind = DataFieldKind::Bool; break;
        case AbilityLocalType::Int: field.Kind = DataFieldKind::Int; break;
        case AbilityLocalType::Vec3: field.Kind = DataFieldKind::Vector; break;
        case AbilityLocalType::Entity: field.Kind = DataFieldKind::Entity; break;
        default: field.Kind = DataFieldKind::Float; break;
        }
        return field;
    }

    bool SameSource(const AbilityValueDecl& a, const AbilityValueDecl& b)
    {
        return a.Source == b.Source && a.Port == b.Port && a.Local == b.Local && a.Field == b.Field;
    }

    class Resolver
    {
    public:
        Resolver(const AbilityDeclaration& declaration, std::string_view name,
                 const AbilityResolveEnvironment& environment, AbilityDefinition& out,
                 std::vector<AbilityDiagnostic>& diagnostics)
            : Declared(declaration)
            , Name(name)
            , Env(environment)
            , Out(out)
            , Diagnostics(diagnostics)
        {
        }

        void Run()
        {
            Out = AbilityDefinition{};
            Out.DisplayName = Declared.DisplayName.empty() ? std::string(Name) : Declared.DisplayName;
            Out.InputDefault = Declared.InputDefault;
            Out.Instances = Declared.Instances;
            Out.Prediction = Declared.Prediction;
            Out.CancelOnReload = Declared.CancelOnReload;
            Out.Locals = Declared.Locals;
            Out.Parameters = Declared.Parameters;
            ParameterDefaults();
            for (std::size_t i = 0; i < Declared.Locals.size(); ++i)
            {
                LocalIndex.emplace(Declared.Locals[i].Key, static_cast<std::uint8_t>(i));
                if (Declared.Locals[i].Type == AbilityLocalType::Entities)
                    Out.EntitiesLocal = static_cast<std::uint8_t>(i);
            }
            FindLocalsSetFromAimStart();
            Out.OwnedTags = Tags(Declared.OwnedTags, "$.data.owned_tags");
            RefuseProjected(Out.OwnedTags, "$.data.owned_tags");
            Out.CancelTags = Tags(Declared.CancelTags, "$.data.cancel_tags");
            Costs();
            for (const AbilityConditionDecl& condition : Declared.Activation)
                Out.Activation.push_back(Condition(condition));
            for (const AbilityConditionDecl& condition : Declared.Continuation)
                Out.Continuation.push_back(Condition(condition));
            for (const AbilityConditionDecl& condition : Declared.CancelOn)
                Out.CancelOn.push_back(Condition(condition));
            Phases();
        }

    private:
        void Error(std::string code, std::string_view key, std::string path, std::string message)
        {
            Diagnostics.push_back({ AbilityDiagnosticSeverity::Error, std::move(code), std::string(key), std::move(path),
                                    std::move(message) });
        }

        GameplayTagId Tag(const std::string& name, std::string_view key, const std::string& path)
        {
            const GameplayTagId tag = Env.Tags != nullptr ? Env.Tags->FindTag(name) : GameplayTagId{};
            if (!tag.IsValid())
                Error("tag_unknown", key, path, std::format("no gameplay tag '{}'", name));
            return tag;
        }

        void RefuseProjected(std::vector<GameplayTagId>& tags, const std::string& path)
        {
            if (Env.Tags == nullptr)
                return;
            std::erase_if(tags, [&](GameplayTagId tag) {
                const std::string_view projection = Env.Tags->ProjectedBy(tag);
                if (!projection.empty())
                    Error("tag_projected", {}, path,
                          std::format("gameplay tag '{}' is projected by {}; nothing else grants it",
                                      Env.Tags->GetName(tag), projection));
                return !projection.empty();
            });
        }

        std::vector<GameplayTagId> Tags(const std::vector<std::string>& names, const std::string& path)
        {
            std::vector<GameplayTagId> tags;
            for (const std::string& name : names)
                if (const GameplayTagId tag = Tag(name, {}, path); tag.IsValid())
                    tags.push_back(tag);
            return tags;
        }

        GameplayTagQuery TagQuery(const AbilityTagQueryDecl& declared, std::string_view key, const std::string& path)
        {
            if (Env.Tags == nullptr)
            {
                Error("tag_unknown", key, path, "this World declares no gameplay tags");
                return {};
            }
            std::vector<std::string> missing;
            GameplayTagQuery query = ResolveTagQuery(declared, *Env.Tags, missing);
            for (const std::string& name : missing)
                Error("tag_unknown", key, path, std::format("no gameplay tag '{}'", name));
            return query;
        }

        EffectId Effect(const std::string& path, std::string_view key, const std::string& where)
        {
            const EffectId effect = Env.Effects != nullptr ? Env.Effects->Find(path) : EffectId{};
            if (!effect.IsValid())
                Error("effect_unknown", key, where, std::format("no effect '{}' is declared", path));
            return effect;
        }

        void Costs()
        {
            for (std::size_t g = 0; g < Declared.Costs.size(); ++g)
            {
                const AbilityCostGroupDecl& declared = Declared.Costs[g];
                GroupIndex.emplace(declared.Key, static_cast<std::uint8_t>(g));
                AbilityCostGroup group;
                group.Key = declared.Key;
                group.Name = declared.Name.empty() ? declared.Key : declared.Name;
                group.Timing = declared.Timing;
                group.Repeat = declared.Repeat;
                for (const std::string& path : declared.Effects)
                {
                    const EffectId effect = Effect(path, declared.Key, declared.Path);
                    if (!effect.IsValid())
                        continue;
                    const EffectDefinition* definition = Env.Effects->Get(effect);
                    const bool instantAdd = definition->Duration == EffectDuration::Instant
                        && std::ranges::all_of(definition->Modifiers, [](const EffectModifier& modifier) {
                               return modifier.Op == ModifierOp::Add;
                           });
                    if (!instantAdd)
                        Error("cost_shape", declared.Key, declared.Path,
                              std::format("'{}' is not an Instant Add, so it cannot be a cost", path));
                    group.Effects.push_back(effect);
                }
                group.Target = declared.Target;
                for (const AbilityCostResourceDecl& resource : declared.Resources)
                    group.Resources.push_back(Resource(resource));
                if (group.Timing == AbilityCostTiming::Start)
                    Out.StartGroups |= static_cast<std::uint8_t>(1u << g);
                Out.Costs.push_back(std::move(group));
            }
            if (Declared.Cooldown)
            {
                AbilityCooldown cooldown;
                cooldown.Effect = Effect(Declared.Cooldown->Effect, {}, "$.data.cooldown.effect");
                cooldown.Start = Declared.Cooldown->Start;
                if (const auto group = GroupIndex.find(Declared.Cooldown->Group); group != GroupIndex.end())
                    cooldown.Group = group->second;
                Out.Cooldown = cooldown;
            }
        }

        AbilityCostResource Resource(const AbilityCostResourceDecl& declared)
        {
            AbilityCostResource resource;
            resource.Key = declared.Key;
            resource.Provider = Env.CostProviders != nullptr ? Env.CostProviders->Resolve(declared.Provider)
                                                             : AbilityCostProviderHandle{};
            const AbilityCostProviderDefinition* provider =
                resource.Provider.Slot.IsValid() ? Env.CostProviders->Get(resource.Provider.Slot) : nullptr;
            if (provider == nullptr)
            {
                Error("provider_unknown", declared.Key, declared.Path, std::format("no cost provider '{}'", declared.Provider));
                return resource;
            }
            resource.Arguments =
                OperationArguments(provider->Name, provider->Arguments, declared.Arguments, declared.Key, declared.Path);
            return resource;
        }

        std::vector<std::uint8_t> ParameterIndices(const std::vector<std::string>& names) const
        {
            std::vector<std::uint8_t> indices;
            for (const std::string& name : names)
                if (const auto found = std::ranges::find(Declared.Parameters, name, &AuthoredParameter::Key);
                    found != Declared.Parameters.end())
                    indices.push_back(static_cast<std::uint8_t>(found - Declared.Parameters.begin()));
            return indices;
        }

        // A tag parameter's default names a tag this World declares.
        void ParameterDefaults()
        {
            for (std::size_t i = 0; i < Declared.Parameters.size(); ++i)
            {
                const AuthoredParameter& parameter = Declared.Parameters[i];
                if (parameter.Type == AuthoredParameterType::Tag && !parameter.DefaultText.empty())
                    (void)Tag(parameter.DefaultText, parameter.Key, AbilityParameterPath(i) + ".default_text");
            }
        }

        std::optional<Shape> ParameterShape(const std::string& key) const
        {
            const auto found = std::ranges::find(Declared.Parameters, key, &AuthoredParameter::Key);
            if (found == Declared.Parameters.end())
                return std::nullopt;
            switch (found->Type)
            {
            case AuthoredParameterType::Number: return Shape::Number;
            case AuthoredParameterType::String: return Shape::Text;
            case AuthoredParameterType::Tag: return Shape::Tag;
            }
            return std::nullopt;
        }

        const AbilityLocalType* LocalType(const std::string& key) const
        {
            const auto found = LocalIndex.find(key);
            return found != LocalIndex.end() ? &Declared.Locals[found->second].Type : nullptr;
        }

        static Shape ShapeOfPort(AbilityPort port)
        {
            switch (port)
            {
            case AbilityPort::Actor:
            case AbilityPort::Instigator:
            case AbilityPort::Target:
            case AbilityPort::Source: return Shape::Entity;
            case AbilityPort::AimOrigin:
            case AbilityPort::AimStart:
            case AbilityPort::AimDirection: return Shape::Vector;
            default: return Shape::Number;
            }
        }

        std::optional<Shape> ShapeOf(const AbilityValueDecl& value) const
        {
            if (value.Source == AbilityValueSource::Port)
                return ShapeOfPort(value.Port);
            if (value.Source == AbilityValueSource::Parameter)
                return ParameterShape(value.Parameter);
            if (value.Source != AbilityValueSource::Local)
                return std::nullopt;
            const AbilityLocalType* type = LocalType(value.Local);
            if (type == nullptr)
                return std::nullopt;
            switch (*type)
            {
            case AbilityLocalType::Bool: return Shape::Bool;
            case AbilityLocalType::Int:
            case AbilityLocalType::Float: return Shape::Number;
            case AbilityLocalType::Vec3: return Shape::Vector;
            case AbilityLocalType::Entity: return Shape::Entity;
            case AbilityLocalType::Entities: return Shape::Entities;
            case AbilityLocalType::Hit:
                return value.Field == AbilityHitField::Entity ? Shape::Entity
                     : value.Field == AbilityHitField::None   ? Shape::Hit
                                                              : Shape::Vector;
            }
            return std::nullopt;
        }

        // The kind of field a value that is not a constant would fill; none for a whole hit or a list.
        std::optional<DataFieldSchema> FieldOf(const AbilityValueDecl& value) const
        {
            const std::optional<Shape> shape = ShapeOf(value);
            if (!shape)
                return std::nullopt;
            DataFieldSchema field;
            switch (*shape)
            {
            case Shape::Bool: field.Kind = DataFieldKind::Bool; break;
            case Shape::Number: field.Kind = DataFieldKind::Float; break;
            case Shape::Vector: field.Kind = DataFieldKind::Vector; break;
            case Shape::Entity: field.Kind = DataFieldKind::Entity; break;
            case Shape::Text: field.Kind = DataFieldKind::String; break;
            case Shape::Tag: field.Kind = DataFieldKind::GameplayTag; break;
            case Shape::Hit:
            case Shape::Entities: return std::nullopt;
            }
            return field;
        }

        std::uint16_t Input(const AbilityInput& input)
        {
            auto found = std::ranges::find(Out.Inputs, input);
            if (found == Out.Inputs.end())
            {
                Out.Inputs.push_back(input);
                found = Out.Inputs.end() - 1;
            }
            return static_cast<std::uint16_t>(found - Out.Inputs.begin());
        }

        std::uint8_t LocalSlot(const std::string& key) const
        {
            const auto found = LocalIndex.find(key);
            return found != LocalIndex.end() ? found->second : kAbilityNoLocal;
        }

        AbilityInput InputFor(const AbilityValueDecl& declared, DataFieldKind as) const
        {
            AbilityInput input;
            input.As = as;
            switch (declared.Source)
            {
            case AbilityValueSource::Port: input.Port = declared.Port; break;
            case AbilityValueSource::Local:
                input.Kind = AbilityInputKind::Local;
                input.Local = LocalSlot(declared.Local);
                input.Field = declared.Field;
                break;
            case AbilityValueSource::Parameter:
                input.Kind = AbilityInputKind::Parameter;
                if (const auto found = std::ranges::find(Declared.Parameters, declared.Parameter, &AuthoredParameter::Key);
                    found != Declared.Parameters.end())
                    input.Parameter = static_cast<std::uint8_t>(found - Declared.Parameters.begin());
                break;
            case AbilityValueSource::Constant: break;
            }
            return input;
        }

        // By itself, or by a local that some op sets from it.
        bool ReadsAimStart(const AbilityValueDecl& value) const
        {
            if (value.Source == AbilityValueSource::Local)
                return std::ranges::find(SetFromAimStart, value.Local) != SetFromAimStart.end();
            return value.Source == AbilityValueSource::Port && value.Port == AbilityPort::AimStart;
        }

        void FindLocalsSetFromAimStart()
        {
            // A phase may run again, so a local can copy one that is only set further on.
            std::size_t foundBefore = 0;
            do
            {
                foundBefore = SetFromAimStart.size();
                for (const AbilityPhaseDecl& phase : Declared.Phases)
                {
                    for (const auto* ops : { &phase.Hold, &phase.Enter, &phase.Exit })
                        FindLocalsSetFromAimStartIn(*ops);
                    if (phase.While)
                        FindLocalsSetFromAimStartIn(phase.While->Ops);
                }
            } while (SetFromAimStart.size() != foundBefore);
        }

        void FindLocalsSetFromAimStartIn(const std::vector<AbilityOpDecl>& ops)
        {
            for (const AbilityOpDecl& op : ops)
                if (op.Kind == AbilityOpKind::Set && ReadsAimStart(op.From)
                    && std::ranges::find(SetFromAimStart, op.Local) == SetFromAimStart.end())
                    SetFromAimStart.push_back(op.Local);
        }

        // A value for a field of `expected`'s kind; a constant compiles against it.
        bool Value(const AbilityValueDecl& declared, const DataFieldSchema& expected, std::string_view key,
                   const std::string& path, CompiledAuthoredValue& out)
        {
            if (declared.Source == AbilityValueSource::Constant)
            {
                std::vector<std::string> errors;
                if (!CompileAuthoredConstant(declared.Constant, expected, Env.Verbs, std::string(Name) + "#" + std::string(key),
                                             out.Constant, errors))
                {
                    for (std::string& error : errors)
                        Error("schema", key, path, std::move(error));
                    return false;
                }
                return true;
            }
            out = CompiledInputValue(Input(InputFor(declared, UnwrapDataField(expected).Kind)));
            const std::optional<Shape> shape = ShapeOf(declared);
            if (!shape || !Fits(*shape, expected))
            {
                Error("local_type", key, path, "this value is not the kind the field takes");
                return false;
            }
            if (ReadsAimStart(declared) && WouldPassOpeningsTwice(AbilityPort::AimStart, expected))
            {
                Error("past_openings_twice", key, path,
                      std::format("'{}' takes its place past the openings of links itself, and aim.start is past them "
                                  "already; give it aim.origin",
                                  expected.Key));
                return false;
            }
            return true;
        }

        bool Guarded(const AbilityOpDecl& op, const AbilityValueDecl& value, std::string_view identity) const
        {
            if (!op.When)
                return false;
            const auto matches = [&](const AbilityConditionDecl& condition) {
                return condition.Kind == AbilityConditionKind::Entity && SameSource(condition.Subject, value)
                    && std::ranges::find(condition.Components, identity) != condition.Components.end();
            };
            return matches(*op.When)
                || (op.When->Kind == AbilityConditionKind::All && std::ranges::any_of(op.When->Children, matches));
        }

        std::vector<CompiledAuthoredValue> OperationArguments(std::string_view operation,
                                                              const DataFieldSchema& declaredArguments,
                                                              const std::vector<AbilityArgumentDecl>& arguments,
                                                              std::string_view key, const std::string& path)
        {
            std::vector<std::string_view> names;
            for (const AbilityArgumentDecl& argument : arguments)
                names.push_back(argument.Name);
            std::vector<std::string_view> undeclared;
            const std::vector<AuthoredArgumentSlot> slots = MatchAuthoredArguments(declaredArguments, names, undeclared);
            for (const std::string_view name : undeclared)
                Error("schema", key, path + ".arguments." + std::string(name),
                      std::format("'{}' takes no argument '{}'", operation, name));
            std::vector<CompiledAuthoredValue> values;
            for (const AuthoredArgumentSlot& slot : slots)
            {
                const DataFieldSchema& field = *slot.Field;
                CompiledAuthoredValue value;
                std::vector<std::string> errors;
                if (slot.Given)
                    (void)Value(arguments[*slot.Given].Value, field, key, path + ".arguments." + field.Key, value);
                else if (!CompileAuthoredDefault(field, std::format("ability '{}#{}'", Name, key), field.Key,
                                                 value.Constant, errors))
                    Error("schema", key, path, std::format("'{}' needs an argument '{}'", operation, field.Key));
                values.push_back(std::move(value));
            }
            return values;
        }

        // A question with its arguments; null, reported, when there is no such query.
        const AuthoredQueryDefinition* Asked(const std::string& name, const std::vector<AbilityArgumentDecl>& arguments,
                                             std::string_view key, const std::string& path, CompiledAuthoredValue& out)
        {
            out.Source = AuthoredValueSource::Query;
            out.Query = Env.Queries != nullptr ? Env.Queries->Resolve(name) : AuthoredQueryHandle{};
            const AuthoredQueryDefinition* query = out.Query.Slot.IsValid() ? Env.Queries->Get(out.Query.Slot) : nullptr;
            if (query == nullptr)
                Error("query_unknown", key, path, std::format("no query '{}'", name));
            else
                out.Arguments = OperationArguments(query->Name, query->Arguments, arguments, key, path);
            return query;
        }

        // Holds when the comparison does, of what `subject` reads.
        void CompareWith(const AbilityConditionDecl& declared, CompiledAuthoredValue subject, const DataFieldSchema& field,
                         CompiledAuthoredCondition& out)
        {
            out.Subject = std::move(subject);
            const AuthoredCompare compare = declared.Compare.value_or(AuthoredCompare::Equals);
            const DataFieldSchema with = AuthoredComparandOf(field);
            if (const std::string_view refusal = AuthoredComparisonRefusal(field, compare, with); !refusal.empty())
            {
                Error("schema", declared.Key, declared.Path, std::string(refusal));
                return;
            }
            CompiledAuthoredComparison& comparison = out.Comparisons.emplace_back();
            comparison.Compare = compare;
            (void)Value(declared.Value, with, declared.Key, declared.Path, comparison.With);
        }

        // Holds when the yes-or-no `subject` reads is `expected`.
        static void IsTrue(CompiledAuthoredValue subject, bool expected, CompiledAuthoredCondition& out)
        {
            out.Subject = std::move(subject);
            out.Comparisons.emplace_back().With.Constant = AuthoredValue::Bool(expected);
        }

        CompiledAuthoredValue Reads(const AbilityInput& input) { return CompiledInputValue(Input(input)); }

        std::vector<CompiledAuthoredValue> TagParameters(const std::vector<std::string>& names)
        {
            std::vector<CompiledAuthoredValue> tags;
            for (const std::uint8_t parameter : ParameterIndices(names))
                tags.push_back(Reads({ .Kind = AbilityInputKind::Parameter, .Parameter = parameter }));
            return tags;
        }

        void TagsCondition(const AbilityConditionDecl& declared, CompiledAuthoredCondition& out)
        {
            out.Kind = AuthoredConditionKind::Entity;
            out.Subject = Reads({ .Port = AbilityPort::Actor, .As = DataFieldKind::Entity });
            out.Tags = TagQuery(declared.Tags, declared.Key, declared.Path);
            out.HasTags = true;
            out.Carries = TagParameters(declared.ParameterAll);
            out.Lacks = TagParameters(declared.ParameterNone);
        }

        void AttributeCondition(const AbilityConditionDecl& declared, CompiledAuthoredCondition& out)
        {
            const AttributeId attribute = Env.Attributes != nullptr ? Env.Attributes->FindAttribute(declared.Name)
                                                                    : AttributeId{};
            if (!attribute.IsValid())
                Error("attribute_unknown", declared.Key, declared.Path, std::format("no attribute '{}'", declared.Name));
            CompareWith(declared, Reads({ .Kind = AbilityInputKind::Attribute, .Attribute = attribute }),
                        FieldFor(AbilityLocalType::Float), out);
        }

        void EntityCondition(const AbilityConditionDecl& declared, CompiledAuthoredCondition& out)
        {
            out.Kind = AuthoredConditionKind::Entity;
            const bool entity = Value(declared.Subject, FieldFor(AbilityLocalType::Entity), declared.Key, declared.Path,
                                      out.Subject);
            if (entity && declared.Subject.Source == AbilityValueSource::Local)
                out.Subject = LocalIfSet(declared.Subject, DataFieldKind::Entity);
            for (const std::string& identity : declared.Components)
            {
                const ComponentId component = Env.Components != nullptr
                    ? Env.Components->GetComponentIdByType(MakeComponentTypeId(identity))
                    : InvalidComponentId;
                if (component == InvalidComponentId)
                    Error("component_unknown", declared.Key, declared.Path,
                          std::format("no component '{}' is registered", identity));
                else
                    out.Components.push_back(component);
            }
            out.HasTags = !declared.Tags.Empty();
            if (out.HasTags)
                out.Tags = TagQuery(declared.Tags, declared.Key, declared.Path);
        }

        void QueryCondition(const AbilityConditionDecl& declared, CompiledAuthoredCondition& out)
        {
            CompiledAuthoredValue asked;
            const AuthoredQueryDefinition* query = Asked(declared.Name, declared.Arguments, declared.Key, declared.Path, asked);
            if (query == nullptr)
                return;
            if (declared.Compare)
                CompareWith(declared, std::move(asked), query->Result, out);
            else if (query->Result.Kind == DataFieldKind::Bool)
                IsTrue(std::move(asked), true, out);
            else
                Error("schema", declared.Key, declared.Path,
                      std::format("'{}' answers no yes-or-no, so it is a condition only when compared", declared.Name));
        }

        void CompareCondition(const AbilityConditionDecl& declared, CompiledAuthoredCondition& out)
        {
            const std::optional<DataFieldSchema> field = FieldOf(declared.Subject);
            if (!field)
            {
                Error("local_type", declared.Key, declared.Path, "'of' is not a value that can be compared");
                return;
            }
            CompareWith(declared,
                        declared.Subject.Source == AbilityValueSource::Local
                            ? LocalIfSet(declared.Subject, field->Kind)
                            : Reads(InputFor(declared.Subject, field->Kind)),
                        *field, out);
        }

        // A local a condition asks about: unset, it is nothing rather than zero.
        CompiledAuthoredValue LocalIfSet(const AbilityValueDecl& local, DataFieldKind as)
        {
            AbilityInput input = InputFor(local, as);
            input.Kind = AbilityInputKind::LocalIfSet;
            return Reads(input);
        }

        CompiledAuthoredValue AskedOfLocal(AbilityInputKind kind, const AbilityValueDecl& local)
        {
            return Reads({ .Kind = kind, .Local = LocalSlot(local.Local) });
        }

        std::uint16_t Condition(const AbilityConditionDecl& declared)
        {
            const DataFieldSchema number = FieldFor(AbilityLocalType::Float);
            CompiledAuthoredCondition condition;
            condition.Key = declared.Key;
            switch (declared.Kind)
            {
            case AbilityConditionKind::Tags: TagsCondition(declared, condition); break;
            case AbilityConditionKind::Attribute: AttributeCondition(declared, condition); break;
            case AbilityConditionKind::Local:
                CompareWith(declared, LocalIfSet(declared.Subject, number.Kind), number, condition);
                break;
            case AbilityConditionKind::PhaseTicks:
                CompareWith(declared, Reads({ .Port = AbilityPort::PhaseTicks }), number, condition);
                break;
            case AbilityConditionKind::Pulse:
                CompareWith(declared, Reads({ .Port = AbilityPort::Pulse }), number, condition);
                break;
            case AbilityConditionKind::Hit:
                IsTrue(AskedOfLocal(AbilityInputKind::Struck, declared.Subject), true, condition);
                break;
            case AbilityConditionKind::TargetLost:
                IsTrue(AskedOfLocal(AbilityInputKind::TargetLost, declared.Subject), true, condition);
                break;
            case AbilityConditionKind::Input:
                IsTrue(Reads({ .Kind = AbilityInputKind::TriggerHeld }), declared.Held, condition);
                break;
            case AbilityConditionKind::Entity: EntityCondition(declared, condition); break;
            case AbilityConditionKind::Query: QueryCondition(declared, condition); break;
            case AbilityConditionKind::Compare: CompareCondition(declared, condition); break;
            case AbilityConditionKind::All: condition.Kind = AuthoredConditionKind::All; break;
            case AbilityConditionKind::Any: condition.Kind = AuthoredConditionKind::Any; break;
            case AbilityConditionKind::Not: condition.Kind = AuthoredConditionKind::Not; break;
            }
            for (const AbilityConditionDecl& child : declared.Children)
                condition.Children.push_back(Condition(child));
            Out.Conditions.push_back(std::move(condition));
            return static_cast<std::uint16_t>(Out.Conditions.size() - 1);
        }

        [[nodiscard]] bool ReadsActor(const CompiledAuthoredValue& value) const
        {
            if (value.Source != AuthoredValueSource::Input)
                return false;
            const AbilityInput& input = Out.Inputs[value.Input];
            return input.Kind == AbilityInputKind::Port && input.Port == AbilityPort::Actor;
        }

        // A component the operation needs on the entity it is given: the actor's to have, or another's to be guarded for.
        void AskOfRecipient(const AbilityOpDecl& declared, const AbilityArgumentDecl& argument,
                            const DataFieldSchema& expected, const std::string& path, const CompiledAuthoredValue& value)
        {
            const DataFieldSchema& field = UnwrapDataField(expected);
            const std::string& component = field.Reference.ComponentIdentity;
            if (component.empty() || Guarded(declared, argument.Value, component))
                return;
            const bool fromLocal = argument.Value.Source == AbilityValueSource::Local
                || argument.Value.Port == AbilityPort::Target || argument.Value.Port == AbilityPort::Source;
            if (fromLocal && field.Kind == DataFieldKind::Entity)
                Error("unguarded_recipient", declared.Key, path,
                      std::format("'{}' must have {}; add an 'entity' guard on it with has: [\"{}\"]", argument.Name,
                                  component, component));
            if (ReadsActor(value) && std::ranges::find(Out.ActorComponents, component) == Out.ActorComponents.end())
                Out.ActorComponents.push_back(component);
        }

        void BindOperation(const AbilityOpDecl& declared, AbilityOp& op)
        {
            const VerbRegistry* verbs = Env.Verbs.Verbs;
            const VerbId verb = verbs != nullptr ? verbs->Find(declared.Operation) : VerbId{};
            const VerbDefinition* definition = verb.IsValid() ? verbs->Get(verb) : nullptr;
            const bool lease = declared.Kind == AbilityOpKind::Lease;
            if (definition == nullptr || (definition->Kind == VerbKind::Lease) != lease)
            {
                Error(lease ? "lease_unknown" : "verb_unknown", declared.Key, declared.Path,
                      definition == nullptr ? std::format("no {} '{}'", lease ? "lease" : "verb", declared.Operation)
                                            : std::format("'{}' is {}", declared.Operation,
                                                          lease ? "an instant verb, not a lease" : "a lease, so it is held"));
                return;
            }

            VerbBindingDesc desc;
            desc.Key = std::string(Name) + "#" + declared.Key;
            desc.KeyId = MakeVerbBindingKey(desc.Key);
            desc.VerbName = declared.Operation;
            for (const AbilityArgumentDecl& argument : declared.Arguments)
            {
                if (argument.Value.Source == AbilityValueSource::Constant)
                    desc.Give(argument.Name, argument.Value.Constant);
                else
                    desc.TakeAsInput(argument.Name);
            }
            std::vector<std::string> errors;
            if (!CompileVerbBinding(desc, Env.Verbs, op.Binding, errors))
            {
                for (std::string& error : errors)
                    Error("schema", declared.Key, declared.Path, std::move(error));
                return;
            }

            for (const VerbCompiledInput& input : op.Binding.Inputs)
            {
                const auto argument = std::ranges::find(declared.Arguments, input.Name, &AbilityArgumentDecl::Name);
                CompiledAuthoredValue value;
                for (const VerbInputDestination& destination : input.Destinations)
                {
                    const std::string path = declared.Path + ".arguments." + input.Name;
                    (void)Value(argument->Value, destination.Expected, declared.Key, path, value);
                    AskOfRecipient(declared, *argument, destination.Expected, path, value);
                }
                op.Inputs.push_back(std::move(value));
            }
        }

        void PlaceCue(const AbilityValueDecl& at, const AbilityOpDecl& declared, AbilityOp& op)
        {
            op.At = Reads(InputFor(at, DataFieldKind::Vector));
            const std::optional<Shape> shape = ShapeOf(at);
            if (shape == Shape::Hit)
                op.AtHit = LocalSlot(at.Local);
            else if (shape != Shape::Vector)
                Error("local_type", declared.Key, declared.Path + ".at", "a cue is placed at a point or a hit");
        }

        std::uint16_t Op(const AbilityOpDecl& declared)
        {
            AbilityOp op;
            op.Key = declared.Key;
            op.Kind = declared.Kind;
            op.ForActivation = declared.ForActivation;
            op.EveryPulses = declared.EveryPulses;
            if (declared.When)
                op.When = Condition(*declared.When);
            if (!declared.Targets.empty())
                if (const auto found = LocalIndex.find(declared.Targets); found != LocalIndex.end())
                    op.Targets = found->second;
            if (const auto found = LocalIndex.find(declared.Local); found != LocalIndex.end())
                op.Local = found->second;

            op.EndsOnFail = EndsOnFail(declared);
            switch (declared.Kind)
            {
            case AbilityOpKind::Invoke:
            case AbilityOpKind::Lease:
                BindOperation(declared, op);
                break;
            case AbilityOpKind::Query:
                if (const AuthoredQueryDefinition* query = Asked(declared.Operation, declared.Arguments, declared.Key,
                                                                 declared.Path, op.From))
                {
                    const std::optional<AbilityLocalType> answer = LocalTypeFor(query->Result, &op.HitFields);
                    const AbilityLocalType* into = LocalType(declared.Local);
                    const auto numeric = [](AbilityLocalType type) {
                        return type == AbilityLocalType::Int || type == AbilityLocalType::Float;
                    };
                    if (into != nullptr && (!answer || (*answer != *into && !(numeric(*answer) && numeric(*into)))))
                        Error("local_type", declared.Key, declared.Path,
                              std::format("'{}' answers a value '{}' cannot hold", declared.Operation, declared.Local));
                }
                break;
            case AbilityOpKind::Set:
                if (const AbilityLocalType* type = LocalType(declared.Local))
                    (void)Value(declared.From, FieldFor(*type), declared.Key, declared.Path + ".from", op.From);
                break;
            case AbilityOpKind::Commit:
                for (const std::string& group : declared.Groups)
                    if (const auto found = GroupIndex.find(group); found != GroupIndex.end())
                        op.Groups |= static_cast<std::uint8_t>(1u << found->second);
                break;
            case AbilityOpKind::Cue:
                op.Cue = Tag(declared.Cue, declared.Key, declared.Path);
                if (declared.At)
                    PlaceCue(*declared.At, declared, op);
                break;
            }
            Out.Ops.push_back(std::move(op));
            return static_cast<std::uint16_t>(Out.Ops.size() - 1);
        }

        AbilityOpSequence Ops(const std::vector<AbilityOpDecl>& declared)
        {
            AbilityOpSequence list;
            for (const AbilityOpDecl& op : declared)
            {
                list.Ops.push_back(Op(op));
                list.GivesCuesAtTargets |= op.Kind == AbilityOpKind::Cue && !op.Targets.empty();
            }
            return list;
        }

        [[nodiscard]] bool HoldsCompleting(const AbilityPhase& phase) const
        {
            const VerbRegistry* verbs = Env.Verbs.Verbs;
            return verbs != nullptr && std::ranges::any_of(phase.Hold, [&](std::uint16_t op) {
                const VerbId verb = Out.Ops[op].Binding.Verb;
                return verb.IsValid() && verbs->IsLive(verb) && verbs->Get(verb)->Completes;
            });
        }

        void NumberPulseCues(const AbilityPhaseDecl& declared, const AbilityPhase& phase)
        {
            std::size_t cues = 0;
            for (const std::uint16_t op : phase.PulseOps)
                if (Out.Ops[op].Kind == AbilityOpKind::Cue && Out.Ops[op].Targets == kAbilityNoLocal)
                    Out.Ops[op].PulseCue = static_cast<std::uint8_t>(cues++);
            if (cues > kAbilityPulseCueCapacity)
                Error("capacity", phase.Key, declared.Path + ".while.ops",
                      std::format("'{}' gives {} cues in a pulse; limit {}. One cue can show any number of things at its "
                                  "place",
                                  phase.Name, cues, kAbilityPulseCueCapacity));
        }

        void Phases()
        {
            std::unordered_map<std::string, std::uint8_t> index;
            for (std::size_t i = 0; i < Declared.Phases.size(); ++i)
                index.emplace(Declared.Phases[i].Key, static_cast<std::uint8_t>(i));
            for (const AbilityPhaseDecl& declared : Declared.Phases)
            {
                AbilityPhase phase;
                phase.Key = declared.Key;
                phase.Name = declared.Name.empty() ? declared.Key : declared.Name;
                phase.Domain = declared.Domain;
                phase.ProgressTicks = declared.ProgressTicks;
                phase.Hold = Ops(declared.Hold);
                phase.Enter = Ops(declared.Enter);
                if (declared.While)
                {
                    phase.Pulses = true;
                    phase.PulseEvery = declared.While->Every;
                    phase.PulseFirstOnEntry = declared.While->FirstOnEntry;
                    phase.PulseOps = Ops(declared.While->Ops);
                    NumberPulseCues(declared, phase);
                }
                phase.Exit = Ops(declared.Exit);
                for (const AbilityPresentDecl& present : declared.Present)
                    if (const GameplayTagId cue = Tag(present.Cue, present.Key, declared.Path); cue.IsValid())
                        phase.Present.push_back(cue);
                for (const AbilityConditionDecl& condition : declared.Continue)
                    phase.Continue.push_back(Condition(condition));
                for (const AbilityTransitionDecl& declaredTransition : declared.Then)
                {
                    AbilityTransition transition;
                    transition.Key = declaredTransition.Key;
                    transition.Trigger = declaredTransition.Trigger;
                    transition.Ticks = declaredTransition.Ticks;
                    if (declaredTransition.When)
                        transition.When = Condition(*declaredTransition.When);
                    if (const auto to = index.find(declaredTransition.To); to != index.end())
                        transition.To = to->second;
                    if (transition.Trigger == AbilityTransitionTrigger::Complete && !HoldsCompleting(phase))
                        Error("complete_unheld", declaredTransition.Key, declaredTransition.Path,
                              std::format("'{}' holds nothing that completes on its own, so 'on complete' would "
                                          "never come; hold a timed burst, a tether or another lease that does",
                                          phase.Name));
                    phase.Then.push_back(std::move(transition));
                }
                Out.Phases.push_back(std::move(phase));
            }
        }

        const AbilityDeclaration& Declared;
        std::string_view Name;
        const AbilityResolveEnvironment& Env;
        AbilityDefinition& Out;
        std::vector<AbilityDiagnostic>& Diagnostics;
        std::unordered_map<std::string, std::uint8_t> LocalIndex;
        std::unordered_map<std::string, std::uint8_t> GroupIndex;
        std::vector<std::string> SetFromAimStart;
    };
}

AbilityResolveEnvironment MakeAbilityResolveEnvironment(const World& world)
{
    AbilityResolveEnvironment environment;
    environment.Tags = world.TryGetResource<GameplayTagRegistry>();
    environment.Attributes = world.TryGetResource<AttributeRegistry>();
    environment.Effects = world.TryGetResource<EffectRegistry>();
    environment.Queries = FindAuthoredQueryRegistry(world);
    environment.CostProviders = world.TryGetResource<AbilityCostProviderCatalog>();
    environment.Verbs = MakeVerbBindingEnvironment(world);
    environment.Components = &world;
    return environment;
}

bool WouldPassOpeningsTwice(AbilityPort port, const DataFieldSchema& argument)
{
    return port == AbilityPort::AimStart && UnwrapDataField(argument).HeldPoint;
}

bool ResolveAbilityDeclaration(const AbilityDeclaration& declaration,
                               std::string_view name,
                               const AbilityResolveEnvironment& environment,
                               AbilityDefinition& out,
                               std::vector<AbilityDiagnostic>& diagnostics)
{
    const std::size_t before = diagnostics.size();
    Resolver(declaration, name, environment, out, diagnostics).Run();
    return std::none_of(diagnostics.begin() + static_cast<std::ptrdiff_t>(before), diagnostics.end(),
                        [](const AbilityDiagnostic& diagnostic) {
                            return diagnostic.Severity == AbilityDiagnosticSeverity::Error;
                        });
}
