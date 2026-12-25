#include <net/NetCosmeticRelay.h>

#include <core/logging/Logger.h>
#include <time/SimClock.h>

#include <array>
#include <vector>

namespace
{
constexpr std::size_t kLengthBytes = 2;
constexpr std::size_t kBatchHeaderBytes = kNetPayloadKindBytes + 8;
constexpr std::size_t kLargestVerbBytes = kNetMaxFragmentPayloadBytes - kBatchHeaderBytes - kLengthBytes;

bool HasWaitedTooLong(std::uint64_t since, NetSimulationTick now)
{
    return now.Index > since + TicksToCover(kNetCosmeticWaitSeconds, now.SecondsPerTick);
}

bool HasRoom(const NetSession& session, PeerId peer)
{
    const NetPeer* found = session.FindPeer(peer);
    return found != nullptr && found->Channels.ReliableWindowUsed() < kNetCosmeticReliableShare;
}
} // namespace

void NetCosmeticRelay::DropExpired(NetSimulationTick now)
{
    // A producer that names no tick means this one.
    for (CosmeticVerbRecord& record : Pending.Records())
        if (record.Tick == 0)
            record.Tick = now.Index;
    const auto expired = [&](const auto& verb) { return HasWaitedTooLong(verb.Tick, now); };
    SentSums.Expired += std::erase_if(Pending.Records(), expired) + std::erase_if(Encoded, expired);
}

void NetCosmeticRelay::Encode(const VerbRegistry& verbs, const NetVerbNames& names)
{
    std::array<std::byte, kLargestVerbBytes> scratch;
    std::erase_if(Pending.Records(), [&](const CosmeticVerbRecord& record) {
        if (Encoded.size() >= CosmeticVerbLog::kCapacity)
        {
            ++SentSums.OverLimit;
            return true;
        }
        const VerbDefinition* definition = verbs.Get(record.Verb);
        NetWriter writer(scratch);
        const NetVerbEncode result = definition != nullptr
            ? NetEncodeCosmeticVerb(*definition, record.Arguments, record.GravityFrame, names, writer)
            : NetVerbEncode::Unsendable;
        if (result == NetVerbEncode::Unnamed)
            return false;
        if (result == NetVerbEncode::Unsendable)
            ++SentSums.Unsendable;
        else
            Encoded.push_back({ record.Tick, { writer.Written().begin(), writer.Written().end() } });
        return true;
    });
}

std::uint32_t NetCosmeticRelay::Pack(NetWriter& batch)
{
    std::uint32_t packed = 0;
    while (packed < Encoded.size()
           && batch.Size() + kLengthBytes + Encoded[packed].Bytes.size() <= kNetMaxFragmentPayloadBytes)
        batch.WriteBytes(Encoded[packed++].Bytes, kLargestVerbBytes);
    Encoded.erase(Encoded.begin(), Encoded.begin() + packed);
    return packed;
}

NetCosmeticRelay::PublishStats NetCosmeticRelay::Publish(NetSession& session, const VerbRegistry& verbs,
                                                         const NetVerbNames& names, NetSimulationTick now)
{
    PublishStats stats;
    const std::uint64_t overLimit = Pending.TakeRefused();
    const std::vector<PeerId> peers = session.ConnectedPeers();
    if (peers.empty())
    {
        Pending.Clear();
        Encoded.clear();
        return stats;
    }
    SentSums.OverLimit += overLimit;
    DropExpired(now);
    Encode(verbs, names);
    if (Encoded.empty())
        return stats;

    std::array<std::byte, kNetMaxFragmentPayloadBytes> buffer;
    NetWriter batch(buffer);
    batch.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::CosmeticVerb));
    batch.WriteU64(now.Index);
    const std::uint32_t packed = Pack(batch);
    if (packed == 0)
        return stats;

    SentSums.Verbs += packed;
    for (const PeerId peer : peers)
    {
        if (!HasRoom(session, peer) || !session.Send(peer, NetChannelKind::ReliableOrdered, batch.Written()))
        {
            SentSums.MissedByPeers += packed;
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
    const bool late = now.Index > batch.Tick + TicksToCover(kNetCosmeticLateSeconds, now.SecondsPerTick);
    for (const std::vector<std::byte>& bytes : batch.Verbs)
    {
        NetCosmeticVerb verb;
        const NetVerbDecode decoded = NetDecodeCosmeticVerb(bytes, names, verb);
        if (decoded == NetVerbDecode::Malformed)
            return false;
        if (late)
        {
            ++ReceivedSums.Late;
            continue;
        }
        const VerbAdmission answer = decoded == NetVerbDecode::Unknown ? VerbAdmission::UnresolvedReference
                                                                       : NetRunCosmeticVerb(verb, verbs);
        if (answer == VerbAdmission::Accepted)
            ++ReceivedSums.Run;
        else if (answer == VerbAdmission::UnresolvedReference)
            ++ReceivedSums.Unknown;
        else
            ++ReceivedSums.Rejected;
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
        log.Info("net: sounds, shakes and effects reach every player again after {} loss(es) over {} frame(s)",
                 report.Ended->Failures, report.Ended->Periods);
}
