#include <equipment/Equipment.h>

#include <abilities/AbilityEffectGrants.h>
#include <abilities/AbilityGrants.h>
#include <abilities/AbilityTrace.h>
#include <attributes/AttributeSet.h>
#include <core/hash/Fnv1a.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <effects/ActiveEffect.h>
#include <effects/EffectRegistry.h>
#include <effects/EffectSystem.h>
#include <equipment/EquipmentComponents.h>
#include <equipment/WornGrantEntries.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <inventory/Inventory.h>
#include <inventory/InventoryComponents.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <bit>
#include <cassert>
#include <span>
#include <string>
#include <vector>

namespace
{
    EquipmentResult Refused(EquipmentRefusal refusal) { return { .Refusal = refusal, .Record = 0 }; }

    const EffectDefinition* EffectOf(const World& world, EffectId effect)
    {
        const EffectRegistry* effects = world.TryGetResource<EffectRegistry>();
        return effects != nullptr ? effects->Get(effect) : nullptr;
    }

    std::vector<EntityId> Maintained(const World& world, const EquipmentRecord& record)
    {
        std::vector<EntityId> effects;
        if (record.Source.Entity.IsValid())
            FindEffectsOwnedBy(world, EquipmentRecordOwner(record.Source.Entity, record.Key), effects);
        const EntityId source = ResolvePersistableRef(world, record.Source);
        if (source.IsValid() && source != record.Source.Entity)
            FindEffectsOwnedBy(world, EquipmentRecordOwner(source, record.Key), effects);
        return effects;
    }

    std::size_t GrantsWanted(const World& world, std::span<const ItemEquipEffect> effects)
    {
        const AbilityEffectGrants* table = world.TryGetResource<AbilityEffectGrants>();
        std::size_t grants = 0;
        for (const ItemEquipEffect& equipped : effects)
            grants += table != nullptr ? table->Of(equipped.Effect).size() : 0;
        return grants;
    }

    bool IsMaintainable(const World& world, EffectId effect)
    {
        const EffectDefinition* definition = EffectOf(world, effect);
        return definition != nullptr && definition->Duration == EffectDuration::Infinite;
    }

    bool HasEveryAttribute(const World& world, EntityId wearer, std::span<const ItemEquipEffect> effects)
    {
        const AttributeSet* attributes = world.IsRegistered<AttributeSet>() ? world.TryGet<AttributeSet>(wearer) : nullptr;
        for (const ItemEquipEffect& equipped : effects)
            if (const EffectDefinition* definition = EffectOf(world, equipped.Effect))
                for (const EffectModifier& modifier : definition->Modifiers)
                    if (attributes == nullptr || !attributes->Has(modifier.Attr))
                        return false;
        return true;
    }

    bool TagsFit(const World& world, EntityId wearer, std::span<const ItemEquipEffect> effects,
                 std::span<const EntityId> ending)
    {
        std::vector<GameplayTagId> wanted;
        for (const ItemEquipEffect& equipped : effects)
            if (const EffectDefinition* definition = EffectOf(world, equipped.Effect))
                wanted.insert(wanted.end(), definition->GrantedTags.begin(), definition->GrantedTags.end());
        if (wanted.empty())
            return true;
        const GameplayTagContainer* tags =
            world.IsRegistered<GameplayTagContainer>() ? world.TryGet<GameplayTagContainer>(wearer) : nullptr;
        if (tags == nullptr)
            return false;
        GameplayTagContainer after = *tags;
        for (const EntityId effect : ending)
        {
            const ActiveEffect& active = *world.TryGet<ActiveEffect>(effect);
            for (std::uint8_t i = 0; i < active.GrantedTagCount; ++i)
                (void)after.Revoke(active.GrantedTags[i]);
        }
        return after.CanHoldAll(wanted);
    }

