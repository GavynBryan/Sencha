#include <authored/AuthoredQueryCall.h>

#include <authored/AuthoredArgumentMatch.h>
#include <authored/AuthoredLiteral.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/AuthoredTag.h>

#include <algorithm>
#include <cassert>
#include <format>

namespace
{
    // The tag a constant names for an argument that takes one, or null.
    const std::string* TagNamedBy(const JsonValue& constant, const DataFieldSchema& field)
    {
        if (UnwrapDataField(field).Kind != DataFieldKind::GameplayTag || !constant.IsObject()
            || constant.AsObject().size() != 1)
            return nullptr;
        const JsonValue* name = constant.Find("tag");
        return name != nullptr && name->IsString() ? &name->AsString() : nullptr;
    }

    bool CompileConstant(const JsonValue& constant, const DataFieldSchema& field, const GameplayTagRegistry* tags,
                         std::string_view subject, AuthoredValue& out, std::vector<std::string>& errors)
    {
        if (const std::string* tag = TagNamedBy(constant, field))
            return CompileAuthoredTag(*tag, tags, subject, field.Key, out, errors);
        return CompileAuthoredLiteral(constant, field, subject, field.Key, out, errors);
    }
}

bool CompileAuthoredQueryCall(const AuthoredQueryRegistry& registry,
                              const GameplayTagRegistry* tags,
                              std::string_view query,
                              const JsonValue& constants,
                              std::span<const std::string_view> entityArguments,
                              std::span<std::size_t> entitySlots,
                              std::string_view subject,
                              AuthoredQueryCall& out,
                              std::vector<std::string>& errors)
{
    assert(entitySlots.size() == entityArguments.size());
    out.Query = registry.Resolve(query);
    if (!out.Query.IsValid())
    {
        errors.push_back(std::format("{}: '{}' is not a query this World declares", subject, query));
        return false;
    }
    const AuthoredQueryDefinition& definition = *registry.Get(out.Query.Slot);

    std::vector<std::string_view> names;
    for (const auto& [key, unused] : constants.AsObject())
        names.push_back(key);
    std::vector<std::string_view> undeclared;
    const std::vector<AuthoredArgumentSlot> slots = MatchAuthoredArguments(definition.Arguments, names, undeclared);
    std::vector<bool> found(entityArguments.size(), false);
    bool ok = true;
    out.Arguments.Resize(slots.size());
    for (std::size_t slot = 0; slot < slots.size(); ++slot)
    {
        const DataFieldSchema& field = *slots[slot].Field;
        const auto entity = std::ranges::find(entityArguments, field.Key);
        if (entity != entityArguments.end())
        {
            const std::size_t index = static_cast<std::size_t>(entity - entityArguments.begin());
            found[index] = field.Kind == DataFieldKind::Entity;
            entitySlots[index] = slot;
            continue;
        }
        AuthoredValue value;
        ok = (slots[slot].Given ? CompileConstant(constants.AsObject()[*slots[slot].Given].second, field, tags, subject,
                                                  value, errors)
                                : CompileAuthoredDefault(field, subject, field.Key, value, errors))
            && ok;
        out.Arguments.Set(slot, std::move(value));
    }
    for (std::size_t index = 0; index < entityArguments.size(); ++index)
    {
        if (found[index])
            continue;
        errors.push_back(std::format("{}: '{}' declares no entity argument '{}'", subject, query,
                                     entityArguments[index]));
        ok = false;
    }
    for (const std::string_view name : undeclared)
    {
        errors.push_back(std::format("{}: '{}' declares no argument '{}'", subject, query, name));
        ok = false;
    }
    return ok;
}

std::optional<std::string_view> AskerArgumentOf(const AuthoredQueryDefinition& query)
{
    const auto asker = std::ranges::find_if(query.Arguments.Children, [](const DataFieldSchema& argument) {
        return argument.Kind == DataFieldKind::Entity && argument.Required;
    });
    return asker != query.Arguments.Children.end() ? std::optional<std::string_view>(asker->Key) : std::nullopt;
}

bool CanBeConstant(DataFieldKind kind)
{
    return kind != DataFieldKind::Entity && kind != DataFieldKind::AssetRef && kind != DataFieldKind::DataAssetRef;
}

bool TakesConstantsAlone(const AuthoredQueryDefinition& query)
{
    const std::optional<std::string_view> asker = AskerArgumentOf(query);
    return std::ranges::all_of(query.Arguments.Children, [&](const DataFieldSchema& argument) {
        return !argument.Required || argument.Key == asker || CanBeConstant(argument.Kind);
    });
}

std::optional<std::string_view> AskerArgumentLeftOpen(const AuthoredQueryRegistry& registry, std::string_view query,
                                                      const JsonValue& constants)
{
    const AuthoredQueryDefinition* definition = registry.Get(registry.Find(query));
    const std::optional<std::string_view> asker = definition != nullptr ? AskerArgumentOf(*definition) : std::nullopt;
    return asker && constants.Find(*asker) == nullptr ? asker : std::nullopt;
}

bool CompileAskedQueryCall(const AuthoredQueryRegistry& registry, const GameplayTagRegistry* tags, std::string_view query,
                           const JsonValue& constants, std::string_view subject, AskedQueryCall& out,
                           std::vector<std::string>& errors)
{
    const std::optional<std::string_view> asker = AskerArgumentLeftOpen(registry, query, constants);
    const std::string_view argument = asker.value_or(std::string_view{});
    std::size_t slot = 0;
    const std::size_t left = asker ? 1 : 0;
    const bool compiled = CompileAuthoredQueryCall(registry, tags, query, constants, std::span(&argument, left),
                                                   std::span(&slot, left), subject, out.Call, errors);
    out.AskerSlot = asker ? std::optional(slot) : std::nullopt;
    return compiled;
}

AuthoredQueryStatus AskFor(const AskedQueryCall& asked, EntityId asker, const AuthoredQueryDispatcher& queries,
                           AuthoredArguments& arguments, AuthoredValue& answer)
{
    if (asked.AskerSlot && !asker.IsValid())
        return AuthoredQueryStatus::Unavailable;
    arguments = asked.Call.Arguments;
    if (asked.AskerSlot)
        arguments.Set(*asked.AskerSlot, AuthoredValue::Entity(asker));
    return queries.Evaluate(asked.Call.Query, arguments.Values(), answer);
}
