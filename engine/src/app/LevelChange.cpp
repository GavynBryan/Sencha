#include <app/LevelChange.h>

#include <app/Engine.h>
#include <app/LoadedLevel.h>
#include <components/ActiveCameraService.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/ClearResources.h>
#include <ecs/World.h>
#include <net/NetSession.h>
#include <particles/ParticleRuntime.h>
#include <render/decal_marks/DecalMarks.h>
#include <participant/ParticipantControl.h>
#include <participant/ParticipantLifecycle.h>
#include <participant_spawn/RestoredBodies.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PendingReferences.h>
#include <world/identity/PersistentEntityIndex.h>
#include <zone/GainedSpawnRequests.h>
#include <zone/ZoneStateStore.h>

#include <utility>

namespace
{
    [[nodiscard]] std::vector<EntityId> ParticipantsWithBodies(const World& world)
    {
        std::vector<EntityId> participants;
        if (!world.IsRegistered<ParticipantControl>())
            return participants;
        world.ForEachComponent<ParticipantControl>([&](EntityId participant, const ParticipantControl& control) {
            if (world.IsAlive(control.Body))
                participants.push_back(participant);
        });
        return participants;
    }
}

const char* LevelChangeAdmissionReason(LevelChangeAdmission admission)
{
    const EnumValue<LevelChangeAdmission>* value = FindEnumValue(admission);
    return value != nullptr ? value->Tooltip.data() : "";
}

LevelChangeRequest::LevelChangeRequest(LevelChangeKind kind, LevelReference level, LevelMemory memory)
    : Kind_(kind)
    , Level_(std::move(level))
    , Memory_(memory)
{
}

LevelChangeRequest LevelChangeRequest::Travel(LevelReference level, LevelMemory memory)
{
    return LevelChangeRequest(LevelChangeKind::Travel, std::move(level), memory);
}

LevelChangeRequest LevelChangeRequest::NewGame(LevelReference level)
{
    return LevelChangeRequest(LevelChangeKind::NewGame, std::move(level), LevelMemory::Authored);
}

LevelChangeRequest LevelChangeRequest::Restore(LevelReference level, std::vector<DurableLevelState> remembered)
{
    LevelChangeRequest request(LevelChangeKind::Restore, std::move(level), LevelMemory::Remembered);
    request.Remembered_ = std::move(remembered);
    return request;
}

LevelChangeRequest& LevelChangeRequest::Focused(ZoneId zone)
{
    Focus_ = zone;
    return *this;
}

LevelChange::LevelChange(Engine& engine)
    : Host(engine)
{
}

LevelChangeAdmission LevelChange::Request(LevelChangeRequest request)
{
    if (Waiting.has_value() || Current == LevelChangeStatus::Loading)
        return LevelChangeAdmission::Busy;
    const World& world = Host.World().Entities();
    const bool firstLoad = !Host.Level().Loaded().has_value();
    if (!firstLoad && !IsSimulationAuthority(world))
        return LevelChangeAdmission::NotAuthority;
    if (const NetSession* session = Host.TryNet();
        !firstLoad && session != nullptr && session->Role() != NetSessionRole::Standalone)
        return LevelChangeAdmission::InSession;
    if (!Host.Level().IsCooked(request.Level()))
        return LevelChangeAdmission::NotCooked;
    LatestKind = request.Kind();
    Waiting = std::move(request);
    Current = LevelChangeStatus::Pending;
    Reasons.clear();
    ++Accepted;
    return LevelChangeAdmission::Accepted;
}

void LevelChange::Commit()
{
    if (!Waiting.has_value())
        return;
    const LevelChangeRequest request = std::move(*Waiting);
    Waiting.reset();

    World& world = Host.World().Entities();
    Released.clear();
    if (IsSimulationAuthority(world))
        for (const EntityId participant : ParticipantsWithBodies(world))
            if (Host.ReleaseParticipantBody(participant).Released)
                Released.push_back(participant);

    LoadedLevel& level = Host.Level();
    const std::optional<LevelReference> leaving = level.Loaded();
    level.Unload(Forgets(request, leaving) ? UnloadedState::Forgotten : UnloadedState::Captured);
    ForgetFor(world, request);
    RestateEnded(world, request);
    if (RestoredBodies* restored = world.TryGetResource<RestoredBodies>())
        *restored = RestoredBodies{};
    ClearResources<PendingReferences, GainedSpawnRequests, ParticleRuntime, DecalMarks>(world);
    if (ActiveCameraService* cameras = world.TryGetResource<ActiveCameraService>();
        cameras != nullptr && !world.IsAlive(cameras->GetActive()))
    {
        cameras->SetActive({});
    }

    const ConsoleResult loaded = request.Level().Kind == LevelKind::Scene
        ? level.LoadScene(request.Level().Name)
        : level.LoadWorld(request.Level().Name, request.Focus());
    if (!loaded.Succeeded())
    {
        std::vector<std::string> reasons;
        for (const ConsoleOutputEntry& line : loaded.Output)
            reasons.push_back(line.Text);
        Fail(std::move(reasons));
        return;
    }
    Current = LevelChangeStatus::Loading;
}

