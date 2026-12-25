#include <zone/ZoneStateStore.h>

#include <core/json/JsonEquals.h>
#include <zone/WorldPartitionIds.h>

#include <algorithm>
#include <iterator>
#include <unordered_set>
#include <utility>

namespace
{
    std::vector<ZoneListEntity> HeldIn(const EncodedZoneLists& encoded)
    {
        std::vector<ZoneListEntity> records;
        const std::optional<std::vector<ZoneStateList>> lists =
            encoded != nullptr ? DecodeZoneLists(*encoded) : std::nullopt;
        if (lists.has_value())
            for (const ZoneStateList& list : *lists)
                if (list.Name == kHeldZoneList && list.Version <= kZoneListVersion)
                    if (std::optional<std::vector<ZoneListEntity>> entities = DecodeEntityList(list.Payload))
                        std::ranges::move(*entities, std::back_inserter(records));
        return records;
    }

    void AppendHeld(EncodedZoneLists& encoded, std::vector<ZoneListEntity> records)
    {
        if (records.empty())
            return;
        std::vector<ZoneListEntity> held = HeldIn(encoded);
        std::ranges::move(records, std::back_inserter(held));
        const ZoneStateList list{ std::string(kHeldZoneList), kZoneListVersion, EncodeEntityList(held) };
        encoded = EncodeZoneLists(std::span(&list, 1));
    }

    bool HoldsHunting(const EncodedZoneLists& encoded)
    {
        const std::optional<std::vector<ZoneStateList>> lists =
            encoded != nullptr ? DecodeZoneLists(*encoded) : std::nullopt;
        return lists.has_value()
            && std::ranges::any_of(*lists, [](const ZoneStateList& list) { return list.Name == kHuntingZoneList; });
    }

    void SortGained(std::vector<GainedEntityState>& gained)
    {
        std::ranges::stable_sort(gained, [](const GainedEntityState& a, const GainedEntityState& b) {
            return a.Id.IsValid() != b.Id.IsValid() ? !a.Id.IsValid() : a.Id.Value < b.Id.Value;
        });
    }
}

ZoneStateLevelId ZoneStateStore::FindLevel(const LevelReference& level) const
{
    const auto found = std::ranges::find(Levels_, level);
    return found != Levels_.end() ? ZoneStateLevelId{ static_cast<std::uint32_t>(found - Levels_.begin()) + 1 }
                                  : ZoneStateLevelId{};
}

ZoneStateLevelId ZoneStateStore::Level(const LevelReference& level)
{
    ZoneStateLevelId id = FindLevel(level);
    if (!id.IsValid())
    {
        Levels_.push_back(level);
        id = ZoneStateLevelId{ static_cast<std::uint32_t>(Levels_.size()) };
    }
    return id;
}

ZoneStateScope ZoneStateStore::Scope(const LevelReference& level, ZoneId zone)
{
    return ZoneStateScope{ Level(level), zone };
}

const LevelReference* ZoneStateStore::LevelOf(ZoneStateLevelId level) const
{
    return level.IsValid() && level.Value <= Levels_.size() ? &Levels_[level.Value - 1] : nullptr;
}

void ZoneStateStore::Parse(ZoneRecord& record)
{
    if (record.Parsed)
        return;
    record.Parsed = true;
    if (record.Encoded == nullptr)
        return;
    std::optional<std::vector<ZoneStateList>> lists = DecodeZoneLists(*record.Encoded);
    if (!lists.has_value())
        return;
    for (ZoneStateList& list : *lists)
    {
        if (list.Name == kDestroyedZoneList && list.Version <= kZoneListVersion)
        {
            if (const std::optional<std::vector<PersistentEntityId>> ids = DecodeIdList(list.Payload))
            {
                for (const PersistentEntityId id : *ids)
                    record.Destroyed.emplace(id.Value, ZoneStateForgetting::Never);
                continue;
            }
        }
        else if (list.Name == kChangedZoneList && list.Version <= kZoneListVersion)
        {
            if (std::optional<std::vector<ZoneListEntity>> changed = DecodeEntityList(list.Payload))
            {
                for (ZoneListEntity& entity : *changed)
                    record.Patches.insert_or_assign(entity.Id.Value,
                                                    PatchRecord{ ZoneStateForgetting::Never, std::move(entity.Value) });
                continue;
            }
        }
        else if (list.Name == kOccupiedZoneList && list.Version <= kZoneListVersion)
        {
            if (const std::optional<std::vector<SensorSeed>> pairs = DecodeOccupiedList(list.Payload))
            {
                for (const SensorSeed& pair : *pairs)
                    record.Occupied.push_back(OccupiedRecord{ ZoneStateForgetting::Never, pair });
                continue;
            }
        }
        else if (list.Name == kMovedZoneList && list.Version <= kZoneListVersion)
        {
            if (const std::optional<std::vector<MovedZonePointer>> pointers = DecodeMovedList(list.Payload))
            {
                for (const MovedZonePointer& pointer : *pointers)
                    record.Moved.insert_or_assign(pointer.Id.Value, MovedRecord{ pointer.Holder });
                continue;
            }
        }
        else if (list.Name == kHuntingZoneList && list.Version <= kZoneListVersion)
        {
            if (const std::optional<std::vector<HuntingZoneEntry>> hunts = DecodeHuntingList(list.Payload))
            {
                for (const HuntingZoneEntry& hunt : *hunts)
                    record.Hunting.push_back(HuntingRecord{ ZoneStateForgetting::Never, hunt });
                std::ranges::sort(record.Hunting, {}, [](const HuntingRecord& entry) { return entry.Entry.Id.Value; });
                continue;
            }
        }
        else if (list.Name == kGainedZoneList && list.Version <= kZoneListVersion)
        {
            if (std::optional<std::vector<GainedZoneMember>> members = DecodeGainedList(list.Payload))
            {
                for (GainedZoneMember& member : *members)
                {
                    const std::optional<PersistentEntityId> id =
                        IsMadeGainedForm(member.Form) ? GainedMemberId(member.Payload) : std::nullopt;
                    record.Gained.push_back(GainedEntityState{ id.value_or(PersistentEntityId{}),
                                                               ZoneStateForgetting::Never, std::move(member) });
                }
                SortGained(record.Gained);
                continue;
            }
        }
        record.Carried.push_back(std::move(list));
    }
}

