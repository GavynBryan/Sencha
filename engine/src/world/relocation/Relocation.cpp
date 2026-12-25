#include <world/relocation/Relocation.h>

#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationRules.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/PoseLean.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHierarchy.h>
#include <world/transform/TransformHistory.h>
#include <zone/ZonePlacement.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace
{
    using ComponentRule = RelocationRules::ComponentRule;

    std::span<const ComponentRule> RulesOf(const World& world)
    {
        const RelocationRules* rules = world.TryGetResource<RelocationRules>();
        return rules != nullptr ? rules->ComponentRules() : std::span<const ComponentRule>{};
    }

    std::string_view RefusingName(const World& world, std::span<const ComponentRule> rules,
                                  std::span<const EntityId> group)
    {
        for (const ComponentRule& rule : rules)
            if (rule.Kind == RelocationRuleKind::Refuses)
                for (const EntityId member : group)
                    if (world.HasComponent(member, rule.Component))
                    {
                        const ComponentMeta* meta = world.GetMeta(rule.Component);
                        return meta != nullptr ? meta->Name : std::string_view{ "unnamed component" };
                    }
        return {};
    }

    void RunComponentRules(World& world, std::span<const ComponentRule> rules, std::span<const EntityId> group,
                           const RelocationFrame& frame, RelocationRuleKind stage)
    {
        for (const EntityId member : group)
            for (const ComponentRule& rule : rules)
                if (rule.Kind == stage && world.HasComponent(member, rule.Component))
                    rule.Relocate(rule.Context, world, member, frame);
    }

    FrameRelocations& EnsureFrameRelocations(World& world)
    {
        FrameRelocations* record = world.TryGetResource<FrameRelocations>();
        return record != nullptr ? *record : world.AddResource<FrameRelocations>();
    }

    template <typename Record>
    const Record* FindSerialOf(const std::vector<Record>& records, EntityId entity, std::uint32_t serial)
    {
        const auto found = std::ranges::find_if(
            records, [&](const Record& record) { return record.Entity == entity && record.Serial == serial; });
        return found != records.end() ? &*found : nullptr;
    }

    bool TakesGravityAlong(const World& world, EntityId member, const RigidRelocation& relocation)
    {
        return relocation.GravityCarriedBy && world.IsRegistered<GravityFrame>()
            && world.HasComponent<GravityFrame>(member);
    }

    // Storing a frame snaps it, so a body whose gravity goes along turns by the snapped turn and not the mapping's.
    Transform3f PoseMappingOf(const World& world, EntityId root, const Vec3d& rootPosition,
                              const RigidRelocation& relocation)
    {
        if (!TakesGravityAlong(world, root, relocation))
            return relocation.PoseMapping.value_or(relocation.Mapping);
        const GravityFrame before = GravityFrameOf(world, root);
        const GravityFrame after = CarriedGravityFrame(before, relocation.Mapping.Rotation);
        return MappingTurnedBy(relocation.Mapping, rootPosition,
                               UnitRotationOf(after) * UnitRotationOf(before).Conjugate());
    }

    // Nothing measured in a frame turns in it when the frame itself goes along.
    TurnsInFrame TurnsInOwnFrame(const World& world, EntityId member, const RigidRelocation& relocation,
                                 const Quatf& bodyTurn)
    {
        if (TakesGravityAlong(world, member, relocation))
            return {};
        const GravityFrame frame = GravityFrameOf(world, member);
        return { .Aim = TurnInFrame(frame, relocation.AimRotation.value_or(relocation.Mapping.Rotation)),
                 .Body = TurnInFrame(frame, bodyTurn) };
    }

    // The root comes first.
    std::vector<FrameRelocation> RecordsBeforeMoving(const World& world, const RelocationFrame& frame)
    {
        const EntityId root = frame.Group.front();
        std::vector<FrameRelocation> records;
        records.reserve(frame.Group.size());
        for (std::size_t index = 0; index < frame.Group.size(); ++index)
            records.push_back(FrameRelocation{ .Entity = frame.Group[index],
                                               .Root = root,
                                               .Mapping = frame.Mapping,
                                               .PoseMapping = frame.PoseMapping,
                                               .AimTurnInFrame = frame.Turns[index].Aim,
                                               .Before = ComposeWorldTransform(world, frame.Group[index]),
                                               .Up = frame.RootUpBefore,
                                               .TickFraction = frame.TickFraction });
        return records;
    }

    BodyCrossing BodyCrossingOf(const FrameRelocation& relocation)
    {
        const Vec3d& position = relocation.Before.Position;
        return { .BodyRotationBefore = relocation.Before.Rotation,
                 .MappingRotation = relocation.Mapping.Rotation,
                 .BodyTurn = relocation.PoseMapping.Rotation,
                 .NeedsRighting = NeedsRighting(relocation),
                 .BodyShift = relocation.PoseMapping.TransformPoint(position)
                     - relocation.Mapping.TransformPoint(position) };
    }

    // What a machine told of the crossing leans the body by.
    Quatf LeanTurnOf(const BodyCrossing& crossing)
    {
        return crossing.NeedsRighting ? LeanAfterCrossing(crossing, Transform3f::Identity(), PoseLean{}).Turn
                                      : Quatf::Identity();
    }

    std::uint32_t AdvanceSerial(World& world, EntityId entity, const Quatf& leanTurn)
    {
        if (RelocationSerial* held = world.TryGet<RelocationSerial>(entity))
        {
            AdvanceRelocationSerial(*held, leanTurn);
            return held->Value;
        }
        RelocationSerial first;
        AdvanceRelocationSerial(first, leanTurn);
        world.AddComponent<RelocationSerial>(entity, first);
        return first.Value;
    }

    void AdvanceSerialsAndRecord(World& world, std::vector<FrameRelocation>& records)
    {
        FrameRelocations& record = EnsureFrameRelocations(world);
        for (FrameRelocation& moved : records)
        {
            const BodyCrossing crossing = BodyCrossingOf(moved);
            // What is below the root leans with it.
            const Quatf leanTurn = moved.Entity == moved.Root ? LeanTurnOf(crossing) : Quatf::Identity();
            moved.Serial = world.IsRegistered<RelocationSerial>() ? AdvanceSerial(world, moved.Entity, leanTurn) : 0;
            if (std::as_const(world).TryGetIfRegistered<RelocationTurns>(moved.Entity) != nullptr)
                RecordRelocationTurn(*world.TryGet<RelocationTurns>(moved.Entity), moved.Serial,
                                     { .Rotation = moved.Mapping.Rotation,
                                       .AimTurnInFrame = moved.AimTurnInFrame,
                                       .NeedsRighting = crossing.NeedsRighting });
            record.Record(moved);
        }
    }
}

