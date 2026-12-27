#include "rehearsal/RehearsalStandIns.h"

#include "data/FirstFreeKey.h"

#include <authored/AuthoredValueText.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

EntityId RehearsalStandIns::Make(std::string_view label)
{
    const EntityId entity = Entities.CreateEntity();
    // The same in every run, so that what is recorded of one run can be held against another.
    const PersistentEntityId identity{ Made.size() + 1 };
    Entities.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ identity });
    Entities.AddComponent<GameplayTagContainer>(entity);
    Entities.AddComponent<WorldTransform>(entity);
    std::string free =
        FirstFreeKey(label, [this](const std::string& taken) { return FindEntitySlot(Made, taken) != nullptr; });
    Made.push_back({ .Key = std::move(free), .Entities = { { .Entity = entity, .Target = identity } } });
    return entity;
}

const ComponentMeta* RehearsalStandIns::Named(std::string_view component) const
{
    const ComponentId id = Entities.GetComponentIdByType(MakeComponentTypeId(component));
    const ComponentMeta* named = id != InvalidComponentId ? Entities.GetMeta(id) : nullptr;
    return named != nullptr && named->AddDefault != nullptr ? named : nullptr;
}

bool RehearsalStandIns::Give(EntityId entity, std::string_view component)
{
    const ComponentMeta* named = Named(component);
    if (named == nullptr)
        return false;
    if (!Entities.HasComponent(entity, Entities.GetComponentIdByType(MakeComponentTypeId(component))))
        named->AddDefault(Entities, entity);
    return true;
}

std::vector<std::string> RehearsalStandIns::Labels() const
{
    std::vector<std::string> labels;
    std::ranges::transform(Made, std::back_inserter(labels), &EntitySlot::Key);
    return labels;
}

std::string_view RehearsalStandIns::LabelOf(EntityId entity) const
{
    const auto found =
        std::ranges::find_if(Made, [&](const EntitySlot& made) { return made.Entities.front().Entity == entity; });
    return found != Made.end() ? std::string_view(found->Key) : std::string_view();
}

std::string RehearsalStandIns::TextOf(AuthoredValue value) const
{
    // A choice is told without quotes.
    value.ReplaceEntities([this](EntityId entity) {
        const std::string_view label = LabelOf(entity);
        return AuthoredValue::Enum(label.empty() ? "nobody" : std::string(label));
    });
    return AuthoredValueText(value, Entities.TryGetResource<GameplayTagRegistry>());
}

std::string RehearsalStandIns::ArgumentsText(std::span<const DataFieldSchema> fields, std::span<const AuthoredValue> values) const
{
    std::string text;
    for (std::size_t i = 0; i < std::min(fields.size(), values.size()); ++i)
        if (!values[i].IsNone())
            text += std::format("{}{} {}", text.empty() ? "" : ", ", fields[i].Key, TextOf(values[i]));
    return text;
}
