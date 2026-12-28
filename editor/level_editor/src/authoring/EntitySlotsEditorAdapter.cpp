#include "EntitySlotsEditorAdapter.h"

#include "PlacedLogicGraph.h"
#include "commands/CommandStack.h"
#include "data/FirstFreeKey.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/SettingProperties.h"

#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <logic/EntitySlots.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/IComponentSerializer.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kSlots = "slots";
constexpr std::string_view kSlotKey = "slots.";
constexpr std::string_view kName = "name";

using Slots = std::vector<EntitySlot>;

// A slot as its graph declares it, or one that only has a name.
struct SlotAsked
{
    std::string Key;
    std::string Label;
    // By its identity; empty for any entity.
    std::string Component;
    std::size_t Most = kEntitySlotMost;
    bool Required = false;
    bool Declared = false;
};

Slots SlotsOn(const World& world, EntityId entity)
{
    const std::span<const EntitySlot> slots = EntitySlotsOf(world, entity);
    return { slots.begin(), slots.end() };
}

SlotAsked AskedBy(const DataFieldSchema& field)
{
    const DataFieldSchema* element = field.Kind == DataFieldKind::Array ? DataFieldElement(field) : nullptr;
    const DataFieldSchema& entity = element != nullptr ? *element : field;
    return { .Key = field.Key,
             .Label = field.DisplayName.empty() ? field.Key : field.DisplayName,
             .Component = entity.Reference.ComponentIdentity,
             .Most = element != nullptr ? field.MaxElements.value_or(kEntitySlotMost) : 1,
             .Required = field.Required,
             .Declared = true };
}

// What its graph declares, in that order, then what else is there.
std::vector<SlotAsked> AskedOf(const EditorComponentInspectorContext& context, const Slots& slots)
{
    std::vector<SlotAsked> asked;
    if (const std::optional<LogicGraphInterface> graph = PlacedLogicGraphInterface(
            context.World, std::as_const(context.Scene).GetRegistry().Components, context.Entity))
        for (const DataFieldSchema& field : graph->Slots.Children)
            asked.push_back(AskedBy(field));
    for (const EntitySlot& slot : slots)
        if (std::ranges::find(asked, slot.Key, &SlotAsked::Key) == asked.end())
            asked.push_back({ .Key = slot.Key, .Label = slot.Key, .Component = {} });
    return asked;
}

// Null for one no scene can give an entity.
const IComponentSerializer* SceneFormOf(std::string_view component)
{
    return EditorSceneSerializers().FindByType(MakeComponentTypeId(component));
}

// One entity stands in a slot once, so its other places are not offered it again.
bool StandsElsewhere(const EntitySlot& slot, std::size_t place, PersistentEntityId entity)
{
    const auto at = std::ranges::find(slot.Entities, entity, &PersistableRef::Target);
    return at != slot.Entities.end() && static_cast<std::size_t>(at - slot.Entities.begin()) != place;
}

EntityReferenceFilter Fitting(const SlotAsked& asked)
{
    if (asked.Component.empty())
        return {};
    return { .Admits = [component = SceneFormOf(asked.Component)](const EntityReferenceSubject& subject) {
        return component != nullptr && component->HasComponent(subject.Entity, subject.Document.GetRegistry());
    } };
}

std::string WhatFits(const SlotAsked& asked)
{
    if (asked.Component.empty())
        return "A placed entity, in this zone or another.";
    const IComponentSerializer* component = SceneFormOf(asked.Component);
    return component != nullptr ? std::format("A placed entity with {}.", component->JsonKey())
                                : std::format("Nothing placed can have {}.", asked.Component);
}

// "slots.<slot>.<part>": a part is the place of an entity, or "name".
struct SlotKeyParts
{
    std::string_view Slot;
    std::string_view Part;
};

std::optional<SlotKeyParts> ParseSlotKey(std::string_view key)
{
    if (!key.starts_with(kSlotKey))
        return std::nullopt;
    key.remove_prefix(kSlotKey.size());
    const std::size_t dot = key.find('.');
    return SlotKeyParts{ key.substr(0, dot), dot != std::string_view::npos ? key.substr(dot + 1) : std::string_view() };
}

std::optional<std::size_t> PlaceIn(std::string_view part)
{
    std::size_t place = 0;
    const auto read = std::from_chars(part.data(), part.data() + part.size(), place);
    return read.ec == std::errc() && read.ptr == part.data() + part.size() ? std::optional(place) : std::nullopt;
}

