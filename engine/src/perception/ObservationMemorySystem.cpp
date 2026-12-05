#include <perception/ObservationMemorySystem.h>

#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <perception/ObservationSharing.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>
#include <world/SimulationAuthority.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>

namespace
{
    // A subject observed again within this many seconds is still being
    // tracked, and the two positions measure its velocity.
    constexpr float kContinuityGap = 0.25f;
    // Anonymous observations closer than this to a remembered one refresh it.
    constexpr float kAnonymousMergeDistance = 2.0f;

    ObservationMemoryEntry* Match(ObservationMemory& memory, const Observation& observation)
    {
        ObservationMemoryEntry* nearest = nullptr;
        float nearestDistance = kAnonymousMergeDistance * kAnonymousMergeDistance;
        for (std::uint32_t index = 0; index < memory.Count; ++index)
        {
            ObservationMemoryEntry& entry = memory.Entries[index];
            if (observation.Subject.IsValid())
            {
                if (entry.Subject == observation.Subject)
                    return &entry;
                continue;
            }
            if (entry.Subject.IsValid())
                continue;
            const float distance = (entry.Position - observation.Position).SqrMagnitude();
            if (distance <= nearestDistance)
            {
                nearest = &entry;
                nearestDistance = distance;
            }
        }
        return nearest;
    }

    // A free entry, or the oldest one not preferred, or the oldest of all.
    ObservationMemoryEntry& Slot(ObservationMemory& memory, ObservationPreference& preferences, const World& world,
                                 const GameplayTagRegistry* tags, GameplayTagId prefer)
    {
        if (memory.Count < kObservationMemoryCapacity)
        {
            memory.Entries[memory.Count] = {};
            return memory.Entries[memory.Count++];
        }
        ObservationMemoryEntry* oldest = nullptr;
        ObservationMemoryEntry* oldestPlain = nullptr;
        for (std::uint32_t index = 0; index < memory.Count; ++index)
        {
            ObservationMemoryEntry& entry = memory.Entries[index];
            if (oldest == nullptr || entry.Age > oldest->Age)
                oldest = &entry;
            if (!preferences.Holds(world, tags, prefer, entry.Subject) && (oldestPlain == nullptr || entry.Age > oldestPlain->Age))
                oldestPlain = &entry;
        }
        ObservationMemoryEntry& freed = oldestPlain != nullptr ? *oldestPlain : *oldest;
        freed = {};
        return freed;
    }

    // The way `subject` faces now, which is when it is being observed; zero for none.
    Vec3d FacingOf(const World& world, EntityId subject)
    {
        if (!subject.IsValid() || !world.IsAlive(subject))
            return Vec3d::Zero();
        const WorldTransform* pose = world.TryGet<WorldTransform>(subject);
        return pose != nullptr ? pose->Value.Rotation.RotateVector(Vec3d::Forward()) : Vec3d::Zero();
    }

    void Remember(ObservationMemory& memory, ObservationPreference& preferences, const Observation& observation,
                  const Vec3d& facing, const World& world)
    {
        ObservationMemoryEntry* entry = Match(memory, observation);
        if (entry == nullptr)
        {
            const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
            const GameplayTagId prefer = tags != nullptr && !memory.Prefer.View().empty()
                ? tags->FindTag(memory.Prefer.View())
                : GameplayTagId{};
            // A full memory never gives up something it prefers for something it does not.
            if (memory.Count == kObservationMemoryCapacity && !preferences.Holds(world, tags, prefer, observation.Subject)
                && std::all_of(memory.Entries, memory.Entries + memory.Count, [&](const ObservationMemoryEntry& held) {
                       return preferences.Holds(world, tags, prefer, held.Subject);
                   }))
                return;
            entry = &Slot(memory, preferences, world, tags, prefer);
            entry->Subject = observation.Subject;
        }
        else if (entry->Age == 0.0f)
        {
            if (observation.Confidence <= entry->Confidence)
                return;
        }
        else if (entry->Age <= kContinuityGap)
        {
            entry->Velocity = (observation.Position - entry->Position) / entry->Age;
            entry->Tracked += entry->Age;
        }
        else
        {
            entry->Velocity = Vec3d::Zero();
            entry->Tracked = 0.0f;
        }
        entry->Sense = observation.Sense;
        entry->Position = observation.Position;
        entry->Facing = facing;
        entry->Confidence = observation.Confidence;
        entry->Age = 0.0f;
    }

    void Forget(ObservationMemory& memory)
    {
        std::uint32_t kept = 0;
        for (std::uint32_t index = 0; index < memory.Count; ++index)
            if (memory.Entries[index].Age <= memory.RetainSeconds)
                memory.Entries[kept++] = memory.Entries[index];
        for (std::uint32_t index = kept; index < memory.Count; ++index)
            memory.Entries[index] = {};
        memory.Count = kept;
    }
}

void RememberObservation(const World& world, ObservationMemory& memory, const Observation& observation)
{
    ObservationPreference preferences;
    preferences.BeginTick();
    Remember(memory, preferences, observation, FacingOf(world, observation.Subject), world);
}

void ObservationPreference::BeginTick()
{
    ++Stamp;
}