    EntityId Maintain(World& world, EntityId wearer, EntityId source, std::uint32_t record, const EquipmentSlot& slot,
                      const ItemDefinition& item, const ItemEquipEffect& equipped, const FixedSimTime& now)
    {
        std::vector<std::uint16_t> worn;
        if (!IsMaintainable(world, equipped.Effect) || !FindWornGrantEntries(world, equipped.Effect, slot, item, worn))
            return {};
        const EntityId instance =
            ApplyEffect(world, wearer, equipped.Effect, now, EquipmentRecordOwner(source, record), equipped.Scale);
        if (instance.IsValid() && !worn.empty())
            world.GetResource<AbilityEffectGrants>().SetInstance(instance, std::move(worn));
        return instance;
    }

    std::uint32_t HeldSlots(std::span<const EquipmentRecord> records)
    {
        std::uint32_t held = 0;
        for (const EquipmentRecord& record : records)
            held |= record.Slots;
        return held;
    }

    bool HoldsAny(const World& world, EntityId entity, std::span<const GameplayTagId> wanted)
    {
        const GameplayTagContainer* tags = world.IsAlive(entity) && world.IsRegistered<GameplayTagContainer>()
            ? world.TryGet<GameplayTagContainer>(entity)
            : nullptr;
        return tags != nullptr && std::ranges::any_of(wanted, [&](GameplayTagId tag) { return tags->HasExact(tag); });
    }

    const EquipmentState* StateOf(const World& world, EntityId wearer)
    {
        return world.IsAlive(wearer) && world.IsRegistered<EquipmentState>() ? world.TryGet<EquipmentState>(wearer)
                                                                             : nullptr;
    }

    // Whether the wearer has room for `wanted`, worn in `slot`, once `ending` is gone.
    EquipmentRefusal CheckWorn(const World& world, EntityId wearer, const EquipmentSlot& slot,
                               const ItemDefinition& item, std::span<const ItemEquipEffect> wanted,
                               std::span<const EntityId> ending)
    {
        std::vector<std::uint16_t> worn;
        for (const ItemEquipEffect& equipped : wanted)
        {
            if (!IsMaintainable(world, equipped.Effect))
                return EquipmentRefusal::NotMaintained;
            if (!FindWornGrantEntries(world, equipped.Effect, slot, item, worn))
            {
                assert(false && "an item's worn grant entries are declared with content (DeclareWornGrantEntries)");
                return EquipmentRefusal::Undeclared;
            }
        }
        if (!HasEveryAttribute(world, wearer, wanted))
            return EquipmentRefusal::MissingAttribute;
        if (GrantsWanted(world, wanted) > AbilityGrantRoom(world, wearer, ending))
            return EquipmentRefusal::GrantRoom;
        if (!TagsFit(world, wearer, wanted, ending))
            return EquipmentRefusal::TagRoom;
        return EquipmentRefusal::None;
    }

    bool ModeAllowed(const World& world, EntityId wearer, const ItemMode& mode)
    {
        if (!mode.HasRequire)
            return true;
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        const GameplayTagContainer* held = world.IsAlive(wearer) ? world.TryGet<GameplayTagContainer>(wearer) : nullptr;
        return tags != nullptr && mode.Require.Matches(held != nullptr ? *held : GameplayTagContainer{}, *tags);
    }
}

EquipmentRefusal ResolveEquipmentSlots(const World& world, const EquipmentLayout& layout,
                                       std::span<const EquipmentRecord> records, const ItemDefinition& item,
                                       std::string_view asked, std::uint32_t& mask, std::uint8_t& primary)
{
    mask = 0;
    primary = kNoEquipmentSlot;
    const std::uint32_t held = HeldSlots(records);
    for (std::size_t n = 0; n < item.Occupies.size(); ++n)
    {
        const std::vector<std::uint8_t> candidates = EquipmentSlotsNamed(layout, item.Occupies[n]);
        std::uint8_t chosen = kNoEquipmentSlot;
        if (n == 0 && !asked.empty())
        {
            const std::uint8_t slot = FindEquipmentSlot(layout, asked);
            if (std::ranges::find(candidates, slot) != candidates.end())
                chosen = slot;
        }
        else
        {
            const auto free = [&](std::uint8_t slot) { return !((mask >> slot) & 1u) && !((held >> slot) & 1u); };
            const auto untaken = [&](std::uint8_t slot) { return !((mask >> slot) & 1u); };
            if (const auto found = std::ranges::find_if(candidates, free); found != candidates.end())
                chosen = *found;
            else if (const auto any = std::ranges::find_if(candidates, untaken); any != candidates.end())
                chosen = *any;
        }
        if (chosen == kNoEquipmentSlot)
            return EquipmentRefusal::NoSlot;
        if (!ItemCarries(world, item, layout.Slots[chosen].Accepts))
            return EquipmentRefusal::NotAccepted;
        mask |= 1u << chosen;
        if (n == 0)
            primary = chosen;
    }
    return EquipmentRefusal::None;
}

