#include <pawn/PawnKit.h>

#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/LoadedLevel.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredApi.h>
#include <authored/WorldVocabulary.h>
#include <controller/Aim.h>
#include <controller/LocalLookFollowSystem.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetParticipantIdentity.h>
#include <net/NetSpawnPrefab.h>
#include <participant/LocalControl.h>
#include <participant/ParticipantControl.h>
#include <pawn/PawnSettings.h>
#include <pawn/PawnStreamingSystem.h>
#include <pawn/PawnVerbs.h>
#include <pawn/PlayerStart.h>
#include <world/GravityFrame.h>
#include <world/RuntimeWorld.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace
{
    [[nodiscard]] std::uint32_t PeerOf(const World& world, EntityId participant)
    {
        const NetParticipantIdentity* who = world.TryGet<NetParticipantIdentity>(participant);
        return who == nullptr ? 0u : who->Peer;
    }
}

PawnKit::PawnKit(Engine& engine, Logger& log)
    : Owner(engine)
    , Log(log)
    , Bodies(
          engine.World().Entities(), engine.Spawns(), log,
          [this](const World& world, EntityId participant) { return ChooseSpawn(world, participant); },
          [&engine](EntityId participant, EntityId body) { return engine.AssignParticipantBody(participant, body); },
          [this](World& world, const SpawnedParticipantBody& body) { Prepare(world, body); })
{
}

PawnKit::~PawnKit() = default;

const PawnSettings* PawnKit::Settings()
{
    RuntimeAssets& assets = Owner.Content().Assets();
    if (!SettingsAsset.IsValid() && assets.Registry.Find(AssetRef{ .Path = std::string(kPawnSettingsAsset) }) != nullptr)
    {
        const AssetLease lease = assets.Assets.LoadLease(kPawnSettingsAsset, AssetType::Data);
        if (lease.IsValid())
            SettingsAsset = DataAssetCacheHandle(&assets.DataAssets, DataAssetHandle::FromToken(lease.OpaqueToken()));
    }
    return SettingsAsset.IsValid()
        ? assets.DataAssets.TryGet<PawnSettings>(SettingsAsset.GetToken(), kPawnSettingsType)
        : nullptr;
}

std::optional<ParticipantBodySpawnRequest> PawnKit::ChooseSpawn(const World& world, EntityId participant)
{
    if (!ContentReady)
        return std::nullopt;
    // Said at Error rather than papered over with a built-in body: a game with
    // no pawn content is a game that is not set up yet.
    const PawnSettings* settings = Settings();
    if (settings == nullptr || settings->PlayerPawn.empty())
    {
        Log.Error("no player pawn prefab configured ({} player_pawn in {}); nobody gets a body", kPawnSettingsType,
                  kPawnSettingsAsset);
        return std::nullopt;
    }

    const ArrivalPointPlace start = PlayerStartPlace(world, Log);
    // Two players a peer apart do not arrive inside each other.
    const Vec3d besideTheStart(2.0f * static_cast<float>(PeerOf(world, participant)), 0.0f, 0.0f);

    ParticipantBodySpawnRequest request;
    request.ScenePath = settings->PlayerPawn;
    request.Root = start.Place;
    request.Root.Position += FrameToWorld(start.Frame, besideTheStart);
    request.Frame = start.Frame;
    request.Partition = PersistentStoragePartition;
    return request;
}

void PawnKit::RequestBody(EntityId participant)
{
    Bodies.StartSpawn(participant);
}

// The engine asks once, at admission. Asking again is the kit's call, and this
// is the moment the answer changes.
void PawnKit::ContentArrived()
{
    ContentReady = true;
    (void)Owner.AdmitLocalParticipant();

    World& world = Owner.World().Entities();
    if (!world.IsRegistered<ParticipantControl>())
        return;
    std::vector<EntityId> waiting;
    std::as_const(world).ForEachComponent<ParticipantControl>(
        [&](EntityId participant, const ParticipantControl&) { waiting.push_back(participant); });
    for (const EntityId participant : waiting)
        (void)Owner.RequestParticipantBody(participant);
}

void PawnKit::ContentLeaving()
{
    ContentReady = false;
    Bodies.CancelAllPending();
}

void PawnKit::Settle()
{
    Bodies.Update();
    const EntityId subject = LocalControlSubjectOf(Owner.World().Entities());
    if (subject == Followed)
        return;
    Followed = subject;
    if (subject.IsValid() && Owner.Prediction().Predicts(subject))
        Log.Info("predicting this player's own pawn");
}

void PawnKit::Close()
{
    Bodies.Close();
    SettingsAsset.Reset();
}

void PawnKit::Prepare(World& world, const SpawnedParticipantBody& body)
{
    if (body.Facing)
        FaceYaw(world, body.Root, *body.Facing);
    // A peer instantiates the same prefab rather than being handed loose components.
    if (!NameNetSpawnPrefabOf(world, body.Root))
        Log.Warn("a player's body has no prefab identity; peers will see its state and no body");
    const std::uint32_t peer = PeerOf(world, body.Participant);
    if (peer == kNetAuthorityPeer)
        Log.Info("spawned a pawn for the player at this machine (pawn prefab)");
    else
        Log.Info("spawned a pawn for peer {} (pawn prefab)", peer);
}

void InstallPawnVocabulary(World& world)
{
    if (!world.HasResource<GameplayTagRegistry>())
        world.AddResource<GameplayTagRegistry>();
    (void)world.GetResource<GameplayTagRegistry>().RegisterTag(kPlayerStartTag);
}

bool HasPawnVocabulary(const World& world)
{
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    return tags != nullptr && tags->FindTag(kPlayerStartTag).IsValid();
}

PawnKit& AddPawnKit(Engine& engine)
{
    World& world = engine.World().Entities();
    world.SetResource(PawnKitAdded{});
    PawnKit& kit = engine.Services().Add<PawnKit>(engine, engine.Logging().GetLogger<PawnKit>());
    engine.Services().Add<PawnOperations>(world, engine.Runtime().GetSimulationClock());
    engine.Participants().ProvideBody = [&kit](World&, EntityId participant) {
        kit.RequestBody(participant);
        return EntityId{};
    };
    return kit;
}

void RegisterPawnSystems(EngineSchedule& schedule, PawnKit& kit)
{
    schedule.Register<PawnSettlementSystem>().Kit = &kit;
}

void PawnSettlementSystem::Order(SystemOrder& order)
{
    order.AfterIfPresent<PawnStreamingSystem>();
    order.BeforeIfPresent<LocalLookFollowSystem>();
}

void PawnSettlementSystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    const ZoneId play = Kit->Host().Level().PlayZone();
    if (!play.IsValid())
        return;
    for (const ZoneResidencyChange& change : ctx.Changes)
    {
        if (change.Zone != play)
            continue;
        if (change.Kind == ZoneResidencyChangeKind::Detaching)
            Kit->ContentLeaving();
        else if (change.Kind == ZoneResidencyChangeKind::Attached)
            Kit->ContentArrived();
    }
}

void PawnSettlementSystem::FrameUpdate(FrameUpdateContext&)
{
    Kit->Settle();
}
