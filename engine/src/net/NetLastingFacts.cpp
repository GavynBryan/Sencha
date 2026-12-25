#include <net/NetLastingFacts.h>

#include <core/logging/Logger.h>
#include <net/NetProtocol.h>

#include <algorithm>
#include <functional>
#include <utility>

namespace
{
// The first byte of each entry, so the numbers are wire format.
enum class WireEntry : std::uint8_t
{
    Is = 1,
    Over = 2,
};

void WriteKey(NetWriter& writer, WireEntry entry, const NetFactKey& key)
{
    writer.WriteU8(static_cast<std::uint8_t>(entry));
    writer.WriteU8(static_cast<std::uint8_t>(key.Kind));
    writer.WriteU64(key.Id);
}

bool ReadKey(NetReader& reader, WireEntry& entry, NetFactKey& key)
{
    std::uint8_t rawEntry = 0;
    std::uint8_t rawKind = 0;
    if (!reader.ReadU8(rawEntry) || !reader.ReadU8(rawKind) || !reader.ReadU64(key.Id))
        return false;
    entry = static_cast<WireEntry>(rawEntry);
    key.Kind = static_cast<NetFactKind>(rawKind);
    return entry == WireEntry::Is || entry == WireEntry::Over;
}
} // namespace

void NetFactPublisher::BeginPass(double now)
{
    Now = now;
    for (Fact& fact : Facts)
        fact.Named = false;
}

NetFactPublisher::Fact* NetFactPublisher::Name(const NetFactKey& key)
{
    const auto fact = std::ranges::lower_bound(Facts, key, {}, &Fact::Key);
    if (fact == Facts.end() || fact->Key != key)
        return nullptr;
    fact->Named = true;
    return &*fact;
}

const NetFactPublisher::Fact* NetFactPublisher::Find(const NetFactKey& key) const
{
    const auto fact = std::ranges::lower_bound(Facts, key, {}, &Fact::Key);
    return fact != Facts.end() && fact->Key == key ? &*fact : nullptr;
}

bool NetFactPublisher::Keep(const NetFactKey& key, ZoneId zone, std::uint64_t version)
{
    Fact* fact = Name(key);
    if (fact == nullptr)
        return false;
    fact->Zone = zone;
    return fact->Version == version || Now < fact->SetAt + kNetFactRestSeconds;
}

void NetFactPublisher::Set(const NetFactKey& key, ZoneId zone, std::uint64_t version, std::span<const std::byte> bytes,
                           std::uint32_t leftOut)
{
    Fact* fact = Name(key);
    if (fact == nullptr)
        fact = &*Facts.insert(std::ranges::lower_bound(Facts, key, {}, &Fact::Key), Fact{ .Key = key });
    fact->Named = true;
    fact->Zone = zone;
    fact->Version = version;
    fact->SetAt = Now;
    fact->Refused = bytes.size() > kNetMaxFactBytes;
    fact->LeftOut = leftOut;
    if (fact->Refused || (fact->Order != 0 && std::ranges::equal(fact->Bytes, bytes)))
        return;
    fact->Order = ++LastOrder;
    fact->Bytes.assign(bytes.begin(), bytes.end());
}

void NetFactPublisher::Refuse(const NetFactKey& key, ZoneId zone, std::uint64_t version)
{
    Set(key, zone, version, {});
    Name(key)->Refused = true;
}

void NetFactPublisher::Put(const NetFactKey& key, ZoneId zone, std::uint64_t version, NetEncodeResult wrote,
                           std::span<const std::byte> bytes, std::uint32_t leftOut)
{
    switch (wrote)
    {
    case NetEncodeResult::Ok: return Set(key, zone, version, bytes, leftOut);
    case NetEncodeResult::Unnamed: return Wait(key);
    case NetEncodeResult::Unsendable:
    case NetEncodeResult::OverLimit: return Refuse(key, zone, version);
    }
}

void NetFactPublisher::EndPass()
{
    std::erase_if(Facts, [](const Fact& fact) { return !fact.Named; });
}

std::size_t NetFactPublisher::RefusedNow() const
{
    return static_cast<std::size_t>(std::ranges::count_if(Facts, &Fact::Refused));
}

std::size_t NetFactPublisher::LeftOutNow() const
{
    std::size_t leftOut = 0;
    for (const Fact& fact : Facts)
        leftOut += fact.LeftOut;
    return leftOut;
}

NetFactPublisher::Peer& NetFactPublisher::PeerOf(PeerId id)
{
    const auto known = std::ranges::find(Peers, id, &Peer::Id);
    return known != Peers.end() ? *known : Peers.emplace_back(Peer{ .Id = id });
}