bool ItemTakesSlotFirst(const World& world, const EquipmentLayout& layout, std::uint8_t slot, const ItemDefinition& item)
{
    if (item.Occupies.empty() || slot >= layout.Slots.size())
        return false;
    const std::vector<std::uint8_t> named = EquipmentSlotsNamed(layout, item.Occupies.front());
    return std::ranges::find(named, slot) != named.end() && ItemCarries(world, item, layout.Slots[slot].Accepts);
}

void EndMaintained(World& world, const EquipmentRecord& record)
{
    for (const EntityId effect : Maintained(world, record))
        (void)RemoveEffect(world, effect);
}

void EndEquipmentRecord(World& world, EntityId wearer, std::size_t index)
{
    EndMaintained(world, EquipmentRecord(EquipmentRecordsOf(world, wearer)[index]));
    RemoveEquipmentRecord(world, wearer, index);
}

bool EquipRequirementMet(const World& world, EntityId wearer, const ItemDefinition& item)
{
    if (!item.HasEquipRequire)
        return true;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    if (tags == nullptr)
        return false;
    const GameplayTagContainer* held = world.IsAlive(wearer) ? world.TryGet<GameplayTagContainer>(wearer) : nullptr;
    return item.EquipRequire.Matches(held != nullptr ? *held : GameplayTagContainer{}, *tags);
}

bool EquipmentWearerLocked(const World& world, EntityId wearer)
{
    const EquipmentState* state = StateOf(world, wearer);
    const EquipmentLayout* layout = state != nullptr ? FindEquipmentLayout(world, state->Layout) : nullptr;
    return layout != nullptr && HoldsAny(world, wearer, layout->LockTags);
}

bool EquipmentRecordLocked(const World& world, EntityId wearer, const EquipmentRecord& record)
{
    if (EquipmentWearerLocked(world, wearer))
        return true;
    const ItemDefinition* item = FindItemDefinition(world, record.Definition);
    return item != nullptr && HoldsAny(world, ResolvePersistableRef(world, record.Source), item->EquipLockTags);
}

LeaseOwner EquipmentRecordOwner(EntityId source, std::uint32_t record)
{
    std::uint64_t key = kFnv1aOffsetBasis;
    constexpr std::string_view kOwnerName = "equipment.record";
    HashFnv1aBytes(key, kOwnerName.data(), kOwnerName.size());
    HashFnv1aValue(key, record);
    return LeaseOwner{ .Entity = source, .Key = key };
}

