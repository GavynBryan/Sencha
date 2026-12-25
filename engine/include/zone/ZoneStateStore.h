#pragma once

#include <core/assets/AssetId.h>
#include <core/identity/Id.h>
#include <core/json/JsonValue.h>
#include <ecs/ComponentTypeId.h>
#include <world/LevelReference.h>
#include <world/build/EntityBuildPackage.h>
#include <world/serialization/EntityPatch.h>
#include <zone/ZoneAccount.h>
#include <zone/ZoneCaptureImage.h>
#include <zone/ZoneId.h>
#include <zone/ZoneStateLifetime.h>
#include <zone/ZoneStateLists.h>
#include <zone/ZoneStateScope.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class ComponentSerializerRegistry;

// One zone's durable state, as a save holds it.
struct DurableZoneState
{
    ZoneId Zone;
    // destroyed, changed, and any list this build does not read, as read.
    EncodedZoneLists Lists;
    // The `held` list: records held by this zone's entities.
    EncodedZoneLists Held;
};

struct DurableLevelState
{
    LevelReference Level;
    std::vector<DurableZoneState> Zones;
};

// A run-time entity its zone keeps, as its `gained` member.
struct GainedEntityState
{
    // Invalid for a member of a form this build does not make, which is kept as read.
    PersistentEntityId Id;
    ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
    GainedZoneMember Member;

    friend bool operator==(const GainedEntityState&, const GainedEntityState&) = default;
};

struct AuthoredEntityState
{
    PersistentEntityId Id;
    ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
    // What a capture diffs this entity against: by default its Saved components.
    std::vector<AuthoredComponent> Baseline;
    // Its rows as they match its kept patch; none when unknown.
    ZoneCaptureImage Image;
    // False for one this import did not make (destroyed, held elsewhere, or alive already).
    bool Made = false;
};

// An authored entity another zone of the level made, as the zone holding it knows it.
struct MovedMemberState
{
    ZoneId Origin;
    ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
};

// A resident authored entity as a capture reads it; both null when the store has no baseline for it.
struct ResidentEntityState
{
    const std::vector<AuthoredComponent>* Baseline = nullptr;
    ZoneCaptureImage* Image = nullptr;
};

// World resource LoadedLevel installs.
struct ZoneStateSerialization
{
    const ComponentSerializerRegistry* Serializers = nullptr;
    SceneSerializationContext* Context = nullptr;
    // What a spawn of the scene builds, for a gained member saved from its source; nothing when it does not resolve.
    std::function<std::optional<EntityBuildPackage>(AssetId)> SourcePackage = {};
};

enum class ZoneCapture : std::uint8_t
{
    // The zone stays; what it authored stays known.
    Live,
    // The zone is leaving: what is forgotten at detach goes, and so does the
    // authored set, which the next import restates.
    Detach,
};

// How each zone of each level deviates from its cooked scene, keyed by
// persistent identity: docs/plans/runtime-stable-identity.md.
class ZoneStateStore
{
public:
    // Set through SavedGames::KeepLevelState.
    void KeepLevelState(bool keeps = true) { KeepsLevelState_ = keeps; }
    [[nodiscard]] bool KeepsLevelState() const { return KeepsLevelState_; }

    [[nodiscard]] ZoneStateScope Scope(const LevelReference& level, ZoneId zone);
    [[nodiscard]] ZoneStateLevelId Level(const LevelReference& level);

    // At import, with every entity the cooked scene authored, those this import
    // suppressed included.
    void RecordAuthoredSet(ZoneStateScope scope, std::vector<AuthoredEntityState> authored);

    // While the zone's entities are alive: authored minus live is destroyed.
    void RecordCapture(ZoneStateScope scope, std::span<const PersistentEntityId> live, ZoneCapture capture);

    // An empty patch forgets the entity's.
    void RecordPatch(ZoneStateScope scope, PersistentEntityId id, JsonValue patch);
    void ForgetPatchMember(ZoneStateScope scope, PersistentEntityId id, std::string_view member);