EncodedZoneLists ZoneStateStore::Encode(const ZoneRecord& record)
{
    std::vector<PersistentEntityId> destroyed;
    for (const auto& [id, forgotten] : record.Destroyed)
        if (forgotten == ZoneStateForgetting::Never)
            destroyed.push_back(PersistentEntityId{ id });
    std::vector<ZoneListEntity> changed;
    for (const auto& [id, patched] : record.Patches)
        if (patched.Forgotten == ZoneStateForgetting::Never)
            changed.push_back(ZoneListEntity{ PersistentEntityId{ id }, patched.Patch });
    std::vector<GainedZoneMember> gained;
    for (const GainedEntityState& member : record.Gained)
        if (member.Forgotten == ZoneStateForgetting::Never)
            gained.push_back(member.Member);
    std::vector<SensorSeed> occupied;
    for (const OccupiedRecord& entry : record.Occupied)
        if (entry.Forgotten == ZoneStateForgetting::Never)
            occupied.push_back(entry.Pair);
    std::vector<MovedZonePointer> moved;
    for (const auto& [id, pointer] : record.Moved)
        if (pointer.Kept == ZoneStateForgetting::Never)
            moved.push_back(MovedZonePointer{ PersistentEntityId{ id }, pointer.Holder });
    std::vector<HuntingZoneEntry> hunting;
    for (const HuntingRecord& entry : record.Hunting)
        if (entry.Forgotten == ZoneStateForgetting::Never)
            hunting.push_back(entry.Entry);
    if (destroyed.empty() && changed.empty() && gained.empty() && occupied.empty() && moved.empty()
        && hunting.empty() && record.Carried.empty())
        return nullptr;
    std::ranges::sort(moved, {}, [](const MovedZonePointer& pointer) { return pointer.Id.Value; });
    std::ranges::sort(destroyed, {}, &PersistentEntityId::Value);
    std::ranges::sort(changed, {}, [](const ZoneListEntity& entity) { return entity.Id.Value; });
    std::vector<ZoneStateList> lists;
    if (!destroyed.empty())
        lists.push_back({ std::string(kDestroyedZoneList), kZoneListVersion, EncodeIdList(destroyed) });
    if (!changed.empty())
        lists.push_back({ std::string(kChangedZoneList), kZoneListVersion, EncodeEntityList(changed) });
    if (!gained.empty())
        lists.push_back({ std::string(kGainedZoneList), kZoneListVersion, EncodeGainedList(gained) });
    if (!occupied.empty())
        lists.push_back({ std::string(kOccupiedZoneList), kZoneListVersion, EncodeOccupiedList(occupied) });
    if (!moved.empty())
        lists.push_back({ std::string(kMovedZoneList), kZoneListVersion, EncodeMovedList(moved) });
    if (!hunting.empty())
        lists.push_back({ std::string(kHuntingZoneList), kZoneListVersion, EncodeHuntingList(hunting) });
    lists.insert(lists.end(), record.Carried.begin(), record.Carried.end());
    return EncodeZoneLists(lists);
}

void ZoneStateStore::Close(ZoneRecord& record)
{
    const bool sessionOnly =
        std::ranges::any_of(record.Destroyed, [](const auto& entry) { return entry.second != ZoneStateForgetting::Never; })
        || std::ranges::any_of(record.Patches,
                               [](const auto& entry) { return entry.second.Forgotten != ZoneStateForgetting::Never; })
        || std::ranges::any_of(record.Gained,
                               [](const GainedEntityState& member) { return member.Forgotten != ZoneStateForgetting::Never; })
        || std::ranges::any_of(record.Occupied,
                               [](const OccupiedRecord& entry) { return entry.Forgotten != ZoneStateForgetting::Never; })
        || std::ranges::any_of(record.Moved,
                               [](const auto& entry) { return entry.second.Kept != ZoneStateForgetting::Never; });
    if (sessionOnly || !record.Hunting.empty())
        return;
    if (record.Encoded == nullptr)
        record.Encoded = Encode(record);
    record.Destroyed.clear();
    record.Patches.clear();
    record.Gained.clear();
    record.Occupied.clear();
    record.Moved.clear();
    record.Carried.clear();
    record.Parsed = false;
}

