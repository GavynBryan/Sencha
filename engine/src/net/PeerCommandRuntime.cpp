#include <net/PeerCommandRuntime.h>

#include <abilities/AbilitySystem.h>
#include <app/EngineSchedule.h>
#include <controller/AimFacingSystem.h>
#include <controller/LookOrientation.h>
#include <ecs/Query.h>
#include <ecs/World.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <net/NetOwnership.h>
#include <net/NetPeerInputSource.h>
#include <net/NetReplicationComponents.h>
#include <net/PawnCommandCapture.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>

#include <algorithm>

bool PeerCommandRuntime::Receive(PeerId peer, std::span<const std::byte> payload)
{
    if (payload.size() < kNetPayloadKindBytes)
        return false;
    if (static_cast<NetPayloadKind>(payload[0]) != NetPayloadKind::Command)
        return false;

    NetBitReader reader(payload.subspan(kNetPayloadKindBytes));
    NetPlayerCommand command;
    if (!NetDecodePlayerCommand(reader, command))
        return false;

    Buffers[peer].Receive(command);
    return true;
}

float PeerCommandRuntime::TurnSinceCommand(const World& world, EntityId pawn, std::uint32_t commandSerial)
{
    const std::uint32_t serial = RelocationSerialOf(world, pawn);
    if (serial == commandSerial)
        return 0.0f;
    const RelocationTurns* turns =
        world.IsRegistered<RelocationTurns>() ? world.TryGet<RelocationTurns>(pawn) : nullptr;
    const std::optional<float> turn = turns != nullptr ? TurnBetween(*turns, commandSerial, serial) : std::nullopt;
    if (!turn)
    {
        ++RunAsSampled;
        return 0.0f;
    }
    return *turn;
}

void PeerCommandRuntime::Feed(World& world, std::uint64_t tick)
{
    if (Buffers.empty())
        return;

    // Peer records are indexed by this machine's action vocabulary, because
    // both ends compiled the same one from the same content. Before a profile
    // binds there is no vocabulary to index by, and a record cannot mean
    // anything yet.
    const InputActionState* local = world.TryGetResource<InputActionState>();
    const std::size_t actionCount = local == nullptr ? 0 : local->ActionCount();
    if (actionCount == 0)
        return;

    InputActionSourceTable& sources = world.HasResource<InputActionSourceTable>()
        ? world.GetResource<InputActionSourceTable>()
        : world.AddResource<InputActionSourceTable>();

    // What each peer's tick came to, so the aim that framed a record is applied
    // with that record rather than with whichever datagram landed last.
    Consumed.clear();

    for (auto& [peer, buffer] : Buffers)
    {
        buffer.SetTargetDepth(Target);

        NetCommandRecord record;
        if (!buffer.Next(record))
            continue;
        Consumed.emplace(peer, record);

        // Asked rather than derived from the peer number: a source is allocated
        // for a peer on admission and is not its id, so that ids remain
        // available to sources with no peer behind them.
        InputActionState& state =
            sources.Open(NetSourceForPeer(world, peer), actionCount);
        const std::span<InputActionValue> storage = state.BeginTick(tick);

        // Every slot is written, not just the ones the record filled: the ring
        // hands back whatever occupied this slot several ticks ago, and a
        // shorter record would otherwise leave that stale input live.
        const std::size_t copied =
            std::min<std::size_t>({ storage.size(), record.ActionCount });
        for (std::size_t index = 0; index < storage.size(); ++index)
        {
            storage[index] =
                index < copied ? record.Actions[index] : InputActionValue{};
        }
        InputActionEdgeList& edges = state.TickEdgeStorage();
        for (const InputActionEdge& edge : record.Edges.View())
            if (edge.Action < copied)
                edges.Append(edge);
    }

    if (!world.IsRegistered<NetOwner>() || !world.IsRegistered<LookOrientation>())
        return;

    // Aim goes to the pawn the authority recorded this peer as owning, which is
    // the only thing that decides whose view a command turns. It comes from the
    // record this tick consumed, so a tick is simulated with the aim it was
    // taken with -- including a starved tick, whose repeated record carries the
    // last aim the player actually held.
    const World& reader = world;
    reader.ForEachComponent<NetOwner>([&](EntityId entity, const NetOwner& owner) {
        const auto it = Consumed.find(PeerId{ owner.Peer });
        if (it == Consumed.end())
            return;

        LookOrientation* look = world.TryGet<LookOrientation>(entity);
        if (look == nullptr)
            return;
        ApplyLook(*look, it->second.Yaw + TurnSinceCommand(world, entity, it->second.Serial), it->second.Pitch);
    });
}