    // The zone's kept entities alive at a capture; members of forms this build does not make stay.
    void RecordGained(ZoneStateScope scope, std::vector<GainedEntityState> gained);
    void ForgetGained(ZoneStateScope scope, PersistentEntityId id);
    // Members of forms this build does not make first, as read, then the rest by id.
    [[nodiscard]] std::span<const GainedEntityState> GainedOf(ZoneStateScope scope) const;
    [[nodiscard]] const GainedEntityState* GainedMemberOf(ZoneStateScope scope, PersistentEntityId id) const;
    // A resident gained member's rows as they match its kept member; kept until the zone detaches or forgets it.
    [[nodiscard]] ZoneCaptureImage* GainedImageOf(ZoneStateScope scope, PersistentEntityId id);
    void RecordGainedImage(ZoneStateScope scope, PersistentEntityId id, ZoneCaptureImage image);

    // Records the zone's entities held when it left, made again when it imports; `session` ones are never saved.
    void RecordHeld(ZoneStateScope scope, std::vector<ZoneListEntity> durable, std::vector<ZoneListEntity> session);
    [[nodiscard]] std::vector<ZoneListEntity> TakeHeld(ZoneStateScope scope);
    // What TakeHeld would answer, left in place.
    [[nodiscard]] std::vector<ZoneListEntity> HeldOf(ZoneStateScope scope) const;
    // The held records `ids` names go from one zone to another, each still saved or session-only as it was.
    void MoveHeld(ZoneStateScope from, ZoneStateScope to, std::span<const PersistentEntityId> ids);

    // An import into `scope` that never became resident: what it recorded of a residency (the authored set,
    // the members it made) is forgotten, as a detach would, with no capture.
    void AbandonResidency(ZoneStateScope scope);
    // A live authored entity moved between two zones of one level: docs/zone/membership.md, "Saves".
    void RecordTransfer(ZoneStateScope from, ZoneStateScope to, PersistentEntityId id);
    // The zone that holds `id` instead of `origin`, which authored it; invalid while it is at home.
    [[nodiscard]] ZoneId MovedHolderOf(ZoneStateScope origin, PersistentEntityId id) const;
    // Erases `origin`'s pointer to `holder` for `id`, so `origin` makes the entity at home again; false when
    // it points elsewhere or nowhere.
    bool ForgetMovedPointer(ZoneStateScope origin, PersistentEntityId id, ZoneId holder);
    // At import, for each member the holder made.
    void RecordMovedMemberMade(ZoneStateScope holder, PersistentEntityId id, MovedMemberState member);
    // Nullopt for an entity the zone authored or keeps.
    [[nodiscard]] std::optional<MovedMemberState> MovedMemberOf(ZoneStateScope holder, PersistentEntityId id) const;
    // Every member another zone authored that `holder` holds alive now, ascending.
    [[nodiscard]] std::vector<PersistentEntityId> MovedMembersOf(ZoneStateScope holder) const;
    // An authored entity at home that its zone holds as a member from now on, so its record can leave
    // while the zone is away: docs/zone/hunting.md.
    void HoldAtHome(ZoneStateScope origin, PersistentEntityId id);
    // A gained member, as rewritten, goes from one holder to another, keeping its lifetime; an authored
    // one's origin then points at `to`. False when `from` has no such member.
    bool MoveMember(ZoneStateScope from, ZoneStateScope to, PersistentEntityId id, GainedZoneMember member);

    // A hunter whose record `holder` holds while it is away: docs/zone/hunting.md. Replaces its entry.
    void RecordHunt(ZoneStateScope holder, HuntingZoneEntry hunt, ZoneStateForgetting forgotten);
    void ForgetHunt(ZoneStateScope holder, PersistentEntityId id);
    // Every hunt of `level`, by holder zone, then id.
    [[nodiscard]] std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>> HuntsOf(ZoneStateLevelId level) const;
    void HuntsOf(ZoneStateLevelId level, std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>>& out) const;
    // Null for no hunt; valid until the store next changes.
    [[nodiscard]] const HuntingZoneEntry* HuntOf(ZoneStateScope holder, PersistentEntityId id) const;
    // The lifetime its hunt was recorded with; Never for no hunt.
    [[nodiscard]] ZoneStateForgetting HuntForgetting(ZoneStateScope holder, PersistentEntityId id) const;