ZoneStateStore::ZoneRecord* ZoneStateStore::Find(ZoneStateScope scope) const
{
    const auto found = Zones_.find(KeyOf(scope));
    if (found == Zones_.end())
        return nullptr;
    Parse(found->second);
    return &found->second;
}

ZoneStateStore::ZoneRecord& ZoneStateStore::Open(ZoneStateScope scope)
{
    ZoneRecord& record = Zones_[KeyOf(scope)];
    Parse(record);
    return record;
}

void ZoneStateStore::RecordAuthoredSet(ZoneStateScope scope, std::vector<AuthoredEntityState> authored)
{
    if (!scope.IsValid())
        return;
    ZoneRecord& record = Open(scope);
    record.Authored.clear();
    record.Authored.reserve(authored.size());
    for (AuthoredEntityState& entity : authored)
        if (entity.Id.IsValid())
            ZoneAuthored_.insert(entity.Id.Value);
    for (AuthoredEntityState& entity : authored)
        if (entity.Id.IsValid())
            record.Authored.insert_or_assign(
                entity.Id.Value,
                AuthoredRecord{ entity.Forgotten, std::move(entity.Baseline), std::move(entity.Image), entity.Made });
}

void ZoneStateStore::RecordDestroyed(ZoneRecord& record, std::span<const PersistentEntityId> live, bool detaching)
{
    const bool everyAuthoredLive =
        static_cast<std::size_t>(std::ranges::count_if(
            live, [&](PersistentEntityId id) { return record.Authored.contains(id.Value); }))
        == record.Authored.size();
    std::unordered_map<std::uint64_t, ZoneStateForgetting> destroyed;
    if (!everyAuthoredLive)
    {
        std::unordered_set<std::uint64_t> liveSet;
        liveSet.reserve(live.size());
        for (const PersistentEntityId id : live)
            liveSet.insert(id.Value);
        for (const auto& [authored, entity] : record.Authored)
            if (!liveSet.contains(authored) && !record.Moved.contains(authored)
                && !(detaching && entity.Forgotten == ZoneStateForgetting::AtDetach))
                destroyed.emplace(authored, entity.Forgotten);
    }
    if (destroyed != record.Destroyed)
    {
        record.Destroyed = std::move(destroyed);
        record.Encoded = nullptr;
    }
    const std::size_t erased = std::erase_if(record.Patches, [&](const auto& entry) {
        return !record.Authored.contains(entry.first) || record.Destroyed.contains(entry.first)
            || (detaching && entry.second.Forgotten == ZoneStateForgetting::AtDetach);
    });
    if (erased > 0)
        record.Encoded = nullptr;
}

void ZoneStateStore::RecordCapture(ZoneStateScope scope, std::span<const PersistentEntityId> live,
                                   ZoneCapture capture)
{
    ZoneRecord* found = Find(scope);
    if (found == nullptr)
        return;
    ZoneRecord& record = *found;
    const bool detaching = capture == ZoneCapture::Detach;
    if (!record.Holding.empty())
        SettleHolding(record, scope, live, detaching);
    if (!record.Authored.empty())
        RecordDestroyed(record, live, detaching);
    if (detaching
        && std::erase_if(record.Occupied,
                         [](const OccupiedRecord& entry) { return entry.Forgotten == ZoneStateForgetting::AtDetach; })
            > 0)
        record.Encoded = nullptr;
    if (detaching)
    {
        record.Authored.clear();
        record.GainedImages.clear();
        Close(record);
        if (!record.Parsed && record.Encoded == nullptr && record.Held == nullptr && record.SessionHeld == nullptr)
            Zones_.erase(KeyOf(scope));
    }
}

void ZoneStateStore::SettleHolding(ZoneRecord& record, ZoneStateScope scope, std::span<const PersistentEntityId> live,
                                   bool detaching)
{
    std::unordered_set<std::uint64_t> liveSet;
    liveSet.reserve(live.size());
    for (const PersistentEntityId id : live)
        liveSet.insert(id.Value);
    for (auto held = record.Holding.begin(); held != record.Holding.end();)
    {
        const auto [id, member] = *held;
        ZoneRecord* home = Find(ZoneStateScope{ scope.Level, member.Origin });
        const bool pointsHere = home != nullptr && home->Moved.contains(id) && home->Moved.at(id).Holder == scope.Zone;
        const bool alive = liveSet.contains(id);
        const bool written = std::ranges::any_of(record.Gained, [&](const GainedEntityState& gained) {
            return gained.Id.Value == id && gained.Member.Form == kMovedGainedForm;
        });
        if (pointsHere && (!alive || (detaching && !written)))
        {
            home->Moved.erase(id);
            // Gone while this zone held it: destroyed here. An at_detach one stays destroyed only
            // while its origin is resident, since that origin's detach is what forgets it.
            if (!alive && (member.Forgotten != ZoneStateForgetting::AtDetach || !home->Authored.empty()))
                home->Destroyed.insert_or_assign(id, member.Forgotten);
            // Forgotten rather than destroyed: the origin's residency stops counting it, and its next import makes it.
            if (alive)
                home->Authored.erase(id);
            home->Encoded = nullptr;
        }
        held = alive ? std::next(held) : record.Holding.erase(held);
    }
    if (detaching)
        record.Holding.clear();
}

