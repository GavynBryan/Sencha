#include <net/NetCosmeticRelay.h>

#include <core/logging/Logger.h>

#include <array>
#include <cmath>
#include <vector>

namespace
{
constexpr std::size_t kLengthBytes = 2;

std::uint64_t TicksIn(double seconds, double tickSeconds)
{
    return tickSeconds > 0.0 ? static_cast<std::uint64_t>(std::ceil(seconds / tickSeconds)) : 0;
}

bool HasRoom(const NetSession& session, PeerId peer)
{
    const NetPeer* found = session.FindPeer(peer);
    return found != nullptr && found->Channels.OutstandingReliable() < kNetCosmeticReliableShare;
}
} // namespace

std::uint32_t NetCosmeticRelay::Pack(const VerbRegistry& verbs, const NetVerbNames& names, NetSimulationTick now,
                                     NetWriter& batch)
{
    std::array<std::byte, kNetMaxFragmentPayloadBytes> scratch;
    const std::size_t most = scratch.size() - batch.Size() - kLengthBytes;
    const std::uint64_t waitTicks = TicksIn(kNetCosmeticWaitSeconds, now.Seconds);
    std::uint32_t packed = 0;
    bool full = false;
    std::erase_if(Pending.Records(), [&](const CosmeticVerbRecord& record) {
        if (now.Index > record.Tick + waitTicks)
        {
            ++SentSums.Expired;
            return true;
        }
        if (full)
            return false;
        const VerbDefinition* definition = verbs.Get(record.Verb);
        NetWriter one(std::span<std::byte>(scratch).first(most));
        const NetVerbEncode wrote = definition != nullptr
            ? NetEncodeCosmeticVerb(definition->Name, record.Arguments, names, one)
            : NetVerbEncode::Unsendable;
        if (wrote == NetVerbEncode::Unnamed)
            return false;
        if (wrote == NetVerbEncode::Unsendable)
        {
            ++SentSums.Unsendable;
            return true;
        }
        full = batch.Size() + kLengthBytes + one.Size() > scratch.size();
        if (full)
            return false;
        batch.WriteBytes(one.Written(), most);
        ++packed;
        return true;
    });
    return packed;
}

NetCosmeticRelay::PublishStats NetCosmeticRelay::Publish(NetSession& session, const VerbRegistry& verbs,
                                                         const NetVerbNames& names, NetSimulationTick now)
{
    PublishStats stats;
    const std::uint64_t refused = Pending.TakeRefused();
    const std::vector<PeerId> peers = session.ConnectedPeers();
    if (peers.empty())
    {
        Pending.Clear();
        return stats;
    }
    SentSums.Refused += refused;
    if (Pending.Records().empty())
        return stats;

    std::array<std::byte, kNetMaxFragmentPayloadBytes> buffer;
    NetWriter batch(buffer);
    batch.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::CosmeticVerb));
    batch.WriteU64(now.Index);
    const std::uint32_t packed = Pack(verbs, names, now, batch);
    if (packed == 0)
        return stats;

    SentSums.Verbs += packed;
    for (const PeerId peer : peers)
    {
        if (!HasRoom(session, peer) || !session.Send(peer, NetChannelKind::ReliableOrdered, batch.Written()))
        {
            SentSums.Withheld += packed;
            continue;
        }
        stats.BytesQueued += batch.Size();
        ++stats.Messages;
    }
    return stats;
}

bool NetCosmeticRelay::Receive(std::span<const std::byte> payload, VerbDispatcher& verbs, const NetVerbNames& names,
                               NetSimulationTick now)
{
    NetCosmeticVerbBatch batch;
    if (!NetDecodeCosmeticVerbBatch(payload, batch))
        return false;
    const bool late = now.Index > batch.Tick + TicksIn(kNetCosmeticLateSeconds, now.Seconds);
    for (const std::vector<std::byte>& bytes : batch.Verbs)
    {
        NetCosmeticVerb verb;
        const NetVerbDecode decoded = NetDecodeCosmeticVerb(bytes, names, verb);
        if (decoded == NetVerbDecode::Malformed)
            return false;
        if (late)
            ++ReceivedSums.Late;
        else if (decoded == NetVerbDecode::Unknown)
            ++ReceivedSums.Unknown;
        else if (NetRunCosmeticVerb(verb, verbs) == VerbAdmission::Accepted)
            ++ReceivedSums.Run;
        else
            ++ReceivedSums.Refused;
    }
    return true;
}

void NetCosmeticRelay::ReportLosses(Logger& log)
{
    const std::uint64_t lost = SentSums.Lost();
    const RepeatedFailureLog::Report report = Losing.EndPeriod(lost - LossesReported);
    LossesReported = lost;
    if (report.Started)
        log.Warn("net: a sound, shake or effect this machine's content started did not reach every player; "
                 "net_status counts why");
    if (report.Ended)
        log.Info("net: sounds, shakes and effects reach every player again after {} were lost over {} frame(s)",
                 report.Ended->Failures, report.Ended->Periods);
}
