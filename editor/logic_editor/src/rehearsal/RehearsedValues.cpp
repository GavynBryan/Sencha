#include "rehearsal/RehearsedValues.h"

#include "rehearsal/RehearsalStandIns.h"
#include "vocabulary/AuthoredConstantText.h"

#include <authored/AuthoredDescReading.h>
#include <authored/AuthoredEvaluator.h>
#include <authored/AuthoredValueCompiler.h>
#include <authored/AuthoredValueDesc.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/VerbSequenceCompiler.h>

#include <utility>

namespace
{
class StandInInputs final : public AuthoredInputs
{
public:
    StandInInputs(const World& entities, std::span<const EntitySlot> standIns) : Entities(entities), StandIns(standIns) {}

    AuthoredReading Find(std::uint16_t input, AuthoredValue& scratch) const override
    {
        const EntityId standIn = StandIns[input].Entities.front().Entity;
        if (!Entities.IsAlive(standIn))
            return {};
        scratch = AuthoredValue::Entity(standIn);
        return { .Value = &scratch };
    }

private:
    const World& Entities;
    std::span<const EntitySlot> StandIns;
};
} // namespace

std::optional<AuthoredValue> RehearsedValues::Read(const JsonValue& authored, const DataFieldSchema& field,
                                                   std::vector<std::string>& problems) const
{
    std::vector<AssetRef> assets;
    AuthoredValueDesc desc;
    if (!ReadAuthoredValue(authored, "answer", desc, AuthoredDescReading{ assets, problems }))
        return std::nullopt;
    const std::vector<AuthoredName> names = VerbSequenceNames({}, StandIns.Labels());
    std::vector<CompiledAuthoredCondition> conditions;
    CompiledAuthoredValue compiled;
    if (!AuthoredValueCompiler(Environment.Values, names, conditions, problems).Value(desc, field, "answer", compiled))
        return std::nullopt;
    AuthoredValue value;
    AuthoredEvaluator evaluator;
    const StandInInputs inputs(Entities, StandIns.All());
    if (evaluator.Read(compiled, { .Entities = Entities, .Tags = Environment.Values.Bindings.Tags, .Inputs = inputs }, value))
        return value;
    problems.emplace_back("answer: nobody there to answer with");
    return std::nullopt;
}

std::optional<JsonValue> RehearsedValues::Written(const AuthoredValue& value) const
{
    const auto under = [](std::string_view member, JsonValue written) {
        return JsonValue(JsonValue::Object{ { std::string(member), std::move(written) } });
    };
    if (bool yes = false; value.TryGetBool(yes))
        return under("const", JsonValue(yes));
    if (double number = 0.0; value.TryGetNumber(number))
        return under("const", JsonValue(number));
    if (std::string_view text; value.TryGetString(text) || value.TryGetEnum(text))
        return under("const", JsonValue(std::string(text)));
    if (GameplayTagId tag{}; value.TryGetTag(tag) && Environment.Values.Bindings.Tags != nullptr)
        return under("tag", JsonValue(std::string(Environment.Values.Bindings.Tags->GetName(tag))));
    if (EntityId entity{}; value.TryGetEntity(entity) && !StandIns.LabelOf(entity).empty())
        return under("slot", JsonValue(std::string(StandIns.LabelOf(entity))));
    return std::nullopt;
}

AuthoredValue RehearsedValues::StartingValueOf(const DataFieldSchema& field) const
{
    std::vector<std::string> unreadable;
    return Read(DefaultAuthoredConstant(field), field, unreadable).value_or(AuthoredValue{});
}