void ZoneStateStore::RecordTransfer(ZoneStateScope from, ZoneStateScope to, PersistentEntityId id)
{
    if (!from.IsValid() || !to.IsValid() || from.Level != to.Level || from.Zone == to.Zone || !id.IsValid())
        return;
    ZoneRecord* leaving = Find(from);
    if (leaving == nullptr)
        return;
    MovedMemberState member;
    if (const auto held = leaving->Holding.find(id.Value); held != leaving->Holding.end())
    {
        member = held->second;
        leaving->Holding.erase(held);
        ForgetGained(from, id);
    }
    else if (const auto authored = leaving->Authored.find(id.Value);
             authored != leaving->Authored.end() && authored->second.Made)
        member = MovedMemberState{ from.Zone, authored->second.Forgotten };
    else
        return;

    ZoneRecord& home = Open(ZoneStateScope{ from.Level, member.Origin });
    home.Encoded = nullptr;
    if (to.Zone == member.Origin)
    {
        const auto authored = home.Authored.find(id.Value);
        if (authored != home.Authored.end() && authored->second.Made
            && authored->second.Forgotten != ZoneStateForgetting::AtDetach)
        {
            home.Moved.erase(id.Value);
            authored->second.Image = {};
            return;
        }
    }
    PointAt(home, id, to.Zone, member.Forgotten);
    Open(to).Holding.insert_or_assign(id.Value, member);
}

void ZoneStateStore::PointAt(ZoneRecord& origin, PersistentEntityId id, ZoneId holder, ZoneStateForgetting forgotten)
{
    const ZoneStateForgetting kept =
        KeepsLevelState_ || forgotten != ZoneStateForgetting::Never ? forgotten : ZoneStateForgetting::AtRestore;
    origin.Moved.insert_or_assign(id.Value, MovedRecord{ holder, forgotten, kept });
    origin.Patches.erase(id.Value);
    origin.Destroyed.erase(id.Value);
    origin.Encoded = nullptr;
}

void ZoneStateStore::HoldAtHome(ZoneStateScope origin, PersistentEntityId id)
{
    ZoneRecord* record = Find(origin);
    if (record == nullptr || !id.IsValid())
        return;
    const auto authored = record->Authored.find(id.Value);
    if (authored == record->Authored.end() || !authored->second.Made)
        return;
    const MovedMemberState member{ origin.Zone, authored->second.Forgotten };
    PointAt(*record, id, origin.Zone, member.Forgotten);
    authored->second.Made = false;
    authored->second.Image = {};
    record->Holding.insert_or_assign(id.Value, member);
}

bool ZoneStateStore::MoveMember(ZoneStateScope from, ZoneStateScope to, PersistentEntityId id, GainedZoneMember member)
{
    if (!from.IsValid() || !to.IsValid() || from.Level != to.Level || !id.IsValid())
        return false;
    ZoneRecord* leaving = Find(from);
    if (leaving == nullptr)
        return false;
    const auto found = std::ranges::find(leaving->Gained, id, &GainedEntityState::Id);
    if (found == leaving->Gained.end())
        return false;
    const ZoneStateForgetting forgotten = found->Forgotten;
    leaving->Gained.erase(found);
    leaving->GainedImages.erase(id.Value);
    leaving->Holding.erase(id.Value);
    leaving->Encoded = nullptr;

    if (member.Form == kMovedGainedForm)
        if (const std::optional<MovedGainedMember> moved = DecodeMovedGainedMember(member.Payload);
            moved.has_value() && moved->Origin.has_value())
        {
            ZoneRecord& authoring = Open(ZoneStateScope{ from.Level, *moved->Origin });
            const auto pointer = authoring.Moved.find(id.Value);
            PointAt(authoring, id, to.Zone, pointer != authoring.Moved.end() ? pointer->second.Forgotten : forgotten);
        }

    ZoneRecord& arriving = Open(to);
    std::erase_if(arriving.Gained, [&](const GainedEntityState& gained) { return gained.Id == id; });
    arriving.Gained.push_back(GainedEntityState{ id, forgotten, std::move(member) });
    SortGained(arriving.Gained);
    arriving.Encoded = nullptr;
    return true;
}

void ZoneStateStore::IndexHunting(ScopeKey key, bool hunting)
{
    const auto order = [](const ScopeKey& a, const ScopeKey& b) {
        return a.Level != b.Level ? a.Level < b.Level : a.Zone < b.Zone;
    };
    const auto at = std::ranges::lower_bound(HuntingZones_, key, order);
    const bool listed = at != HuntingZones_.end() && *at == key;
    if (hunting && !listed)
        HuntingZones_.insert(at, key);
    else if (!hunting && listed)
        HuntingZones_.erase(at);
}