RelocationResult RelocateEntity(World& world, EntityId root, const RigidRelocation& relocation)
{
    if (!world.IsAlive(root))
        return RelocationResult{ .Outcome = RelocationOutcome::Gone };
    if (world.IsRegistered<Parent>() && world.HasComponent<Parent>(root))
        return RelocationResult{ .Outcome = RelocationOutcome::Parented };
    if (!IsRigidMapping(relocation.Mapping))
        return RelocationResult{ .Outcome = RelocationOutcome::NotRigid };

    std::vector<EntityId> group = RootAndDescendants(world, std::span(&root, 1));
    const std::span<const ComponentRule> rules = RulesOf(world);
    if (const std::string_view refusing = RefusingName(world, rules, group); !refusing.empty())
        return RelocationResult{ .Outcome = RelocationOutcome::Refused, .Component = refusing };

    assert(!(relocation.GravityCarriedBy && (relocation.PoseMapping || relocation.AimRotation))
           && "where gravity goes along, it says how the body and the aim turn");
    if (relocation.GravityCarriedBy)
        EnsureGravityFrameForTilt(world, root, relocation.Mapping.Rotation);
    const Transform3f rootBefore = ComposeWorldTransform(world, root);
    const Transform3f poseMapping = PoseMappingOf(world, root, rootBefore.Position, relocation);
    std::vector<TurnsInFrame> turns(group.size());
    std::ranges::transform(group, turns.begin(), [&](EntityId member) {
        return TurnsInOwnFrame(world, member, relocation, poseMapping.Rotation);
    });
    const RelocationFrame frame{ .Mapping = relocation.Mapping,
                                 .PoseMapping = poseMapping,
                                 .RootBefore = rootBefore,
                                 .RootUpBefore = UpOf(world, root),
                                 .TickFraction = std::clamp(relocation.TickFraction, 0.0f, 1.0f),
                                 .GravityCarriedBy = relocation.GravityCarriedBy,
                                 .Group = group,
                                 .Turns = turns };
    std::vector<FrameRelocation> records = RecordsBeforeMoving(world, frame);

    RunComponentRules(world, rules, group, frame, RelocationRuleKind::Maps);
    if (const RelocationRules* registered = world.TryGetResource<RelocationRules>())
        for (const RelocationRules::GroupRule& rule : registered->GroupRules())
            rule.Relocate(rule.Context, world, group, frame);
    RunComponentRules(world, rules, group, frame, RelocationRuleKind::Mirrors);

    AdvanceSerialsAndRecord(world, records);
    return RelocationResult{ .Serial = records.front().Serial, .Group = std::move(group) };
}