EquipmentResult Equipment::Equip(EntityId wearer, EntityId entry, std::string_view slot)
{
    World& world = *Entities;
    if (!IsSimulationAuthority(world))
        return Refused(EquipmentRefusal::NotAuthority);
    const EquipmentState* state = StateOf(world, wearer);
    const EquipmentLayout* layout = state != nullptr ? FindEquipmentLayout(world, state->Layout) : nullptr;
    const ItemEntry* held = world.IsAlive(entry) ? std::as_const(world).TryGet<ItemEntry>(entry) : nullptr;
    const ItemDefinition* item = held != nullptr ? FindItemDefinition(world, held->Definition) : nullptr;
    if (layout == nullptr || item == nullptr || held->Count == 0)
        return Refused(EquipmentRefusal::Missing);
    if (!MayUseItem(world, wearer, entry))
        return Refused(EquipmentRefusal::NotPermitted);
    if (item->Occupies.empty())
        return Refused(EquipmentRefusal::NotEquippable);
    const std::span<const EquipmentRecord> records = EquipmentRecordsOf(world, *state);
    for (const EquipmentRecord& record : records)
        if (ResolvePersistableRef(world, record.Source) == entry)
            return Refused(EquipmentRefusal::AlreadyEquipped);
    if (EquipmentWearerLocked(world, wearer))
        return Refused(EquipmentRefusal::Locked);
    if (!EquipRequirementMet(world, wearer, *item))
        return Refused(EquipmentRefusal::Unmet);

    std::uint32_t slots = 0;
    std::uint8_t primary = kNoEquipmentSlot;
    if (const EquipmentRefusal refusal = ResolveEquipmentSlots(world, *layout, records, *item, slot, slots, primary);
        refusal != EquipmentRefusal::None)
        return Refused(refusal);

    std::vector<std::size_t> replaced;
    std::vector<EntityId> ending;
    for (std::size_t i = 0; i < records.size(); ++i)
        if (records[i].Slots & slots)
        {
            if (EquipmentRecordLocked(world, wearer, records[i]))
                return Refused(EquipmentRefusal::Locked);
            replaced.push_back(i);
            for (const EntityId effect : Maintained(world, records[i]))
                ending.push_back(effect);
        }
    // Put on in its default mode.
    const std::vector<ItemEquipEffect> wanted = WornEffects(*item, ItemModeOf(*item, 0));
    if (const EquipmentRefusal refusal = CheckWorn(world, wearer, layout->Slots[primary], *item, wanted, ending);
        refusal != EquipmentRefusal::None)
        return Refused(refusal);

    // Minting the entry's id moves the entry's row, so its definition is read first.
    const ItemId definition = held->Definition;
    const PersistableRef source = MakePersistableRef(world, entry);
    for (const std::size_t index : replaced)
        EndMaintained(world, EquipmentRecord(EquipmentRecordsOf(world, wearer)[index]));
    const std::uint32_t key = WearEquipmentRecord(world, wearer,
                                                  EquipmentRecord{ .Key = 0,
                                                                   .Definition = definition,
                                                                   .Slots = slots,
                                                                   .Primary = primary,
                                                                   .Source = source,
                                                                   .Derivation = EquipmentDerivation::Maintained });
    for (const ItemEquipEffect& equipped : wanted)
    {
        [[maybe_unused]] const EntityId instance =
            Maintain(world, wearer, entry, key, layout->Slots[primary], *item, equipped, Now);
        assert(instance.IsValid() && "an equip the check admitted cannot be refused by its apply");
    }
    return { .Refusal = EquipmentRefusal::None, .Record = key };
}

EquipmentResult Equipment::Unequip(EntityId wearer, std::string_view slot, ItemChangeClass change)
{
    World& world = *Entities;
    if (!IsSimulationAuthority(world))
        return Refused(EquipmentRefusal::NotAuthority);
    const EquipmentState* state = StateOf(world, wearer);
    const EquipmentLayout* layout = state != nullptr ? FindEquipmentLayout(world, state->Layout) : nullptr;
    const std::uint8_t index = layout != nullptr ? FindEquipmentSlot(*layout, slot) : kNoEquipmentSlot;
    if (index == kNoEquipmentSlot)
        return Refused(EquipmentRefusal::NoSlot);
    const std::span<const EquipmentRecord> records = EquipmentRecordsOf(world, *state);
    const std::size_t record = FindEquipmentRecordHolding(records, index);
    if (record == kNoEquipmentRecord)
        return Refused(EquipmentRefusal::Missing);
    return UnequipRecord(wearer, records[record].Key, change);
}

EquipmentResult Equipment::UnequipRecord(EntityId wearer, std::uint32_t key, ItemChangeClass change)
{
    World& world = *Entities;
    if (!IsSimulationAuthority(world))
        return Refused(EquipmentRefusal::NotAuthority);
    const std::span<const EquipmentRecord> records = EquipmentRecordsOf(world, wearer);
    const auto found = std::ranges::find(records, key, &EquipmentRecord::Key);
    if (found == records.end())
        return Refused(EquipmentRefusal::Missing);
    if (change == ItemChangeClass::Requested && EquipmentRecordLocked(world, wearer, *found))
        return Refused(EquipmentRefusal::Locked);
    EndEquipmentRecord(world, wearer, static_cast<std::size_t>(found - records.begin()));
    return { .Refusal = EquipmentRefusal::None, .Record = key };
}

