#include <participant_spawn/ParticipantBodySpawns.h>

#include <controller/Aim.h>
#include <core/logging/Logger.h>
#include <participant_spawn/RestoredBodies.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <world/ArrivalPoint.h>

#include <algorithm>
#include <cassert>
#include <utility>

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
    const float facing = YawAboutWorldUp(selected->Root.Rotation);
    Transform3f root = selected->Root;
    root.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), facing);
    SceneSpawnOverlay overlay;
    RestoredBodies* restored = Entities.TryGetResource<RestoredBodies>();
    const bool restores =
        restored != nullptr && restored->Local.has_value() && participant == LocalParticipantOf(Entities);
    if (restores)
    {
        root = RestoredRoot(*restored->Local, root);
        overlay = std::move(restored->Local->Overlay);
        restored->Local.reset();
    }
    const SceneSpawnId spawn = Spawns.RequestSpawn(
        selected->ScenePath, root, selected->Partition,
        SceneSpawnLifetime::OwnedByRoot, std::move(overlay));
    if (restores)
        restored->LocalSpawn = spawn;
    Pending.emplace(participant, PendingSpawn{ spawn, selected->ScenePath, facing });
}

RestoredBodies* ParticipantBodySpawns::RestoredBy(SceneSpawnId spawn) const
{
    RestoredBodies* restored = Entities.TryGetResource<RestoredBodies>();
    return restored != nullptr && restored->LocalSpawn == spawn ? restored : nullptr;
}

void ParticipantBodySpawns::EndAttempt(EntityId participant)
{
    const auto found = Pending.find(participant);
    if (found == Pending.end())
        return;
    if (RestoredBodies* restored = RestoredBy(found->second.Spawn))
        restored->LocalSpawn = {};
    Pending.erase(found);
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

Transform3f ParticipantBodySpawns::RestoredRoot(const RestoredBody& restored, const Transform3f& fallback) const
{
    if (restored.Arrival.IsValid())
    {
        if (const std::optional<ArrivalPointPlace> point = FindArrivalPoint(Entities, restored.Arrival))
            return point->Place;
        Log.Warn("The saved arrival {} is no loaded arrival point; the body arrives at the game's spawn",
                 PersistentEntityIdToString(restored.Arrival));
        return fallback;
    }
    if (restored.Root.has_value())
        return *restored.Root;
    Log.Warn("The saved body names no place this build can stand it at; it arrives at the game's spawn");
    return fallback;
}

void ParticipantBodySpawns::Settle(const Attempt& attempt)
{
    const auto [participant, spawn] = attempt;
    if (Spawns.IsDespawnRequested(spawn))
    {
        EndAttempt(participant);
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
        if (RestoredBodies* restored = RestoredBy(spawn))
            restored->Refusal = "the saved body did not spawn from '" + failed.Path + "'; the spawn service logged why";
        EndAttempt(participant);
        return;
    }

    const EntityId root = Spawns.Root(spawn);
    if (root.IsValid() && RestoredBy(spawn) == nullptr)
        FaceYaw(Entities, root, Pending.at(participant).Facing);
    if (root.IsValid() && NeedsBody(participant) && Prepare)
    {
        Prepare(Entities, participant, root);
        if (!MatchesPending(participant, spawn))
            return;
    }

    EndAttempt(participant);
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
    EndAttempt(participant);
    return true;
}

void ParticipantBodySpawns::CancelAllPending()
{
    std::vector<SceneSpawnId> spawns;
    spawns.reserve(Pending.size());
    for (const auto& [participant, pending] : Pending)
    {
        spawns.push_back(pending.Spawn);
        if (RestoredBodies* restored = RestoredBy(pending.Spawn))
            restored->LocalSpawn = {};
    }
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