void ZoneStateStore::RecordHunt(ZoneStateScope holder, HuntingZoneEntry hunt, ZoneStateForgetting forgotten)
{
    if (!holder.IsValid() || !hunt.Id.IsValid())
        return;
    ZoneRecord& record = Open(holder);
    const auto at = std::ranges::lower_bound(record.Hunting, hunt.Id.Value, {},
                                             [](const HuntingRecord& entry) { return entry.Entry.Id.Value; });
    const HuntingRecord entry{ forgotten, hunt };
    if (at != record.Hunting.end() && at->Entry.Id == hunt.Id)
    {
        if (*at == entry)
            return;
        *at = entry;
    }
    else
        record.Hunting.insert(at, entry);
    record.Encoded = nullptr;
    IndexHunting(KeyOf(holder), true);
}

void ZoneStateStore::ForgetHunt(ZoneStateScope holder, PersistentEntityId id)
{
    ZoneRecord* record = Find(holder);
    if (record == nullptr
        || std::erase_if(record->Hunting, [&](const HuntingRecord& entry) { return entry.Entry.Id == id; }) == 0)
        return;
    record->Encoded = nullptr;
    if (record->Hunting.empty())
        IndexHunting(KeyOf(holder), false);
}

std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>> ZoneStateStore::HuntsOf(ZoneStateLevelId level) const
{
    std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>> hunts;
    HuntsOf(level, hunts);
    return hunts;
}

void ZoneStateStore::HuntsOf(ZoneStateLevelId level, std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>>& out) const
{
    out.clear();
    for (const ScopeKey& key : HuntingZones_)
    {
        if (key.Level != level.Value)
            continue;
        const ZoneStateScope holder{ ZoneStateLevelId{ key.Level }, ZoneId{ key.Zone } };
        if (const ZoneRecord* record = Find(holder))
            for (const HuntingRecord& entry : record->Hunting)
                out.emplace_back(holder, entry.Entry);
    }
}

const HuntingZoneEntry* ZoneStateStore::HuntOf(ZoneStateScope holder, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(holder);
    if (record == nullptr)
        return nullptr;
    const auto found = std::ranges::find(record->Hunting, id, [](const HuntingRecord& entry) { return entry.Entry.Id; });
    return found != record->Hunting.end() ? &found->Entry : nullptr;
}

ZoneStateForgetting ZoneStateStore::HuntForgetting(ZoneStateScope holder, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(holder);
    if (record == nullptr)
        return ZoneStateForgetting::Never;
    const auto found = std::ranges::find(record->Hunting, id, [](const HuntingRecord& entry) { return entry.Entry.Id; });
    return found != record->Hunting.end() ? found->Forgotten : ZoneStateForgetting::Never;
}

ZoneId ZoneStateStore::MovedHolderOf(ZoneStateScope origin, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(origin);
    if (record == nullptr)
        return {};
    const auto found = record->Moved.find(id.Value);
    return found != record->Moved.end() ? found->second.Holder : ZoneId{};
}

void ZoneStateStore::AbandonResidency(ZoneStateScope scope)
{
    ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return;
    record->Authored.clear();
    record->Holding.clear();
    record->GainedImages.clear();
    Close(*record);
    if (!record->Parsed && record->Encoded == nullptr && record->Held == nullptr && record->SessionHeld == nullptr)
        Zones_.erase(KeyOf(scope));
}

bool ZoneStateStore::ForgetMovedPointer(ZoneStateScope origin, PersistentEntityId id, ZoneId holder)
{
    ZoneRecord* record = Find(origin);
    if (record == nullptr)
        return false;
    const auto found = record->Moved.find(id.Value);
    if (found == record->Moved.end() || found->second.Holder != holder)
        return false;
    record->Moved.erase(found);
    record->Encoded = nullptr;
    return true;
}

void ZoneStateStore::RecordMovedMemberMade(ZoneStateScope holder, PersistentEntityId id, MovedMemberState member)
{
    if (!holder.IsValid() || !id.IsValid())
        return;
    Open(holder).Holding.insert_or_assign(id.Value, member);
    ZoneAuthored_.insert(id.Value);
}

std::optional<MovedMemberState> ZoneStateStore::MovedMemberOf(ZoneStateScope holder, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(holder);
    if (record == nullptr)
        return std::nullopt;
    const auto found = record->Holding.find(id.Value);
    return found != record->Holding.end() ? std::optional(found->second) : std::nullopt;
}

std::vector<PersistentEntityId> ZoneStateStore::MovedMembersOf(ZoneStateScope holder) const
{
    std::vector<PersistentEntityId> ids;
    if (const ZoneRecord* record = Find(holder))
        for (const auto& [id, member] : record->Holding)
            ids.push_back(PersistentEntityId{ id });
    std::ranges::sort(ids, {}, &PersistentEntityId::Value);
    return ids;
}

bool ZoneStateStore::IsAuthoredBy(ZoneStateScope scope, PersistentEntityId id) const
{
    const ZoneRecord* record = scope.IsValid() ? Find(scope) : nullptr;
    return record != nullptr && record->Authored.contains(id.Value);
}