EquipmentResult Equipment::Cycle(EntityId wearer, std::string_view group)
{
    World& world = *Entities;
    if (!IsSimulationAuthority(world))
        return Refused(EquipmentRefusal::NotAuthority);
    const EquipmentState* state = StateOf(world, wearer);
    const EquipmentLayout* layout = state != nullptr ? FindEquipmentLayout(world, state->Layout) : nullptr;
    const std::vector<std::uint8_t> slots = layout != nullptr ? EquipmentSlotsNamed(*layout, group) : std::vector<std::uint8_t>{};
    if (slots.empty())
        return Refused(EquipmentRefusal::NoSlot);
    const EquipmentSlot& first = layout->Slots[slots.front()];
    const std::span<const EquipmentRecord> records = EquipmentRecordsOf(world, *state);
    const std::size_t holding = FindEquipmentRecordHolding(records, slots.front());
    const EntityId current = holding != kNoEquipmentRecord ? ResolvePersistableRef(world, records[holding].Source) : EntityId{};

    std::vector<EntityId> fits;
    for (const EntityId entry : HeldEntries(world, wearer))
    {
        const ItemEntry& candidate = *world.TryGet<ItemEntry>(entry);
        const ItemDefinition* item = FindItemDefinition(world, candidate.Definition);
        bool wornElsewhere = false;
        for (std::size_t i = 0; i < records.size(); ++i)
            wornElsewhere = wornElsewhere || (i != holding && ResolvePersistableRef(world, records[i].Source) == entry);
        if (entry == current
            || (candidate.Count > 0 && item != nullptr && ItemTakesSlotFirst(world, *layout, slots.front(), *item)
                && !wornElsewhere))
            fits.push_back(entry);
    }
    const auto at = std::ranges::find(fits, current);
    const std::size_t start = at == fits.end() ? 0 : static_cast<std::size_t>(at - fits.begin()) + 1;
    const std::string key = first.Key;
    for (std::size_t n = 0; n < fits.size(); ++n)
    {
        const EntityId next = fits[(start + n) % fits.size()];
        if (next == current)
            continue;
        if (const EquipmentResult equipped = Equip(wearer, next, key); equipped.Refusal == EquipmentRefusal::None)
            return equipped;
    }
    if (current.IsValid() || holding != kNoEquipmentRecord)
        return Unequip(wearer, key);
    return Refused(EquipmentRefusal::Missing);
}

namespace
{
    std::size_t RecordIndex(const World& world, EntityId wearer, std::uint32_t key)
    {
        const std::span<const EquipmentRecord> records = EquipmentRecordsOf(world, wearer);
        const auto found = std::ranges::find(records, key, &EquipmentRecord::Key);
        return found != records.end() ? static_cast<std::size_t>(found - records.begin()) : kNoEquipmentRecord;
    }

    bool Representable(const World& world, const EquipmentLayout& layout, const ItemDefinition& item,
                       const EquipmentRecord& record)
    {
        const std::size_t size = layout.Slots.size();
        if (record.Primary >= size || !((record.Slots >> record.Primary) & 1u) || item.Occupies.empty()
            || (size < kMaxEquipmentSlots && (record.Slots >> size) != 0)
            || static_cast<std::size_t>(std::popcount(record.Slots)) != item.Occupies.size())
            return false;
        if (!ItemTakesSlotFirst(world, layout, record.Primary, item))
            return false;
        for (std::uint32_t mask = record.Slots; mask != 0; mask &= mask - 1)
            if (!ItemCarries(world, item, layout.Slots[std::countr_zero(mask)].Accepts))
                return false;
        return true;
    }