bool ObservationPreference::Holds(const World& world, const GameplayTagRegistry* tags, GameplayTagId prefer,
                                  EntityId subject)
{
    if (!prefer.IsValid() || tags == nullptr || !subject.IsValid() || !world.IsAlive(subject))
        return false;
    if (subject.Index >= Answers.size())
        Answers.resize(subject.Index + 1);
    Answer& answer = Answers[subject.Index];
    if (answer.Stamp != Stamp || answer.Generation != subject.Generation || answer.Prefer != prefer)
    {
        const GameplayTagContainer* held = world.TryGet<GameplayTagContainer>(subject);
        answer = { Stamp, subject.Generation, prefer, held != nullptr && held->HasDescendantOf(*tags, prefer) };
    }
    return answer.Holds;
}

void ObservationMemorySystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    const PerceptionFrame* frame = world.TryGetResource<PerceptionFrame>();
    if (frame == nullptr || !world.IsRegistered<ObservationMemory>() || !IsSimulationAuthority(world))
        return;
    if (QueriedWorld != &world)
    {
        Memories.emplace(world);
        Sharers.reset();
        QueriedWorld = &world;
        InFlight.clear();
    }

    const float elapsed = static_cast<float>(ctx.Time.DeltaSeconds);
    Preferences.BeginTick();
    Memories->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto memories = view.template Write<ObservationMemory>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            ObservationMemory& memory = memories[row];
            for (std::uint32_t index = 0; index < memory.Count; ++index)
                memory.Entries[index].Age += elapsed;
            for (const SenseScan& scan : frame->ScansOf(view.Entity(row)))
                for (const Observation& observation : frame->ObservationsOf(scan))
                    if (observation.Tick == frame->Tick())
                        Remember(memory, Preferences, observation, FacingOf(world, observation.Subject), world);
        }
    });
    Now += elapsed;
    if (world.IsRegistered<ObservationSharing>())
        Share(world, ctx);
    Memories->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto memories = view.template Write<ObservationMemory>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            Forget(memories[row]);
    });
}

void ObservationMemorySystem::Share(World& world, const FixedLogicContext& ctx)
{
    const PerceptionFrame& frame = world.GetResource<PerceptionFrame>();
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const GameplayTagId shared = EnsurePerceptionSenses(world).Shared;
    if (tags == nullptr)
        return;

    struct Member
    {
        EntityId Entity;
        GameplayTagId Group;
        Vec3d Position;
        const ObservationSharing* Sharing;
        ObservationMemory* Memory = nullptr;
    };
    if (!Sharers)
        Sharers.emplace(world);
    std::vector<Member> members;
    Sharers->ForEachChunkIn(ctx.Partitions, [&](auto& chunk) {
        const auto sharing = chunk.template Read<ObservationSharing>();
        const auto poses = chunk.template Read<WorldTransform>();
        for (std::uint32_t row = 0; row < chunk.Count(); ++row)
            if (const GameplayTagId group = tags->FindTag(sharing[row].Group.View()); group.IsValid())
                members.push_back({ chunk.Entity(row), group, poses[row].Value.Position, &sharing[row] });
    });
    // In identity order, so what arrives where is the same on every run.
    std::ranges::sort(members, {}, &Member::Entity);

    // Members already know where the group is, wherever they are; only what lies outside it is passed on.
    const World& view = world;
    const auto inGroup = [&](EntityId subject, GameplayTagId group) {
        const ObservationSharing* sharing =
            subject.IsValid() && view.IsAlive(subject) ? view.TryGet<ObservationSharing>(subject) : nullptr;
        return sharing != nullptr && view.HasComponent<WorldTransform>(subject)
            && view.HasComponent<ObservationMemory>(subject) && tags->FindTag(sharing->Group.View()) == group;
    };
    for (const Member& member : members)
        for (const SenseScan& scan : frame.ScansOf(member.Entity))
            for (const Observation& observation : frame.ObservationsOf(scan))
            {
                if (observation.Tick != frame.Tick() || inGroup(observation.Subject, member.Group))
                    continue;
                InFlight.push_back({ .Group = member.Group,
                                     .From = member.Entity,
                                     .FromPosition = member.Position,
                                     .Radius = member.Sharing->Radius,
                                     .Due = Now + member.Sharing->DelaySeconds,
                                     .Seen = observation,
                                     .Facing = FacingOf(world, observation.Subject) });
            }

    Arrived.clear();
    std::erase_if(InFlight, [&](const SharedObservation& pending) {
        if (pending.Due > Now + 1.0e-9)
            return false;
        Arrived.push_back(pending);
        return true;
    });
    for (const SharedObservation& arrival : Arrived)
    {
        Observation passed = arrival.Seen;
        passed.Sense = shared;
        for (Member& member : members)
        {
            if (member.Group != arrival.Group || member.Entity == arrival.From)
                continue;
            if (arrival.Radius > 0.0f
                && (member.Position - arrival.FromPosition).SqrMagnitude() > arrival.Radius * arrival.Radius)
                continue;
            if (member.Memory == nullptr)
                member.Memory = world.TryGet<ObservationMemory>(member.Entity);
            passed.Observer = member.Entity;
            Remember(*member.Memory, Preferences, passed, arrival.Facing, world);
        }
    }
}