void ZoneStateStore::RecordPatch(ZoneStateScope scope, PersistentEntityId id, JsonValue patch)
{
    if (!scope.IsValid() || !id.IsValid())
        return;
    if (!patch.IsObject() || patch.Size() == 0)
    {
        if (ZoneRecord* record = Find(scope); record != nullptr && record->Patches.erase(id.Value) > 0)
            record->Encoded = nullptr;
        return;
    }
    const ZoneStateForgetting forgotten = ForgettingOf(scope, id);
    ZoneRecord& record = Open(scope);
    const auto existing = record.Patches.find(id.Value);
    if (existing != record.Patches.end() && existing->second.Forgotten == forgotten
        && JsonEquals(existing->second.Patch, patch))
        return;
    record.Patches.insert_or_assign(id.Value, PatchRecord{ forgotten, std::move(patch) });
    record.Encoded = nullptr;
}

void ZoneStateStore::ForgetPatchMember(ZoneStateScope scope, PersistentEntityId id, std::string_view member)
{
    ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return;
    const auto found = record->Patches.find(id.Value);
    if (found == record->Patches.end())
        return;
    std::erase_if(found->second.Patch.AsObject(), [&](const auto& entry) { return entry.first == member; });
    if (found->second.Patch.Size() == 0)
        record->Patches.erase(found);
    record->Encoded = nullptr;
}

void ZoneStateStore::RecordGained(ZoneStateScope scope, std::vector<GainedEntityState> gained)
{
    if (!scope.IsValid())
        return;
    ZoneRecord* found = Find(scope);
    if (found == nullptr && gained.empty())
        return;
    ZoneRecord& record = found != nullptr ? *found : Open(scope);
    std::vector<GainedEntityState> members;
    for (const GainedEntityState& member : record.Gained)
        if (!member.Id.IsValid())
            members.push_back(member);
    for (GainedEntityState& member : gained)
        if (member.Id.IsValid())
            members.push_back(std::move(member));
    SortGained(members);
    std::erase_if(record.GainedImages, [&](const auto& entry) {
        return std::ranges::none_of(members, [&](const GainedEntityState& member) { return member.Id.Value == entry.first; });
    });
    if (members == record.Gained)
        return;
    record.Gained = std::move(members);
    record.Encoded = nullptr;
}

void ZoneStateStore::ForgetGained(ZoneStateScope scope, PersistentEntityId id)
{
    ZoneRecord* record = Find(scope);
    if (record == nullptr || !id.IsValid())
        return;
    record->GainedImages.erase(id.Value);
    if (std::erase_if(record->Gained, [&](const GainedEntityState& member) { return member.Id == id; }) > 0)
        record->Encoded = nullptr;
}

const GainedEntityState* ZoneStateStore::GainedMemberOf(ZoneStateScope scope, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(scope);
    if (record == nullptr || !id.IsValid())
        return nullptr;
    const auto found = std::ranges::lower_bound(record->Gained, id, [](PersistentEntityId a, PersistentEntityId b) {
        return a.IsValid() != b.IsValid() ? !a.IsValid() : a.Value < b.Value;
    }, &GainedEntityState::Id);
    return found != record->Gained.end() && found->Id == id ? &*found : nullptr;
}

ZoneCaptureImage* ZoneStateStore::GainedImageOf(ZoneStateScope scope, PersistentEntityId id)
{
    ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return nullptr;
    const auto found = record->GainedImages.find(id.Value);
    return found != record->GainedImages.end() ? &found->second : nullptr;
}

void ZoneStateStore::RecordGainedImage(ZoneStateScope scope, PersistentEntityId id, ZoneCaptureImage image)
{
    if (ZoneRecord* record = Find(scope); record != nullptr && id.IsValid())
        record->GainedImages.insert_or_assign(id.Value, std::move(image));
}

std::span<const GainedEntityState> ZoneStateStore::GainedOf(ZoneStateScope scope) const
{
    const ZoneRecord* record = Find(scope);
    return record != nullptr ? std::span<const GainedEntityState>(record->Gained) : std::span<const GainedEntityState>{};
}

void ZoneStateStore::RecordHeld(ZoneStateScope scope, std::vector<ZoneListEntity> durable,
                                std::vector<ZoneListEntity> session)
{
    if (!scope.IsValid() || (durable.empty() && session.empty()))
        return;
    ZoneRecord& record = Open(scope);
    AppendHeld(record.Held, std::move(durable));
    AppendHeld(record.SessionHeld, std::move(session));
}

std::vector<ZoneListEntity> ZoneStateStore::TakeHeld(ZoneStateScope scope)
{
    ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return {};
    std::vector<ZoneListEntity> records = HeldIn(record->Held);
    std::ranges::move(HeldIn(record->SessionHeld), std::back_inserter(records));
    record->Held = nullptr;
    record->SessionHeld = nullptr;
    return records;
}

std::vector<ZoneListEntity> ZoneStateStore::HeldOf(ZoneStateScope scope) const
{
    const ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return {};
    std::vector<ZoneListEntity> records = HeldIn(record->Held);
    std::ranges::move(HeldIn(record->SessionHeld), std::back_inserter(records));
    return records;
}