void NetFactPublisher::CollectDue(const Peer& peer, const std::function<bool(PeerId, ZoneId)>& holdsZone)
{
    Over.clear();
    Due.clear();
    const auto isFor = [&](const Fact& fact) {
        return !fact.Refused && (!fact.Zone.IsValid() || holdsZone(peer.Id, fact.Zone));
    };
    for (const Told& told : peer.Knows)
        if (const Fact* fact = Find(told.Key); fact == nullptr || !isFor(*fact))
            Over.push_back(told.Key);
    auto told = peer.Knows.begin();
    for (const Fact& fact : Facts)
    {
        told = std::find_if(told, peer.Knows.end(), [&](const Told& each) { return each.Key >= fact.Key; });
        const bool current = told != peer.Knows.end() && told->Key == fact.Key && told->Order == fact.Order;
        if (!current && isFor(fact))
            Due.push_back(&fact);
    }
    std::ranges::sort(Due, std::ranges::greater{}, &Fact::Order);
}

std::span<const std::byte> NetFactPublisher::Pack(Peer& peer)
{
    // One that does not fit a datagram goes in a message of its own.
    Message.resize(std::max(kNetMaxFragmentPayloadBytes,
                            Due.empty() ? 0 : kNetPayloadKindBytes + kNetFactKeyBytes + kNetFactLengthBytes + Due.back()->Bytes.size()));
    NetWriter writer(Message);
    writer.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::LastingFacts));
    for (; !Over.empty() && writer.Size() + kNetFactKeyBytes <= Message.size(); Over.pop_back())
    {
        WriteKey(writer, WireEntry::Over, Over.back());
        std::erase_if(peer.Knows, [&](const Told& told) { return told.Key == Over.back(); });
    }
    while (Over.empty() && !Due.empty()
           && writer.Size() + kNetFactKeyBytes + kNetFactLengthBytes + Due.back()->Bytes.size() <= Message.size())
    {
        const Fact& fact = *Due.back();
        WriteKey(writer, WireEntry::Is, fact.Key);
        writer.WriteBytes(fact.Bytes, kNetMaxFactBytes);
        auto told = std::ranges::lower_bound(peer.Knows, fact.Key, {}, &Told::Key);
        if (told == peer.Knows.end() || told->Key != fact.Key)
            told = peer.Knows.insert(told, { .Key = fact.Key });
        told->Order = fact.Order;
        Due.pop_back();
    }
    return writer.Written();
}

NetFactPublisher::PublishStats NetFactPublisher::Publish(NetSession& session,
                                                         const std::function<bool(PeerId, ZoneId)>& holdsZone)
{
    PublishStats stats;
    const std::vector<PeerId> connected = session.ConnectedPeers();
    std::erase_if(Peers, [&](const Peer& peer) { return std::ranges::find(connected, peer.Id) == connected.end(); });
    for (const PeerId id : connected)
    {
        Peer& peer = PeerOf(id);
        CollectDue(peer, holdsZone);
        while (!(Over.empty() && Due.empty()))
        {
            const std::vector<Told> before = peer.Knows;
            const std::span<const std::byte> message = Pack(peer);
            if (!session.Send(id, NetChannelKind::ReliableOrdered, message, NetReliableUse::LastingFacts))
            {
                peer.Knows = before;
                break;
            }
            stats.BytesQueued += message.size();
            ++stats.Messages;
        }
    }
    return stats;
}

void NetFactPublisher::ReportUntold(Logger& log)
{
    const RepeatedFailureLog::Report report = Refusing.EndPeriod(RefusedNow());
    if (report.Started)
        log.Warn("net: a hold or a logic graph of this machine's content cannot be sent to the other players; "
                 "net_status counts them");
    if (report.Ended)
        log.Info("net: every hold and logic graph can be sent again, after {} frame(s)", report.Ended->Periods);
    const RepeatedFailureLog::Report parts = LeavingOut.EndPeriod(LeftOutNow());
    if (parts.Started)
        log.Warn("net: a logic graph holds a value too long to be sent to the other players, who judge its conditions "
                 "without it; net_status counts them");
    if (parts.Ended)
        log.Info("net: no logic graph holds a value too long to be sent any more, after {} frame(s)", parts.Ended->Periods);
}

bool NetFactStore::Receive(std::span<const std::byte> payload)
{
    NetReader reader(payload);
    std::uint8_t kind = 0;
    if (!reader.ReadU8(kind) || static_cast<NetPayloadKind>(kind) != NetPayloadKind::LastingFacts)
        return false;
    while (!reader.AtEnd())
    {
        WireEntry entry{};
        NetFactKey key;
        std::vector<std::byte> bytes;
        if (!ReadKey(reader, entry, key) || (entry == WireEntry::Is && !reader.ReadBytes(bytes, kNetMaxFactBytes)))
            return false;
        auto fact = std::ranges::lower_bound(Facts, key, {}, &Fact::Key);
        const bool known = fact != Facts.end() && fact->Key == key;
        if (entry == WireEntry::Over)
        {
            if (known)
                Facts.erase(fact);
            continue;
        }
        if (!known)
            fact = Facts.insert(fact, Fact{ .Key = key, .Version = 0, .Bytes = {} });
        fact->Version = ++LastVersion;
        fact->Bytes = std::move(bytes);
    }
    return true;
}

std::span<const NetFactStore::Fact> NetFactStore::Of(NetFactKind kind) const
{
    const auto of = std::ranges::equal_range(Facts, kind, {}, [](const Fact& fact) { return fact.Key.Kind; });
    return { of.begin(), of.end() };
}