std::size_t PeerCommandRuntime::SendLocal(NetSession& session,
                                          const PawnCommandRing& ring,
                                          const NetSnapshotAck& snapshotAck)
{
    if (session.Role() != NetSessionRole::Client || !session.IsConnected())
        return 0;

    if (ring.Size() == 0)
    {
        // Nothing simulated, but possibly something to confirm. Only when the
        // acknowledgement has moved: a client that has applied nothing new
        // repeating the same one would be a datagram a tick saying so.
        if (snapshotAck.Newest() == 0 || snapshotAck.Newest() == LastAckSent)
            return 0;

        if (Scratch.size() < kNetMaxPayloadBytes)
            Scratch.resize(kNetMaxPayloadBytes);
        Scratch[0] = static_cast<std::byte>(NetPayloadKind::Command);

        NetBitWriter ackWriter(
            std::span<std::byte>(Scratch).subspan(kNetPayloadKindBytes));
        if (!NetEncodeCommandAck(snapshotAck, ackWriter))
            return 0;

        const std::size_t ackBytes = kNetPayloadKindBytes + ackWriter.BytesWritten();
        if (!session.Send(session.LocalPeerId(), NetChannelKind::UnreliableSequenced,
                          std::span<const std::byte>(Scratch).subspan(0, ackBytes)))
        {
            return 0;
        }
        LastAckSent = snapshotAck.Newest();
        return ackBytes;
    }

    // Straight off the ring: these are the ticks this machine simulated, under
    // the names it simulated them by, with the aim each was taken with. Nothing
    // is re-sampled here, because anything sampled at send time is a different
    // moment from the one the tick ran at.
    NetPlayerCommand command;
    command.SnapshotAck = snapshotAck;
    const std::size_t window =
        std::min<std::size_t>(ring.Size(), kNetMaxCommandRecords);
    for (std::size_t index = 0; index < window; ++index)
    {
        const PawnCommandTick& source = ring.Recent(index);
        NetCommandRecord& record = command.Records[index];
        record.Tick = source.Tick;
        record.Serial = source.ConfirmedSerial;
        record.Yaw = source.Yaw - source.TurnSinceConfirmed;
        record.Pitch = source.Pitch;
        record.ActionCount = source.ActionCount;
        for (std::uint8_t action = 0; action < record.ActionCount; ++action)
            record.Actions[action] = source.Actions[action];
        record.Edges = source.Edges;
    }
    command.RecordCount = static_cast<std::uint8_t>(window);

    if (Scratch.size() < kNetMaxPayloadBytes)
        Scratch.resize(kNetMaxPayloadBytes);
    Scratch[0] = static_cast<std::byte>(NetPayloadKind::Command);

    NetBitWriter writer(std::span<std::byte>(Scratch).subspan(kNetPayloadKindBytes));
    if (NetEncodePlayerCommand(command, writer) == 0)
        return 0;

    const std::size_t bytes = kNetPayloadKindBytes + writer.BytesWritten();
    if (!session.Send(session.LocalPeerId(), NetChannelKind::UnreliableSequenced,
                      std::span<const std::byte>(Scratch).subspan(0, bytes)))
    {
        return 0;
    }
    return bytes;
}

void PeerCommandRuntime::ForgetPeer(PeerId peer)
{
    Buffers.erase(peer);
}

void PeerCommandRuntime::Reset()
{
    Buffers.clear();
    Consumed.clear();
    // Sequences are per session, so what was confirmed in the last one says
    // nothing about this one.
    LastAckSent = 0;
}

std::uint64_t PeerCommandRuntime::AckFor(PeerId peer) const
{
    const auto it = Buffers.find(peer);
    return it == Buffers.end() ? 0 : it->second.ConsumedThrough();
}

NetSnapshotAck PeerCommandRuntime::SnapshotAckFor(PeerId peer) const
{
    const auto it = Buffers.find(peer);
    return it == Buffers.end() ? NetSnapshotAck{} : it->second.SnapshotAck();
}

const NetPeerCommandBuffer* PeerCommandRuntime::Peer(PeerId peer) const
{
    const auto it = Buffers.find(peer);
    return it == Buffers.end() ? nullptr : &it->second;
}

void PeerCommandFeedSystem::FixedLogic(FixedLogicContext& ctx)
{
    if (Commands == nullptr)
        return;
    Commands->Feed(ctx.Entities, ctx.Time.TickIndex);
}

void RegisterNetSystems(EngineSchedule& schedule, PeerCommandRuntime& commands,
                        ClientPrediction& prediction,
                        ReplicationInterpolation& interpolation,
                        const NetTickEstimator& clock)
{
    schedule.Register<PeerCommandFeedSystem>(commands);
    schedule.Register<ReplicationInterpolationSystem>(interpolation, prediction, clock);
    schedule.Register<PawnCommandCaptureSystem>(prediction, clock);

    // The authority's ability pass walks a peer's input edges in the tick they arrive.
    if (schedule.Has<AbilitySystem>())
        schedule.After<AbilitySystem, PeerCommandFeedSystem>();

    // Where a body that faces its aim sits between the two things that write a
    // pose. Declared here rather than in controller, which has no business
    // knowing a network exists; net already reads the aim a peer sent.
    //
    // Conditional because a game may register the net systems without the
    // controller ones. Present or absent, the pair below is all-or-nothing --
    // both edges name the same system.
    if (schedule.Has<AimFacingSystem>())
    {
        // An authority turns a remote peer's body to the aim that peer's
        // command carried, in the tick it arrived rather than the one after.
        // Facing already waits on look integration, which is enough to land it
        // after the feed as the phase sorts today; the requirement is stated
        // anyway, because it is a requirement either way and the thing it
        // currently rides on is not about a network at all.
        schedule.After<AimFacingSystem, PeerCommandFeedSystem>();
        // On a machine only watching, the authority's rotation is the answer
        // and arrives interpolated. Facing still runs there -- it costs a
        // quaternion and covers the window before the first sample lands -- but
        // it must not be what survives the tick.
        schedule.After<ReplicationInterpolationSystem, AimFacingSystem>();
    }
}