void ZoneStateStore::MoveHeld(ZoneStateScope from, ZoneStateScope to, std::span<const PersistentEntityId> ids)
{
    ZoneRecord* leaving = Find(from);
    if (leaving == nullptr || ids.empty() || from == to)
        return;
    const auto split = [&](EncodedZoneLists& encoded) {
        std::vector<ZoneListEntity> staying = HeldIn(encoded);
        std::vector<ZoneListEntity> going;
        for (auto at = staying.begin(); at != staying.end();)
        {
            if (std::ranges::find(ids, at->Id) == ids.end())
            {
                ++at;
                continue;
            }
            going.push_back(std::move(*at));
            at = staying.erase(at);
        }
        if (!going.empty())
        {
            encoded = nullptr;
            AppendHeld(encoded, std::move(staying));
        }
        return going;
    };
    std::vector<ZoneListEntity> durable = split(leaving->Held);
    std::vector<ZoneListEntity> session = split(leaving->SessionHeld);
    RecordHeld(to, std::move(durable), std::move(session));
}

void ZoneStateStore::RecordOccupied(ZoneStateScope scope, std::vector<SensorSeed> pairs)
{
    if (!scope.IsValid())
        return;
    ZoneRecord* found = Find(scope);
    if (found == nullptr && pairs.empty())
        return;
    ZoneRecord& record = found != nullptr ? *found : Open(scope);
    std::ranges::sort(pairs, {}, [](const SensorSeed& pair) { return std::pair(pair.Sensor.Value, pair.Occupant.Value); });
    std::vector<OccupiedRecord> occupied;
    occupied.reserve(pairs.size());
    for (const SensorSeed& pair : pairs)
        occupied.push_back(OccupiedRecord{ ForgettingOf(scope, pair.Sensor), pair });
    if (occupied == record.Occupied)
        return;
    record.Occupied = std::move(occupied);
    record.Encoded = nullptr;
}

std::vector<SensorSeed> ZoneStateStore::OccupiedOf(ZoneStateScope scope) const
{
    std::vector<SensorSeed> pairs;
    if (const ZoneRecord* record = Find(scope))
        for (const OccupiedRecord& entry : record->Occupied)
            pairs.push_back(entry.Pair);
    return pairs;
}

bool ZoneStateStore::IsZoneAuthored(PersistentEntityId id) const
{
    return ZoneAuthored_.contains(id.Value);
}

std::vector<PersistentEntityId> ZoneStateStore::AbsentAuthored(ZoneStateScope scope,
                                                               std::span<const PersistentEntityId> live) const
{
    std::vector<PersistentEntityId> absent;
    const ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return absent;
    if (!record->Authored.empty())
    {
        std::unordered_set<std::uint64_t> alive;
        for (const PersistentEntityId id : live)
            alive.insert(id.Value);
        for (const auto& [id, entity] : record->Authored)
            if (!alive.contains(id))
                absent.push_back(PersistentEntityId{ id });
    }
    else
    {
        for (const auto& [id, forgotten] : record->Destroyed)
            absent.push_back(PersistentEntityId{ id });
        for (const auto& [id, moved] : record->Moved)
            absent.push_back(PersistentEntityId{ id });
    }
    std::ranges::sort(absent, {}, &PersistentEntityId::Value);
    absent.erase(std::unique(absent.begin(), absent.end()), absent.end());
    return absent;
}

void ZoneStateStore::RecordAccount(ZoneId zone, ZoneAccount account)
{
    if (zone.IsValid())
        Accounts_.insert_or_assign(zone.Value, std::move(account));
}

void ZoneStateStore::UpdateAccount(ZoneId zone, const ZoneAccount& update)
{
    if (!zone.IsValid())
        return;
    ZoneAccount& account = Accounts_[zone.Value];
    account.Absent = update.Absent;
    std::unordered_set<std::uint64_t> replaced;
    for (const PersistentEntityId id : update.Left)
        replaced.insert(id.Value);
    for (const std::vector<std::byte>& payload : update.Moved)
        if (const std::optional<PersistentEntityId> id = GainedMemberId(payload))
            replaced.insert(id->Value);
    std::erase_if(account.Moved, [&](const std::vector<std::byte>& payload) {
        const std::optional<PersistentEntityId> id = GainedMemberId(payload);
        return !id.has_value() || replaced.contains(id->Value);
    });
    account.Moved.insert(account.Moved.end(), update.Moved.begin(), update.Moved.end());
}

void ZoneStateStore::ForgetAccount(ZoneId zone)
{
    Accounts_.erase(zone.Value);
}

const ZoneAccount* ZoneStateStore::AccountOf(ZoneId zone) const
{
    const auto found = Accounts_.find(zone.Value);
    return found != Accounts_.end() ? &found->second : nullptr;
}

bool ZoneStateStore::IsRecordedDestroyed(ZoneStateScope scope, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(scope);
    return record != nullptr && record->Destroyed.contains(id.Value);
}

std::size_t ZoneStateStore::RecordedDestroyedCount(ZoneStateScope scope) const
{
    const ZoneRecord* record = Find(scope);
    return record != nullptr ? record->Destroyed.size() : 0;
}