PropertyNode EntityRow(const SlotAsked& asked, std::size_t place, std::string label, const PersistableRef* entity)
{
    const std::string none = asked.Required ? "Needs an entity" : "Nothing";
    return EntityReferenceProperty(std::format("{}{}.{}", kSlotKey, asked.Key, place), std::move(label),
                                   entity != nullptr ? PersistentEntityIdToString(entity->Target) : std::string(), none,
                                   WhatFits(asked));
}

PropertyNode SlotRow(const SlotAsked& asked, const EntitySlot* slot)
{
    static const std::vector<PersistableRef> kNobody;
    const std::vector<PersistableRef>& entities = slot != nullptr ? slot->Entities : kNobody;
    if (asked.Most == 1 && entities.size() <= 1)
        return EntityRow(asked, 0, asked.Label, entities.empty() ? nullptr : &entities.front());
    PropertyNode group = GroupProperty(std::string(kSlotKey) + asked.Key, asked.Label);
    if (!asked.Declared)
    {
        group.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove slot", .Removes = true });
        group.Children.push_back(TextProperty(std::format("{}{}.{}", kSlotKey, asked.Key, kName), "Name", asked.Key,
                                              "What its responses read it by."));
    }
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        PropertyNode& row = group.Children.emplace_back(EntityRow(asked, i, std::format("{}", i + 1), &entities[i]));
        AppendMoveVerbs(row.Descriptor.Verbs, i, entities.size());
    }
    if (entities.size() < asked.Most)
        group.Children.push_back(EntityRow(asked, entities.size(), "Add", nullptr));
    return group;
}

// One the graph declares is there though nothing is in it.
bool IsSlotTaken(std::span<const SlotAsked> shown, std::string_view key)
{
    return std::ranges::find(shown, key, &SlotAsked::Key) != shown.end();
}

bool RenameSlot(Slots& slots, const SlotAsked& asked, std::span<const SlotAsked> shown, std::string_view name)
{
    const auto slot = std::ranges::find(slots, asked.Key, &EntitySlot::Key);
    const bool taken = asked.Key != name && IsSlotTaken(shown, name);
    if (asked.Declared || slot == slots.end() || taken || !IsValidStableKey(name))
        return false;
    slot->Key = std::string(name);
    return true;
}

bool PutInSlot(Slots& slots, const SlotAsked& asked, std::size_t place, const PersistableRef& entity)
{
    auto slot = std::ranges::find(slots, asked.Key, &EntitySlot::Key);
    if (slot == slots.end())
    {
        if (slots.size() == kEntitySlotCapacity)
            return false;
        slot = slots.insert(slots.end(), EntitySlot{ .Key = asked.Key, .Entities = {} });
    }
    std::vector<PersistableRef>& entities = slot->Entities;
    const auto already = std::ranges::find(entities, entity.Target, &PersistableRef::Target);
    if (place > entities.size() || place >= asked.Most)
        return false;
    if (already != entities.end())
        return static_cast<std::size_t>(already - entities.begin()) == place;
    if (place == entities.size())
        entities.push_back(entity);
    else
        entities[place] = entity;
    return true;
}

// One its graph declares goes with the last entity in it; one that has only its name keeps that.
bool TakeFromSlot(Slots& slots, const SlotAsked& asked, std::size_t place)
{
    const auto slot = std::ranges::find(slots, asked.Key, &EntitySlot::Key);
    if (slot == slots.end() || place >= slot->Entities.size())
        return true;
    slot->Entities.erase(slot->Entities.begin() + static_cast<std::ptrdiff_t>(place));
    if (slot->Entities.empty() && asked.Declared)
        slots.erase(slot);
    return true;
}

bool MoveInSlot(Slots& slots, std::string_view key, std::size_t place, int places)
{
    const auto slot = std::ranges::find(slots, key, &EntitySlot::Key);
    const std::size_t to = place + static_cast<std::size_t>(places);
    if (places == 0 || slot == slots.end() || place >= slot->Entities.size() || to >= slot->Entities.size())
        return false;
    std::swap(slot->Entities[place], slot->Entities[to]);
    return true;
}

bool AddSlot(Slots& slots, std::span<const SlotAsked> shown)
{
    if (slots.size() == kEntitySlotCapacity)
        return false;
    slots.push_back({ .Key = FirstFreeKey("slot", [&](const std::string& key) { return IsSlotTaken(shown, key); }),
                      .Entities = {} });
    return true;
}

class EntitySlotsEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<EntitySlots>(); }
    bool AuthorsInspectorRows() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        const Slots slots = SlotsOn(std::as_const(context.Scene).GetRegistry().Components, context.Entity);
        PropertyNode group = GroupProperty(std::string(kSlots), "Slots");
        group.Descriptor.Tooltip = "The entities its graph and responses work with, each read by its slot's name.";
        if (slots.size() < kEntitySlotCapacity)
            group.Descriptor.Verbs.push_back({ .Id = "add", .Label = "Add slot" });
        for (const SlotAsked& asked : AskedOf(context, slots))
            group.Children.push_back(SlotRow(asked, FindEntitySlot(slots, asked.Key)));
        return { std::move(group) };
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext& context,
                                                         std::string_view key) const override
    {
        const std::optional<SlotKeyParts> at = ParseSlotKey(key);
        const std::optional<SlotAsked> asked = at ? AskedFor(context, at->Slot) : std::nullopt;
        const std::optional<std::size_t> place = at ? PlaceIn(at->Part) : std::nullopt;
        if (!asked || !place)
            return std::nullopt;
        const Slots slots = SlotsOn(std::as_const(context.Scene).GetRegistry().Components, context.Entity);
        const EntitySlot* slot = FindEntitySlot(slots, at->Slot);
        const EntityReferenceFilter fitting = Fitting(*asked);
        return EntityReferenceFilter{ .Admits = [fits = fitting.Admits, place = *place,
                                                 held = slot != nullptr ? *slot : EntitySlot{}](
                                                    const EntityReferenceSubject& subject) {
            return (!fits || fits(subject))
                && !StandsElsewhere(held, place, subject.Document.GetScene().PersistentIdOf(subject.Entity));
        } };
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const std::optional<SlotKeyParts> at = ParseSlotKey(key);
        const std::optional<SlotAsked> asked = at ? AskedFor(context, at->Slot) : std::nullopt;
        if (!asked)
            return PropertyEditResult::Gone;
        return Commit(context, [&](Slots& slots) {
            if (at->Part == kName)
                return RenameSlot(slots, *asked, AskedOf(context, slots), value);
            const std::optional<std::size_t> place = PlaceIn(at->Part);
            if (!place)
                return false;
            if (value.empty())
                return TakeFromSlot(slots, *asked, *place);
            const std::optional<PersistableRef> entity = Picked(context, *asked, value);
            return entity && PutInSlot(slots, *asked, *place, *entity);
        });
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        if (key == kSlots && verb == "add")
            return Commit(context, [&](Slots& slots) { return AddSlot(slots, AskedOf(context, slots)); });
        const std::optional<SlotKeyParts> at = ParseSlotKey(key);
        if (!at)
            return PropertyEditResult::Gone;
        return Commit(context, [&](Slots& slots) {
            if (at->Part.empty())
                return verb == "remove" && std::erase_if(slots, [&](const EntitySlot& slot) { return slot.Key == at->Slot; }) != 0;
            const std::optional<std::size_t> place = PlaceIn(at->Part);
            return place && MoveInSlot(slots, at->Slot, *place, MoveVerbPlaces(verb));
        });
    }

private:
    static std::optional<SlotAsked> AskedFor(const EditorComponentInspectorContext& context, std::string_view slot)
    {
        const Slots slots = SlotsOn(std::as_const(context.Scene).GetRegistry().Components, context.Entity);
        const std::vector<SlotAsked> asked = AskedOf(context, slots);
        const auto found = std::ranges::find(asked, slot, &SlotAsked::Key);
        return found != asked.end() ? std::optional(*found) : std::nullopt;
    }

    static std::optional<PersistableRef> Picked(const EditorComponentInspectorContext& context, const SlotAsked& asked,
                                                std::string_view value)
    {
        const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
        const std::optional<EntityReferenceSubject> picked =
            target ? AdmittedEntityReference(context.World, Fitting(asked), *target) : std::nullopt;
        return picked ? std::optional(ReferenceKeptIn(context.Document, *picked, *target)) : std::nullopt;
    }

    template <typename Edit>
    static PropertyEditResult Commit(EditorComponentInspectorContext& context, Edit&& edit)
    {
        World& world = context.Scene.GetRegistry().Components;
        Slots before = SlotsOn(world, context.Entity);
        Slots after = before;
        if (!edit(after))
            return PropertyEditResult::Refused;
        if (after == before)
            return PropertyEditResult::Unchanged;
        context.Commands.Execute(MakeEntityValueCommand(
            context.Entity, std::move(before), std::move(after),
            [](EditorScene& scene, EntityId entity, const Slots& slots) {
                SetEntitySlots(scene.GetRegistry().Components, entity, slots);
            },
            context.Document));
        return PropertyEditResult::Applied;
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeEntitySlotsEditorAdapter()
{
    return std::make_unique<EntitySlotsEditorAdapter>();
}