    EquipmentDerivation Derive(World& world, EntityId wearer, std::size_t index, const FixedSimTime& now)
    {
        const EquipmentRecord record = EquipmentRecordsOf(world, wearer)[index];
        const EquipmentLayout* layout = FindEquipmentLayout(world, std::as_const(world).TryGet<EquipmentState>(wearer)->Layout);
        const ItemDefinition* item = FindItemDefinition(world, record.Definition);
        if (layout == nullptr || item == nullptr)
        {
            EndMaintained(world, record);
            return EquipmentDerivation::RefusedByContent;
        }
        if (!Representable(world, *layout, *item, record))
        {
            EndEquipmentRecord(world, wearer, index);
            return EquipmentDerivation::Pending;
        }
        const EquipmentSlot& slot = layout->Slots[record.Primary];
        const EntityId source = ResolvePersistableRef(world, record.Source);
        const std::vector<ItemEquipEffect> want =
            source.IsValid() ? WornEffects(*item, ItemModeOf(*item, record.Mode)) : std::vector<ItemEquipEffect>{};
        std::vector<std::vector<std::uint16_t>> worn(want.size());
        for (std::size_t w = 0; w < want.size(); ++w)
            if (!IsMaintainable(world, want[w].Effect) || !FindWornGrantEntries(world, want[w].Effect, slot, *item, worn[w]))
            {
                EndMaintained(world, record);
                return EquipmentDerivation::RefusedByContent;
            }

        const std::vector<EntityId> have = Maintained(world, record);
        std::vector<EntityId> kept(want.size());
        std::vector<EntityId> extra;
        for (const EntityId instance : have)
        {
            const ActiveEffect& active = *std::as_const(world).TryGet<ActiveEffect>(instance);
            std::size_t w = 0;
            while (w < want.size()
                   && (kept[w].IsValid() || want[w].Effect != active.Def || want[w].Scale != active.Scale
                       || !IsEffectInstanceCurrent(world, instance)))
                ++w;
            if (w < want.size())
                kept[w] = instance;
            else
                extra.push_back(instance);
        }
        if (GrantsWanted(world, want) > AbilityGrantRoom(world, wearer, have))
            return EquipmentDerivation::RefusedForRoom;

        for (const EntityId instance : extra)
            (void)RemoveEffect(world, instance);
        AbilityEffectGrants* table = world.TryGetResource<AbilityEffectGrants>();
        for (std::size_t w = 0; w < want.size(); ++w)
        {
            if (kept[w].IsValid())
            {
                if (table != nullptr && !worn[w].empty())
                    table->SetInstance(kept[w], std::move(worn[w]));
                continue;
            }
            if (!Maintain(world, wearer, source, record.Key, slot, *item, want[w], now).IsValid())
            {
                EndMaintained(world, record);
                return EquipmentDerivation::RefusedForRoom;
            }
        }
        return EquipmentDerivation::Maintained;
    }

    bool IsRefused(EquipmentDerivation derivation)
    {
        return derivation == EquipmentDerivation::RefusedForRoom || derivation == EquipmentDerivation::RefusedByContent;
    }

    void DeriveRecord(World& world, EntityId wearer, std::uint32_t key, const FixedSimTime& now)
    {
        const std::size_t index = RecordIndex(world, wearer, key);
        if (index == kNoEquipmentRecord)
            return;
        const EquipmentDerivation was = EquipmentRecordsOf(world, wearer)[index].Derivation;
        const EquipmentDerivation derived = Derive(world, wearer, index, now);
        const std::size_t at = RecordIndex(world, wearer, key);
        if (at == kNoEquipmentRecord)
            return;
        if (derived != was)
            EditEquipmentRecords(world, wearer)[at].Derivation = derived;
        if (IsRefused(derived) && derived != was)
            if (AbilityTrace* trace = world.TryGetResource<AbilityTrace>())
                trace->Record({ .Tick = now.TickIndex,
                                .Actor = wearer,
                                .Event = AbilityTraceEvent::GrantRefused,
                                .Refusal = derived == EquipmentDerivation::RefusedForRoom ? AbilityRefusal::Capacity
                                                                                       : AbilityRefusal::Undefined,
                                .Element = static_cast<std::uint16_t>(key) });
    }