std::vector<PersistentEntityId> ZoneStateStore::RecordedDestroyedIn(const LevelReference& level) const
{
    std::vector<PersistentEntityId> destroyed;
    const ZoneStateLevelId id = FindLevel(level);
    const auto append = [&](const ZoneRecord& record) {
        for (const auto& [entity, forgotten] : record.Destroyed)
            destroyed.push_back(PersistentEntityId{ entity });
    };
    for (const auto& [key, record] : Zones_)
    {
        if (key.Level != id.Value)
            continue;
        if (record.Parsed)
        {
            append(record);
            continue;
        }
        // Read apart, so a zone that is away stays kept as a save holds it.
        ZoneRecord read;
        read.Parsed = false;
        read.Encoded = record.Encoded;
        Parse(read);
        append(read);
    }
    return destroyed;
}

ZoneStateForgetting ZoneStateStore::ForgettingOf(ZoneStateScope scope, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return ZoneStateForgetting::Never;
    if (const auto authored = record->Authored.find(id.Value); authored != record->Authored.end())
        return authored->second.Forgotten;
    if (const auto held = record->Holding.find(id.Value); held != record->Holding.end())
        return held->second.Forgotten;
    if (const auto moved = record->Moved.find(id.Value); moved != record->Moved.end())
        return moved->second.Forgotten;
    if (const auto destroyed = record->Destroyed.find(id.Value); destroyed != record->Destroyed.end())
        return destroyed->second;
    if (const auto patched = record->Patches.find(id.Value); patched != record->Patches.end())
        return patched->second.Forgotten;
    if (const auto gained = std::ranges::find(record->Gained, id, &GainedEntityState::Id); gained != record->Gained.end())
        return gained->Forgotten;
    return ZoneStateForgetting::Never;
}

const JsonValue* ZoneStateStore::PatchOf(ZoneStateScope scope, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return nullptr;
    const auto found = record->Patches.find(id.Value);
    return found != record->Patches.end() ? &found->second.Patch : nullptr;
}

const std::vector<AuthoredComponent>* ZoneStateStore::BaselineOf(ZoneStateScope scope, PersistentEntityId id) const
{
    const ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return nullptr;
    const auto found = record->Authored.find(id.Value);
    return found != record->Authored.end() && found->second.Forgotten != ZoneStateForgetting::AtDetach
        ? &found->second.Baseline
        : nullptr;
}

ResidentEntityState ZoneStateStore::ResidentOf(ZoneStateScope scope, PersistentEntityId id)
{
    ZoneRecord* record = Find(scope);
    if (record == nullptr)
        return {};
    const auto found = record->Authored.find(id.Value);
    if (found == record->Authored.end() || !found->second.Made || found->second.Forgotten == ZoneStateForgetting::AtDetach)
        return {};
    return { &found->second.Baseline, &found->second.Image };
}

void ZoneStateStore::ForgetLevel(const LevelReference& level)
{
    const ZoneStateLevelId id = FindLevel(level);
    std::erase_if(Zones_, [&](const auto& entry) { return entry.first.Level == id.Value; });
    std::erase_if(HuntingZones_, [&](const ScopeKey& key) { return key.Level == id.Value; });
}

std::vector<DurableLevelState> ZoneStateStore::ExportDurable() const
{
    std::vector<std::pair<ScopeKey, const ZoneRecord*>> zones;
    for (auto& [key, record] : Zones_)
    {
        if (record.Parsed && record.Encoded == nullptr)
            record.Encoded = Encode(record);
        if (record.Encoded != nullptr || record.Held != nullptr)
            zones.emplace_back(key, &record);
    }
    const auto levelOrder = [&](std::uint32_t a, std::uint32_t b) {
        const LevelReference& left = Levels_[a - 1];
        const LevelReference& right = Levels_[b - 1];
        return left.Kind != right.Kind ? left.Kind < right.Kind : left.Name < right.Name;
    };
    std::ranges::sort(zones, [&](const auto& a, const auto& b) {
        if (a.first.Level != b.first.Level)
            return levelOrder(a.first.Level, b.first.Level);
        return a.first.Zone < b.first.Zone;
    });
    std::vector<DurableLevelState> durable;
    for (const auto& [key, record] : zones)
    {
        if (durable.empty() || durable.back().Level != Levels_[key.Level - 1])
            durable.push_back(DurableLevelState{ Levels_[key.Level - 1], {} });
        durable.back().Zones.push_back(DurableZoneState{ ZoneId{ key.Zone }, record->Encoded, record->Held });
    }
    return durable;
}

void ZoneStateStore::Install(std::span<const DurableLevelState> durable)
{
    Zones_.clear();
    Accounts_.clear();
    HuntingZones_.clear();
    ZoneAuthored_.clear();
    for (const DurableLevelState& level : durable)
        for (const DurableZoneState& zone : level.Zones)
            if (zone.Lists != nullptr || zone.Held != nullptr)
            {
                const ScopeKey key = KeyOf(Scope(level.Level, zone.Zone));
                ZoneRecord& record = Zones_[key];
                record = ZoneRecord{};
                record.Parsed = false;
                record.Encoded = zone.Lists;
                record.Held = zone.Held;
                if (HoldsHunting(zone.Lists))
                {
                    Parse(record);
                    IndexHunting(key, !record.Hunting.empty());
                }
            }
}