PlacementOutcome PlaceEntity(World& world, EntityId root, const Vec3d& position)
{
    if (!world.IsAlive(root))
        return PlacementOutcome::Gone;
    if (world.IsRegistered<Parent>() && world.HasComponent<Parent>(root))
        return PlacementOutcome::Parented;
    LocalTransform* local = world.IsRegistered<LocalTransform>() ? world.TryGet<LocalTransform>(root) : nullptr;
    if (local == nullptr)
        return PlacementOutcome::NoTransform;

    const Vec3d offset = position - local->Value.Position;
    local->Value.Position = position;
    const std::vector<EntityId> group = RootAndDescendants(world, std::span(&root, 1));
    const bool placedTransforms = world.IsRegistered<WorldTransform>();
    for (const EntityId member : group)
    {
        if (WorldTransform* placed = placedTransforms ? world.TryGet<WorldTransform>(member) : nullptr)
            placed->Value.Position = member == root ? position : placed->Value.Position + offset;
        RequestTransformHistorySnap(world, member);
    }
    const Transform3f moved{ offset, Quatf::Identity(), Vec3d::One() };
    const RelocationFrame frame{ .Mapping = moved, .PoseMapping = moved, .Group = group };
    RunComponentRules(world, RulesOf(world), group, frame, RelocationRuleKind::Mirrors);
    ReseedZoneTraversal(world, root, position);
    if (const ZonePlacement* zones = world.TryGetResource<ZonePlacement>(); zones != nullptr && zones->RelocateFocusFollowing)
        zones->RelocateFocusFollowing(root, position);
    return PlacementOutcome::Placed;
}

const FrameRelocation* FrameRelocations::Find(EntityId entity, std::uint32_t serial) const
{
    return FindSerialOf(Entries, entity, serial);
}

const MirroredCrossing* FrameRelocations::FindMirrored(EntityId entity, std::uint32_t serial) const
{
    return FindSerialOf(MirroredEntries, entity, serial);
}

bool NeedsRighting(const FrameRelocation& relocation)
{
    return NeedsRighting(relocation.Mapping.Rotation, relocation.PoseMapping.Rotation, relocation.Up);
}

TimedCrossing TimedCrossingOf(const FrameRelocation& relocation, double tickSeconds)
{
    return { .Crossing = BodyCrossingOf(relocation),
             .Time = (static_cast<double>(relocation.Tick) + relocation.TickFraction) * tickSeconds,
             .Serial = relocation.Serial };
}

TimedCrossing TimedCrossingOf(const MirroredCrossing& crossing, double tickSeconds)
{
    const Quatf carried = crossing.RotationAfter * crossing.LeanTurn;
    const Quatf undoBefore = crossing.RotationBefore.Conjugate();
    // MappingRotation takes the body from how it was last drawn to how the link carried it, and BodyTurn to how it
    // stands, both with any turning it did since. BodyShift stays zero: how far standing up moved it is not sent.
    return { .Crossing = { .BodyRotationBefore = crossing.RotationBefore,
                           .MappingRotation = (carried * undoBefore).Normalized(),
                           .BodyTurn = (crossing.RotationAfter * undoBefore).Normalized(),
                           .NeedsRighting = !KeepsOwnUp(crossing.LeanTurn) },
             .Time = static_cast<double>(crossing.Tick) * tickSeconds,
             .Serial = crossing.Serial };
}

TurnsInFrame RelocationFrame::TurnsOf(EntityId member) const
{
    const auto at = static_cast<std::size_t>(std::ranges::find(Group, member) - Group.begin());
    assert((Turns.empty() || at < Turns.size()) && "only what the relocation moves is turned by it");
    return at < Turns.size() ? Turns[at] : TurnsInFrame{};
}

void RecordMirroredCrossing(World& world, const MirroredCrossing& crossing)
{
    EnsureFrameRelocations(world).RecordMirrored(crossing);
}

void SetFrameRelocationsTicksRun(World& world, std::uint64_t ticks)
{
    EnsureFrameRelocations(world).SetTicksRun(ticks);
}

void ClearFrameRelocations(World& world)
{
    if (FrameRelocations* record = world.TryGetResource<FrameRelocations>())
        record->Clear();
}

std::uint32_t RelocationSerialOf(const World& world, EntityId entity)
{
    const RelocationSerial* serial =
        world.IsRegistered<RelocationSerial>() ? world.TryGet<RelocationSerial>(entity) : nullptr;
    return serial != nullptr ? serial->Value : 0;
}

void RelocationRules::Set(const ComponentRule& rule)
{
    const auto existing = std::ranges::find(Components, rule.Component, &ComponentRule::Component);
    if (existing != Components.end())
        *existing = rule;
    else
        Components.push_back(rule);
}

void RelocationRules::AddGroupRule(const GroupRule& rule)
{
    const bool known = std::ranges::any_of(Groups, [&](const GroupRule& group) {
        return group.Relocate == rule.Relocate && group.Context == rule.Context;
    });
    if (!known)
        Groups.push_back(rule);
}

RelocationRules& EnsureRelocationRules(World& world)
{
    if (RelocationRules* rules = world.TryGetResource<RelocationRules>())
        return *rules;
    return world.AddResource<RelocationRules>();
}