void LevelChange::Advance()
{
    if (Current == LevelChangeStatus::Loading)
    {
        switch (Host.Level().Residency())
        {
        case LevelResidency::Resident:
            Current = LevelChangeStatus::Resident;
            break;
        case LevelResidency::Failed:
            Fail({ "the level's zone failed to load; the zone loader logged why" });
            return;
        case LevelResidency::Unloaded:
            Fail({ "something unloaded the level before it arrived" });
            return;
        case LevelResidency::Loading:
            return;
        }
    }
    if (Current != LevelChangeStatus::Resident)
        return;
    if (BodiesArrived(Host.World().Entities()))
        Current = LevelChangeStatus::BodiesRestored;
}

bool LevelChange::UnderWay() const
{
    switch (Current)
    {
    case LevelChangeStatus::Pending:
    case LevelChangeStatus::Loading:
    case LevelChangeStatus::Resident:
        return true;
    case LevelChangeStatus::Idle:
    case LevelChangeStatus::BodiesRestored:
    case LevelChangeStatus::Failed:
        return false;
    }
    return false;
}

bool LevelChange::Forgets(const LevelChangeRequest& request, const std::optional<LevelReference>& leaving)
{
    switch (request.Kind())
    {
    case LevelChangeKind::Travel:
        return request.Memory() == LevelMemory::Authored && leaving.has_value() && *leaving == request.Level();
    case LevelChangeKind::NewGame:
    case LevelChangeKind::Restore:
        return true;
    }
    return false;
}

void LevelChange::ForgetFor(World& world, const LevelChangeRequest& request)
{
    ZoneStateStore* memory = world.TryGetResource<ZoneStateStore>();
    switch (request.Kind())
    {
    case LevelChangeKind::Travel:
        if (request.Memory() == LevelMemory::Authored && memory != nullptr)
            memory->ForgetLevel(request.Level());
        return;
    case LevelChangeKind::NewGame:
        if (memory != nullptr)
            memory->Clear();
        return DestroyHeldRecords(world);
    case LevelChangeKind::Restore:
        if (memory != nullptr)
            memory->Install(request.Remembered());
        return DestroyHeldRecords(world);
    }
}

// What a level authored ended in that level alone, so it is read again from the level's own record; what
// was spawned while playing stays ended for as long as the game goes on.
void LevelChange::RestateEnded(World& world, const LevelChangeRequest& request)
{
    PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
    if (identities == nullptr)
        return;
    const bool gameGoesOn = request.Kind() == LevelChangeKind::Travel;
    identities->ForgetEndedIf(
        [&](PersistentEntityId id) { return !gameGoesOn || IsAuthoredPersistentEntityId(id); });
    if (const ZoneStateStore* memory = world.TryGetResource<ZoneStateStore>())
        for (const PersistentEntityId id : memory->RecordedDestroyedIn(request.Level()))
            identities->NoteEnded(id);
}

bool LevelChange::BodiesArrived(const World& world) const
{
    // Not Local itself: a game that makes its own body never takes it.
    if (const RestoredBodies* restored = world.TryGetResource<RestoredBodies>();
        restored != nullptr && restored->LocalSpawn.IsValid())
        return false;
    for (const EntityId participant : Released)
    {
        if (!world.IsAlive(participant))
            continue;
        const ParticipantControl* control = world.TryGet<ParticipantControl>(participant);
        if (control == nullptr || !world.IsAlive(control->Body))
            return false;
    }
    return true;
}

void LevelChange::Fail(std::vector<std::string> reasons)
{
    Current = LevelChangeStatus::Failed;
    World& world = Host.World().Entities();
    if (RestoredBodies* restored = world.TryGetResource<RestoredBodies>())
        restored->Local.reset();
    Reasons = std::move(reasons);
    Logger& log = Host.Logging().GetLogger<LevelChange>();
    for (const std::string& reason : Reasons)
        log.Error("level change: {}", reason);
}