    // While the zone is resident.
    [[nodiscard]] bool IsAuthoredBy(ZoneStateScope scope, PersistentEntityId id) const;
    // Whether a zone of any level authored `id`, as against a prefab's own ids: some zone's import authored
    // it, or made it as a member another zone authored, since this store was last cleared or installed.
    // A lookup; no record is read.
    [[nodiscard]] bool IsZoneAuthored(PersistentEntityId id) const;

    // The zone's sensors and what was inside each at a capture; each pair is forgotten with its sensor.
    void RecordOccupied(ZoneStateScope scope, std::vector<SensorSeed> pairs);
    [[nodiscard]] std::vector<SensorSeed> OccupiedOf(ZoneStateScope scope) const;

    // Ascending: authored minus `live` while the zone is resident, else what it records destroyed or pointed.
    [[nodiscard]] std::vector<PersistentEntityId> AbsentAuthored(ZoneStateScope scope,
                                                                 std::span<const PersistentEntityId> live) const;

    // On a machine that is not the authority, what the authority said of a zone of the world it serves.
    void RecordAccount(ZoneId zone, ZoneAccount account);
    // An account verb: `update.Absent` replaces the zone's absent ids, `update.Moved` is added in place of
    // any member with its id, and the members `update.Left` names are dropped.
    void UpdateAccount(ZoneId zone, const ZoneAccount& update);
    void ForgetAccount(ZoneId zone);
    // Null for a zone with no account.
    [[nodiscard]] const ZoneAccount* AccountOf(ZoneId zone) const;

    [[nodiscard]] bool IsRecordedDestroyed(ZoneStateScope scope, PersistentEntityId id) const;
    [[nodiscard]] std::size_t RecordedDestroyedCount(ZoneStateScope scope) const;
    // Over every zone of the level, in no order. Reads each zone's kept record.
    [[nodiscard]] std::vector<PersistentEntityId> RecordedDestroyedIn(const LevelReference& level) const;
    // Never for an entity this store has no record of.
    [[nodiscard]] ZoneStateForgetting ForgettingOf(ZoneStateScope scope, PersistentEntityId id) const;
    [[nodiscard]] const JsonValue* PatchOf(ZoneStateScope scope, PersistentEntityId id) const;
    // Null unless the zone's current residency authored the entity, and for one forgotten at detach.
    [[nodiscard]] const std::vector<AuthoredComponent>* BaselineOf(ZoneStateScope scope, PersistentEntityId id) const;
    [[nodiscard]] ResidentEntityState ResidentOf(ZoneStateScope scope, PersistentEntityId id);

    [[nodiscard]] const LevelReference* LevelOf(ZoneStateLevelId level) const;

    void ForgetLevel(const LevelReference& level);
    void Clear()
    {
        Zones_.clear();
        Accounts_.clear();
        HuntingZones_.clear();
        ZoneAuthored_.clear();
    }

    // Sorted by level, then zone; a zone unchanged since the last export is the same blob.
    [[nodiscard]] std::vector<DurableLevelState> ExportDurable() const;
    // Replaces everything with `durable`; each zone is read when it next imports.
    void Install(std::span<const DurableLevelState> durable);

private:
    struct ScopeKey
    {
        std::uint32_t Level = 0;
        std::uint64_t Zone = 0;
        friend bool operator==(const ScopeKey&, const ScopeKey&) = default;
    };

    struct ScopeKeyHash
    {
        std::size_t operator()(const ScopeKey& key) const
        {
            return static_cast<std::size_t>(key.Zone * 1099511628211ull ^ key.Level);
        }
    };