    std::vector<std::uint32_t> RecordKeys(const World& world, EntityId wearer)
    {
        std::vector<std::uint32_t> keys;
        for (const EquipmentRecord& record : EquipmentRecordsOf(world, wearer))
            keys.push_back(record.Key);
        return keys;
    }
}

std::size_t ReconcileEquipment(World& world, EntityId wearer, const FixedSimTime& now)
{
    if (!IsSimulationAuthority(world))
        return 0;
    std::size_t refused = 0;
    for (const std::uint32_t key : RecordKeys(world, wearer))
    {
        DeriveRecord(world, wearer, key, now);
        const std::size_t index = RecordIndex(world, wearer, key);
        refused += index != kNoEquipmentRecord && IsRefused(EquipmentRecordsOf(world, wearer)[index].Derivation) ? 1 : 0;
    }
    return refused;
}

void DeriveDueEquipmentRecords(World& world, EntityId wearer, const FixedSimTime& now)
{
    const auto due = [&](const EquipmentRecord& record) {
        if (record.Derivation == EquipmentDerivation::Pending)
            return true;
        const ItemDefinition* item = FindItemDefinition(world, record.Definition);
        return record.Derivation == EquipmentDerivation::RefusedForRoom && item != nullptr
            && GrantsWanted(world, WornEffects(*item, ItemModeOf(*item, record.Mode)))
                   <= AbilityGrantRoom(world, wearer);
    };
    const EquipmentState* state = std::as_const(world).TryGet<EquipmentState>(wearer);
    if (state == nullptr || std::ranges::none_of(EquipmentRecordsOf(world, *state), due))
        return;
    for (const std::uint32_t key : RecordKeys(world, wearer))
    {
        const std::size_t index = RecordIndex(world, wearer, key);
        if (index != kNoEquipmentRecord && due(EquipmentRecordsOf(world, wearer)[index]))
            DeriveRecord(world, wearer, key, now);
    }
}

void FallBackToAllowedModes(World& world, EntityId wearer)
{
    const std::size_t count = EquipmentRecordsOf(world, wearer).size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const EquipmentRecord& record = EquipmentRecordsOf(world, wearer)[i];
        const ItemDefinition* item = record.Mode != 0 ? FindItemDefinition(world, record.Definition) : nullptr;
        const ItemMode* mode = item != nullptr ? ItemModeOf(*item, record.Mode) : nullptr;
        if (item == nullptr || (mode != nullptr && mode->WireKey == record.Mode && ModeAllowed(world, wearer, *mode)))
            continue;
        EquipmentRecord& fallen = EditEquipmentRecords(world, wearer)[i];
        fallen.Mode = 0;
        fallen.Derivation = EquipmentDerivation::Pending;
    }
}

EquipmentResult Equipment::SelectMode(EntityId wearer, std::uint32_t key, std::string_view name)
{
    World& world = *Entities;
    if (!IsSimulationAuthority(world))
        return Refused(EquipmentRefusal::NotAuthority);
    const std::size_t index = RecordIndex(world, wearer, key);
    if (index == kNoEquipmentRecord)
        return Refused(EquipmentRefusal::Missing);
    const EquipmentRecord record = EquipmentRecordsOf(world, wearer)[index];
    const ItemDefinition* item = FindItemDefinition(world, record.Definition);
    const EquipmentLayout* layout = FindEquipmentLayout(world, StateOf(world, wearer)->Layout);
    const ItemMode* mode = item != nullptr ? ItemModeNamed(*item, name) : nullptr;
    if (mode == nullptr || layout == nullptr || record.Primary >= layout->Slots.size())
        return Refused(EquipmentRefusal::Missing);
    if (!ModeAllowed(world, wearer, *mode))
        return Refused(EquipmentRefusal::Unmet);
    if (ItemModeOf(*item, record.Mode) == mode)
        return { .Refusal = EquipmentRefusal::None, .Record = key };
    if (ResolvePersistableRef(world, record.Source).IsValid())
        if (const EquipmentRefusal refusal = CheckWorn(world, wearer, layout->Slots[record.Primary], *item,
                                                       WornEffects(*item, mode), Maintained(world, record));
            refusal != EquipmentRefusal::None)
            return Refused(refusal);
    EditEquipmentRecords(world, wearer)[index].Mode = mode->WireKey;
    DeriveRecord(world, wearer, key, Now);
    return { .Refusal = EquipmentRefusal::None, .Record = key };
}

