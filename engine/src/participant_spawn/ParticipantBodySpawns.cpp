#include <participant_spawn/ParticipantBodySpawns.h>

#include <core/logging/Logger.h>
#include <participant_spawn/RestoredBodies.h>
#include <ecs/World.h>
#include <world/ArrivalPoint.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace
{
    // `frame` over whatever the overlay had, as a scene would say it: the body is created with it.
    void StartInFrame(SceneSpawnOverlay& overlay, const GravityFrame& frame)
    {
        JsonValue::Object& patch = overlay.RootPatch.AsObject();
        std::erase_if(patch, [](const JsonValue::Object::value_type& component) {
            return component.first == TypeSchema<GravityFrame>::Name;
        });
        if (SameFrameBytes(frame, GravityFrame{}))
            return;
        const Quatf& turn = frame.Rotation;
        JsonValue rotation(JsonValue::Array{ JsonValue(static_cast<double>(turn.X)), JsonValue(static_cast<double>(turn.Y)),
                                             JsonValue(static_cast<double>(turn.Z)), JsonValue(static_cast<double>(turn.W)) });
        patch.emplace_back(std::string(TypeSchema<GravityFrame>::Name),
                           JsonValue(JsonValue::Object{ { "rotation", std::move(rotation) } }));
    }
}

ParticipantBodySpawns::ParticipantBodySpawns(
    World& world, SceneSpawnService& spawns, Logger& log,
    SelectSpawn select, AssignBody assign, PrepareBody prepare)
    : Entities(world), Spawns(spawns), Log(log), Select(std::move(select)),
      Assign(std::move(assign)), Prepare(std::move(prepare))
{
    assert(Select && Assign);
}

ParticipantBodySpawns::~ParticipantBodySpawns()
{
    assert(Closed && "ParticipantBodySpawns requires Close before destruction");
}

bool ParticipantBodySpawns::NeedsBody(EntityId participant) const
{
    const auto* control = std::as_const(Entities).TryGet<ParticipantControl>(participant);
    return control != nullptr && !Entities.IsAlive(control->Body);
}

bool ParticipantBodySpawns::MatchesPending(EntityId participant, SceneSpawnId spawn) const
{
    const auto found = Pending.find(participant);
    return found != Pending.end() && found->second.Spawn == spawn;
}

void ParticipantBodySpawns::StartSpawn(EntityId participant)
{
    if (Closed)
        return;
    assert(!Entities.InQueryScope());
    if (!NeedsBody(participant) || Pending.contains(participant))
        return;

    const auto selected = Select(std::as_const(Entities), participant);
    if (!selected)
        return;
    Transform3f root = selected->Root;
    SceneSpawnOverlay overlay;
    bool fromRestore = false;
    StartInFrame(overlay, selected->Frame);
    if (RestoredBodies* restored = Entities.TryGetResource<RestoredBodies>();
        restored != nullptr && restored->Local.has_value() && participant == LocalParticipantOf(Entities))
    {
        root = PlaceRestored(*restored->Local, *selected);
        overlay = std::move(restored->Local->Overlay);
        restored->Local.reset();
        fromRestore = true;
    }
    const SceneSpawnId spawn = Spawns.RequestSpawn(
        selected->ScenePath, root, selected->Partition,
        SceneSpawnLifetime::OwnedByRoot, std::move(overlay));
    Pending.emplace(participant, PendingSpawn{ spawn, selected->ScenePath, fromRestore });
}

void ParticipantBodySpawns::Update()
{
    if (Closed)
        return;
    assert(!Entities.InQueryScope() && !Updating);
    Updating = true;

    Settling.clear();
    for (const auto& [participant, pending] : Pending)
        if (!NeedsBody(participant) || Spawns.IsDespawnRequested(pending.Spawn)
            || Spawns.Status(pending.Spawn) != SceneSpawnStatus::Pending)
            Settling.push_back({ participant, pending.Spawn });
    std::ranges::sort(Settling, {}, &Attempt::Spawn);

    // Callbacks may cancel or start attempts, so every step looks up again.
    for (const Attempt attempt : Settling)
        if (MatchesPending(attempt.Participant, attempt.Spawn))
            Settle(attempt);

    Updating = false;
}