    struct AuthoredRecord
    {
        ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
        std::vector<AuthoredComponent> Baseline;
        ZoneCaptureImage Image;
        bool Made = false;
    };

    struct MovedRecord
    {
        ZoneId Holder;
        // The entity's own lifetime, which a record of its destruction keeps.
        ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
        // The pointer's: session-only in a game that keeps no level state, since no member is written.
        ZoneStateForgetting Kept = ZoneStateForgetting::Never;
        friend bool operator==(const MovedRecord&, const MovedRecord&) = default;
    };

    struct PatchRecord
    {
        ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
        JsonValue Patch;
    };

    struct HuntingRecord
    {
        ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
        HuntingZoneEntry Entry;
        friend bool operator==(const HuntingRecord&, const HuntingRecord&) = default;
    };

    struct OccupiedRecord
    {
        ZoneStateForgetting Forgotten = ZoneStateForgetting::Never;
        SensorSeed Pair;
        friend bool operator==(const OccupiedRecord&, const OccupiedRecord&) = default;
    };

    // Parsed while resident or holding what a save does not keep; otherwise only Encoded.
    struct ZoneRecord
    {
        bool Parsed = true;
        std::unordered_map<std::uint64_t, AuthoredRecord> Authored;
        std::unordered_map<std::uint64_t, ZoneStateForgetting> Destroyed;
        std::unordered_map<std::uint64_t, PatchRecord> Patches;
        std::vector<GainedEntityState> Gained;
        std::unordered_map<std::uint64_t, ZoneCaptureImage> GainedImages;
        std::vector<OccupiedRecord> Occupied;
        // Authored here, held by another zone.
        std::unordered_map<std::uint64_t, MovedRecord> Moved;
        // While resident: alive here, authored by another zone.
        std::unordered_map<std::uint64_t, MovedMemberState> Holding;
        // By id; a record that has any stays parsed.
        std::vector<HuntingRecord> Hunting;
        std::vector<ZoneStateList> Carried;
        // The never-forgotten part as a save holds it; null when stale or empty.
        EncodedZoneLists Encoded;
        // While the zone is away: the `held` list a save holds, and the records no save holds.
        EncodedZoneLists Held;
        EncodedZoneLists SessionHeld;
    };

    [[nodiscard]] static ScopeKey KeyOf(ZoneStateScope scope) { return { scope.Level.Value, scope.Zone.Value }; }
    [[nodiscard]] ZoneStateLevelId FindLevel(const LevelReference& level) const;
    [[nodiscard]] ZoneRecord* Find(ZoneStateScope scope) const;
    [[nodiscard]] ZoneRecord& Open(ZoneStateScope scope);
    static void RecordDestroyed(ZoneRecord& record, std::span<const PersistentEntityId> live, bool detaching);
    void SettleHolding(ZoneRecord& record, ZoneStateScope scope, std::span<const PersistentEntityId> live,
                       bool detaching);
    static void Parse(ZoneRecord& record);
    [[nodiscard]] static EncodedZoneLists Encode(const ZoneRecord& record);
    static void Close(ZoneRecord& record);
    void IndexHunting(ScopeKey key, bool hunting);
    // The origin's pointer to the zone holding a moved entity: the one write,
    // kept only for the session in a game that keeps no level state.
    void PointAt(ZoneRecord& origin, PersistentEntityId id, ZoneId holder, ZoneStateForgetting forgotten);

    std::vector<LevelReference> Levels_;
    mutable std::unordered_map<ScopeKey, ZoneRecord, ScopeKeyHash> Zones_;
    std::unordered_map<std::uint64_t, ZoneAccount> Accounts_;
    // The zones holding a hunt, ascending by level, then zone.
    std::vector<ScopeKey> HuntingZones_;
    // Every id a zone import authored or made as another zone's, so far: bounded by the content imported.
    std::unordered_set<std::uint64_t> ZoneAuthored_;
    bool KeepsLevelState_ = false;
};