EquipmentResult Equipment::NextMode(EntityId wearer, std::uint32_t key, std::string_view group)
{
    World& world = *Entities;
    if (!IsSimulationAuthority(world))
        return Refused(EquipmentRefusal::NotAuthority);
    const std::size_t index = RecordIndex(world, wearer, key);
    const EquipmentRecord record =
        index != kNoEquipmentRecord ? EquipmentRecordsOf(world, wearer)[index] : EquipmentRecord{};
    const ItemDefinition* item = index != kNoEquipmentRecord ? FindItemDefinition(world, record.Definition) : nullptr;
    std::vector<const ItemMode*> cycled;
    if (item != nullptr)
        for (const ItemMode& mode : item->Modes)
            if (group.empty() || mode.Group == group)
                cycled.push_back(&mode);
    if (cycled.empty())
        return Refused(EquipmentRefusal::Missing);
    const ItemMode* current = ItemModeOf(*item, record.Mode);
    const auto at = std::ranges::find(cycled, current);
    const std::size_t start = at == cycled.end() ? 0 : static_cast<std::size_t>(at - cycled.begin()) + 1;
    // The last refusal, when every other mode is refused; none when there is no other.
    EquipmentResult last{ .Refusal = EquipmentRefusal::None, .Record = key };
    for (std::size_t n = 0; n < cycled.size(); ++n)
    {
        const ItemMode* next = cycled[(start + n) % cycled.size()];
        if (next == current)
            continue;
        last = SelectMode(wearer, key, next->Key);
        if (last.Refusal == EquipmentRefusal::None)
            return last;
    }
    return last;
}

EquipmentLayoutId RedefineEquipmentLayout(World& world, std::string_view name, EquipmentLayout layout)
{
    EquipmentLayoutRegistry& layouts = world.GetResource<EquipmentLayoutRegistry>();
    const EquipmentLayoutId id = layouts.Find(name);
    const EquipmentLayout* was = id.IsValid() ? layouts.Get(id) : nullptr;
    std::vector<std::uint8_t> moved;
    if (was != nullptr)
        for (const EquipmentSlot& slot : was->Slots)
            moved.push_back(FindEquipmentSlot(layout, slot.Key));
    const EquipmentLayoutId defined = layouts.Define(name, std::move(layout));
    if (was == nullptr || !world.IsRegistered<EquipmentState>())
        return defined;

    std::vector<EntityId> wearers;
    Query<Read<EquipmentState>> query(world);
    query.ForEachChunk([&](auto& view) {
        const auto states = view.template Read<EquipmentState>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (states[row].Layout == defined && states[row].Count > 0)
                wearers.push_back(view.Entity(row));
    });
    for (const EntityId wearer : wearers)
        for (const std::uint32_t key : RecordKeys(world, wearer))
        {
            const std::size_t index = RecordIndex(world, wearer, key);
            EquipmentRecord& record = EditEquipmentRecords(world, wearer)[index];
            std::uint32_t slots = 0;
            bool kept = record.Primary < moved.size() && moved[record.Primary] != kNoEquipmentSlot;
            for (std::uint32_t mask = record.Slots; kept && mask != 0; mask &= mask - 1)
            {
                const std::size_t old = static_cast<std::size_t>(std::countr_zero(mask));
                kept = old < moved.size() && moved[old] != kNoEquipmentSlot;
                if (kept)
                    slots |= 1u << moved[old];
            }
            if (!kept)
            {
                EndEquipmentRecord(world, wearer, index);
                continue;
            }
            record.Slots = slots;
            record.Primary = moved[record.Primary];
            record.Derivation = EquipmentDerivation::Pending;
        }
    return defined;
}