Transform3f ParticipantBodySpawns::PlaceRestored(RestoredBody& restored,
                                                 const ParticipantBodySpawnRequest& selected) const
{
    if (restored.Arrival.IsValid())
    {
        if (const std::optional<ArrivalPointPlace> point = FindArrivalPoint(Entities, restored.Arrival))
        {
            StartInFrame(restored.Overlay, point->Frame);
            return point->Place;
        }
        Log.Warn("The saved arrival {} is no loaded arrival point; the body arrives at the game's spawn",
                 PersistentEntityIdToString(restored.Arrival));
        StartInFrame(restored.Overlay, selected.Frame);
        return selected.Root;
    }
    if (restored.Root.has_value())
        return *restored.Root;
    Log.Warn("The saved body names no place this build can stand it at; it arrives at the game's spawn");
    StartInFrame(restored.Overlay, selected.Frame);
    return selected.Root;
}

void ParticipantBodySpawns::Settle(const Attempt& attempt)
{
    const auto [participant, spawn] = attempt;
    if (Spawns.IsDespawnRequested(spawn))
    {
        Pending.erase(participant);
        return;
    }

    const SceneSpawnStatus status = Spawns.Status(spawn);
    if (status == SceneSpawnStatus::Pending)
    {
        (void)CancelPending(participant);
        return;
    }
    if (status != SceneSpawnStatus::Live)
    {
        const PendingSpawn& failed = Pending.at(participant);
        Log.Error("Participant prefab '{}' for {}:{} ended as {}",
                  failed.Path, participant.Index,
                  participant.Generation, SceneSpawnStatusName(status));
        if (RestoredBodies* restored = Entities.TryGetResource<RestoredBodies>(); restored != nullptr && failed.Restored)
            restored->Refusal = "the saved body did not spawn from '" + failed.Path + "'; the spawn service logged why";
        Pending.erase(participant);
        return;
    }

    const EntityId root = Spawns.Root(spawn);
    if (root.IsValid() && NeedsBody(participant) && Prepare)
    {
        Prepare(Entities, participant, root);
        if (!MatchesPending(participant, spawn))
            return;
    }

    Pending.erase(participant);
    if (root.IsValid() && NeedsBody(participant) && !Spawns.IsDespawnRequested(spawn)
        && Assign(participant, root).Status == ParticipantBodyStatus::Assigned)
        return;

    // Whoever holds the root as a body holds its group; otherwise it is nobody's.
    if (!Entities.IsAlive(root) || !ParticipantWithBody(Entities, root).IsValid())
        (void)Spawns.RequestDespawn(spawn);
}

bool ParticipantBodySpawns::CancelPending(EntityId participant)
{
    const auto found = Pending.find(participant);
    if (found == Pending.end())
        return false;
    (void)Spawns.RequestDespawn(found->second.Spawn);
    Pending.erase(found);
    return true;
}

void ParticipantBodySpawns::CancelAllPending()
{
    std::vector<SceneSpawnId> spawns;
    spawns.reserve(Pending.size());
    for (const auto& [participant, pending] : Pending)
        spawns.push_back(pending.Spawn);
    std::ranges::sort(spawns);
    for (const SceneSpawnId spawn : spawns)
        (void)Spawns.RequestDespawn(spawn);
    Pending.clear();
}

void ParticipantBodySpawns::Close()
{
    if (Closed)
        return;
    assert(!Updating && !Entities.InQueryScope());
    CancelAllPending();
    Settling.clear();
    Select = {};
    Assign = {};
    Prepare = {};
    Closed = true;
}
