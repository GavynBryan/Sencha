#include "EntitySlotsEditorAdapter.h"

#include "commands/CommandStack.h"
#include "data/FirstFreeKey.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/SettingProperties.h"

#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <logic/EntitySlots.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <optional>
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

Slots SlotsOn(const World& world, EntityId entity)
{
    const std::span<const EntitySlot> slots = EntitySlotsOf(world, entity);
    return { slots.begin(), slots.end() };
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

PropertyNode EntityRow(std::string_view slot, std::size_t place, std::string label, const PersistableRef* entity)
{
    return EntityReferenceProperty(std::format("{}{}.{}", kSlotKey, slot, place), std::move(label),
                                   entity != nullptr ? PersistentEntityIdToString(entity->Target) : std::string(),
                                   "Nothing", "A placed entity, in this zone or another.");
}

PropertyNode SlotRow(const EntitySlot& slot)
{
    PropertyNode group = GroupProperty(std::string(kSlotKey) + slot.Key, slot.Key);
    group.Descriptor.Verbs.push_back({ .Id = "remove", .Label = "Remove slot", .Removes = true });
    group.Children.push_back(TextProperty(std::format("{}{}.{}", kSlotKey, slot.Key, kName), "Name", slot.Key,
                                          "What its responses and its graph read it by."));
    for (std::size_t i = 0; i < slot.Entities.size(); ++i)
    {
        PropertyNode& row = group.Children.emplace_back(EntityRow(slot.Key, i, std::format("{}", i + 1), &slot.Entities[i]));
        AppendMoveVerbs(row.Descriptor.Verbs, i, slot.Entities.size());
    }
    if (slot.Entities.size() < kEntitySlotMost)
        group.Children.push_back(EntityRow(slot.Key, slot.Entities.size(), "Add", nullptr));
    return group;
}

bool RenameSlot(Slots& slots, EntitySlot& slot, std::string_view name)
{
    const bool taken = slot.Key != name && FindEntitySlot(slots, name) != nullptr;
    if (taken || !IsValidStableKey(name))
        return false;
    slot.Key = std::string(name);
    return true;
}

bool PutInSlot(EntitySlot& slot, std::size_t place, const PersistableRef& entity)
{
    std::vector<PersistableRef>& entities = slot.Entities;
    const auto already = std::ranges::find(entities, entity.Target, &PersistableRef::Target);
    if (place > entities.size() || place >= kEntitySlotMost)
        return false;
    if (already != entities.end())
        return static_cast<std::size_t>(already - entities.begin()) == place;
    if (place == entities.size())
        entities.push_back(entity);
    else
        entities[place] = entity;
    return true;
}

bool TakeFromSlot(EntitySlot& slot, std::size_t place)
{
    if (place < slot.Entities.size())
        slot.Entities.erase(slot.Entities.begin() + static_cast<std::ptrdiff_t>(place));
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

bool AddSlot(Slots& slots)
{
    if (slots.size() == kEntitySlotCapacity)
        return false;
    slots.push_back({ .Key = FirstFreeKey("slot", [&](const std::string& key) { return FindEntitySlot(slots, key) != nullptr; }),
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
        for (const EntitySlot& slot : slots)
            group.Children.push_back(SlotRow(slot));
        return { std::move(group) };
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext&,
                                                         std::string_view key) const override
    {
        const std::optional<SlotKeyParts> at = ParseSlotKey(key);
        return at && PlaceIn(at->Part) ? std::optional(EntityReferenceFilter{}) : std::nullopt;
    }

    PropertyEditResult SetInspectorValue(EditorComponentInspectorContext& context, std::string_view key,
                                         std::string_view value) const override
    {
        const std::optional<SlotKeyParts> at = ParseSlotKey(key);
        if (!at)
            return PropertyEditResult::Gone;
        return Commit(context, [&](Slots& slots) {
            const auto slot = std::ranges::find(slots, at->Slot, &EntitySlot::Key);
            if (slot == slots.end())
                return false;
            if (at->Part == kName)
                return RenameSlot(slots, *slot, value);
            const std::optional<std::size_t> place = PlaceIn(at->Part);
            if (!place)
                return false;
            if (value.empty())
                return TakeFromSlot(*slot, *place);
            const std::optional<PersistableRef> entity = Picked(context, value);
            return entity && PutInSlot(*slot, *place, *entity);
        });
    }

    PropertyEditResult ActInspector(EditorComponentInspectorContext& context, std::string_view key,
                                    std::string_view verb, std::string_view) const override
    {
        if (key == kSlots && verb == "add")
            return Commit(context, AddSlot);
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
    static std::optional<PersistableRef> Picked(const EditorComponentInspectorContext& context, std::string_view value)
    {
        const std::optional<PersistentEntityId> target = PersistentEntityIdFromString(value);
        const std::optional<EntityReferenceSubject> picked =
            target ? AdmittedEntityReference(context.World, {}, *target) : std::nullopt;
        if (!picked)
            return std::nullopt;
        // An entity is only named by its handle within its own document.
        const bool here = &picked->Document == &context.Document;
        return PersistableRef{ .Entity = here ? picked->Entity : EntityId{}, .Target = *target };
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
        context.Commands.Execute(std::make_unique<ValueCommand<Slots>>(
            std::move(before), std::move(after),
            [&world, entity = context.Entity](const Slots& slots) { SetEntitySlots(world, entity, slots); },
            context.Document));
        return PropertyEditResult::Applied;
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeEntitySlotsEditorAdapter()
{
    return std::make_unique<EntitySlotsEditorAdapter>();
}
