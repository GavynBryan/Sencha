#pragma once

#include <ecs/ComponentId.h>
#include <ecs/ComponentTypeId.h>

#include <array>
#include <cassert>
#include <cstddef>

// A World's component ids by type, read on every component access. Twice the slots that
// MaxComponents can fill, so a search always ends at a free one.
class ComponentIdTable
{
public:
    [[nodiscard]] ComponentId Find(ComponentTypeId type) const { return Slots[SlotOf(type)].Id; }

    void Insert(ComponentTypeId type, ComponentId id)
    {
        Slot& slot = Slots[SlotOf(type)];
        assert(slot.Id == InvalidComponentId && "Component type already has an id");
        assert(Used < MaxComponents && "Component budget exceeded");
        slot = Slot{ type, id };
        ++Used;
    }

private:
    struct Slot
    {
        ComponentTypeId Type;
        ComponentId Id = InvalidComponentId;
    };

    static constexpr std::size_t kSlots = MaxComponents * 2;
    static_assert((kSlots & (kSlots - 1)) == 0);

    // Where `type` is, or the free slot it would take. A type's id is already a hash of its name.
    [[nodiscard]] std::size_t SlotOf(ComponentTypeId type) const
    {
        std::size_t index = static_cast<std::size_t>(type.Value) & (kSlots - 1);
        while (Slots[index].Id != InvalidComponentId && Slots[index].Type != type)
            index = (index + 1) & (kSlots - 1);
        return index;
    }

    std::array<Slot, kSlots> Slots{};
    std::size_t Used = 0;
};
