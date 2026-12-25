#include <net/NetZoneScope.h>

#include <net/NetChannel.h>
#include <net/NetProtocol.h>

#include <algorithm>

namespace
{
    // Counts travel as 16 bits; a reliable message holds far fewer entries.
    constexpr std::size_t kMaxCount = 0xFFFF;

    // Ids ascend strictly and are authored, since an import binary-searches them.
    bool ReadIds(NetReader& reader, std::vector<PersistentEntityId>& out)
    {
        std::uint16_t count = 0;
        if (!reader.ReadU16(count) || count > reader.Remaining() / 8)
            return false;
        out.reserve(count);
        for (std::uint16_t index = 0; index < count; ++index)
        {
            std::uint64_t id = 0;
            if (!reader.ReadU64(id) || !IsAuthoredPersistentEntityId(PersistentEntityId{ id })
                || (!out.empty() && id <= out.back().Value))
                return false;
            out.push_back(PersistentEntityId{ id });
        }
        return true;
    }

    // Members are read whole. Every count is checked against what remains before anything is sized.
    bool ReadAccount(NetReader& reader, ZoneAccount& out)
    {
        if (!ReadIds(reader, out.Absent))
            return false;
        std::uint16_t moved = 0;
        if (!reader.ReadU16(moved) || moved > reader.Remaining() / 2)
            return false;
        out.Moved.resize(moved);
        for (std::vector<std::byte>& member : out.Moved)
            if (!reader.ReadBytes(member, kNetMaxReliableMessageBytes))
                return false;
        return ReadIds(reader, out.Left);
    }

    bool IsKnownVerb(std::uint8_t raw, NetZoneScopeVerb& out)
    {
        switch (static_cast<NetZoneScopeVerb>(raw))
        {
        case NetZoneScopeVerb::Grant:
        case NetZoneScopeVerb::Revoke:
        case NetZoneScopeVerb::Account:
            out = static_cast<NetZoneScopeVerb>(raw);
            return true;
        }
        return false;
    }
}

std::size_t NetZoneScopeUpdateBytes(const NetZoneScopeUpdate& update)
{
    std::size_t bytes = kNetPayloadKindBytes + 1 + 8;
    if (update.Verb == NetZoneScopeVerb::Revoke)
        return bytes;
    bytes += 2 + update.Account.Absent.size() * 8 + 2 + 2 + update.Account.Left.size() * 8;
    for (const std::vector<std::byte>& member : update.Account.Moved)
        bytes += 2 + member.size();
    return bytes;
}

bool NetZoneAccountMemberFits(std::span<const std::byte> payload)
{
    NetZoneScopeUpdate alone{ .Zone = ZoneId{ 1 }, .Verb = NetZoneScopeVerb::Account, .Account = {} };
    return !payload.empty()
        && NetZoneScopeUpdateBytes(alone) + 2 + payload.size() <= kNetMaxReliableMessageBytes;
}

NetZoneAccountLeftOut NetFitZoneAccount(NetZoneScopeUpdate& update, std::size_t budget)
{
    NetZoneAccountLeftOut left;
    ZoneAccount& account = update.Account;
    std::size_t bytes = NetZoneScopeUpdateBytes(update);
    while (bytes > budget && !account.Moved.empty())
    {
        if (account.Moved.size() == 1 && bytes <= kNetMaxReliableMessageBytes)
            return left;
        bytes -= 2 + account.Moved.back().size();
        account.Moved.pop_back();
        ++left.Moved;
    }
    const std::size_t over = bytes > budget ? (bytes - budget + 7) / 8 : 0;
    left.Absent = std::min(over, account.Absent.size());
    account.Absent.resize(account.Absent.size() - left.Absent);
    return left;
}

std::size_t NetEncodeZoneScopeUpdate(const NetZoneScopeUpdate& update,
                                     std::span<std::byte> out)
{
    // Zone zero is the invalid id, and there is no such room to grant or
    // revoke. Refused at the encoder so it can never be a decoder's problem.
    if (!update.Zone.IsValid())
        return 0;
    const ZoneAccount& account = update.Account;
    if (account.Absent.size() > kMaxCount || account.Moved.size() > kMaxCount || account.Left.size() > kMaxCount)
        return 0;

    NetWriter writer(out);
    writer.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::ZoneScope));
    writer.WriteU8(static_cast<std::uint8_t>(update.Verb));
    writer.WriteU64(update.Zone.Value);
    if (update.Verb != NetZoneScopeVerb::Revoke)
    {
        writer.WriteU16(static_cast<std::uint16_t>(account.Absent.size()));
        for (const PersistentEntityId id : account.Absent)
            writer.WriteU64(id.Value);
        writer.WriteU16(static_cast<std::uint16_t>(account.Moved.size()));
        for (const std::vector<std::byte>& member : account.Moved)
            writer.WriteBytes(member, kNetMaxReliableMessageBytes);
        writer.WriteU16(static_cast<std::uint16_t>(account.Left.size()));
        for (const PersistentEntityId id : account.Left)
            writer.WriteU64(id.Value);
    }
    return writer.Overflowed() ? 0 : writer.Size();
}

bool NetDecodeZoneScopeUpdate(std::span<const std::byte> bytes,
                              NetZoneScopeUpdate& out)
{
    if (bytes.size() < kNetPayloadKindBytes)
        return false;
    if (static_cast<NetPayloadKind>(bytes[0]) != NetPayloadKind::ZoneScope)
        return false;

    NetReader reader(bytes.subspan(kNetPayloadKindBytes));
    std::uint8_t rawVerb = 0;
    if (!reader.ReadU8(rawVerb) || !IsKnownVerb(rawVerb, out.Verb))
        return false;

    std::uint64_t zone = 0;
    if (!reader.ReadU64(zone) || zone == 0)
        return false;
    out.Zone = ZoneId{ zone };
    out.Account = {};
    if (out.Verb != NetZoneScopeVerb::Revoke && !ReadAccount(reader, out.Account))
        return false;

    // Trailing bytes are an error here for the same reason they are in every
    // other decoder: one that ignores them lets a peer smuggle content past a
    // reviewer's reading of the format.
    return reader.AtEnd();
}

std::size_t NetEncodeZoneAck(ZoneId zone, std::span<std::byte> out)
{
    if (!zone.IsValid())
        return 0;

    NetWriter writer(out);
    writer.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::ZoneAck));
    writer.WriteU64(zone.Value);
    return writer.Overflowed() ? 0 : writer.Size();
}

bool NetDecodeZoneAck(std::span<const std::byte> bytes, ZoneId& out)
{
    if (bytes.size() < kNetPayloadKindBytes)
        return false;
    if (static_cast<NetPayloadKind>(bytes[0]) != NetPayloadKind::ZoneAck)
        return false;

    NetReader reader(bytes.subspan(kNetPayloadKindBytes));
    std::uint64_t zone = 0;
    if (!reader.ReadU64(zone) || zone == 0)
        return false;
    out = ZoneId{ zone };
    return reader.AtEnd();
}

//=============================================================================
// The per-peer state
//=============================================================================

NetZoneScope::Entry* NetZoneScope::Find(ZoneId zone)
{
    const auto at = std::lower_bound(
        Zones_.begin(), Zones_.end(), zone,
        [](const Entry& held, ZoneId id) { return held.Zone.Value < id.Value; });
    return at != Zones_.end() && at->Zone == zone ? &*at : nullptr;
}

const NetZoneScope::Entry* NetZoneScope::Find(ZoneId zone) const
{
    return const_cast<NetZoneScope*>(this)->Find(zone);
}

bool NetZoneScope::Grant(ZoneId zone)
{
    if (!zone.IsValid())
        return false;

    const auto at = std::lower_bound(
        Zones_.begin(), Zones_.end(), zone,
        [](const Entry& held, ZoneId id) { return held.Zone.Value < id.Value; });
    if (at != Zones_.end() && at->Zone == zone)
        return false;  // Already loading it, or already holding it.

    Zones_.insert(at, Entry{ .Zone = zone, .State = NetZoneScopeState::Granted, .Accounted = {} });
    return true;
}

bool NetZoneScope::Revoke(ZoneId zone)
{
    Entry* held = Find(zone);
    if (held == nullptr)
        return false;

    // Dropped rather than marked, and dropped now rather than when the peer
    // answers. The authority must stop sending state for the zone the moment it
    // decides the peer should let it go; waiting for a confirmation would leave
    // a window where it is still filling a room it has just closed. There is
    // nothing to confirm anyway -- unloading cannot fail.
    Zones_.erase(Zones_.begin() + (held - Zones_.data()));
    return true;
}

bool NetZoneScope::Acknowledge(ZoneId zone)
{
    Entry* held = Find(zone);
    if (held == nullptr)
        return false;
    held->State = NetZoneScopeState::Acked;
    return true;
}

const ZoneAccountIds* NetZoneScope::AccountedOf(ZoneId zone) const
{
    const Entry* held = Find(zone);
    return held == nullptr ? nullptr : &held->Accounted;
}

void NetZoneScope::SetAccounted(ZoneId zone, ZoneAccountIds told)
{
    if (Entry* held = Find(zone))
        held->Accounted = std::move(told);
}

const ZoneAccountIds* NetZoneScope::UnscopedAccountedOf(ZoneId zone) const
{
    const auto found = std::ranges::find(Unscoped_, zone, &Entry::Zone);
    return found == Unscoped_.end() ? nullptr : &found->Accounted;
}

void NetZoneScope::SetUnscopedAccounted(ZoneId zone, ZoneAccountIds told)
{
    const auto found = std::ranges::find(Unscoped_, zone, &Entry::Zone);
    if (found != Unscoped_.end())
        found->Accounted = std::move(told);
    else
        Unscoped_.push_back(Entry{ .Zone = zone, .State = NetZoneScopeState::Acked, .Accounted = std::move(told) });
}

void NetZoneScope::RetainUnscoped(std::span<const ZoneId> zones)
{
    std::erase_if(Unscoped_, [&](const Entry& entry) { return std::ranges::find(zones, entry.Zone) == zones.end(); });
    std::erase_if(Confirmed_, [&](ZoneId zone) { return std::ranges::find(zones, zone) == zones.end(); });
}

void NetZoneScope::ConfirmUngated(ZoneId zone)
{
    const auto at = std::ranges::lower_bound(Confirmed_, zone.Value, {}, &ZoneId::Value);
    if (zone.IsValid() && (at == Confirmed_.end() || *at != zone))
        Confirmed_.insert(at, zone);
}

bool NetZoneScope::HasConfirmedUngated(ZoneId zone) const
{
    return std::ranges::binary_search(Confirmed_, zone.Value, {}, &ZoneId::Value);
}

NetZoneScopeState NetZoneScope::StateOf(ZoneId zone) const
{
    const Entry* held = Find(zone);
    return held == nullptr ? NetZoneScopeState::None : held->State;
}

bool NetZoneScope::MayBeToldOf(ZoneId zone, std::span<const ZoneId> streamed) const
{
    if (!zone.IsValid())
        return true;
    return std::ranges::binary_search(streamed, zone.Value, {}, &ZoneId::Value) ? CanReceive(zone)
                                                                                : HasConfirmedUngated(zone);
}

bool NetZoneScope::CanReceive(ZoneId zone) const
{
    if (!zone.IsValid())
        return true;
    return StateOf(zone) == NetZoneScopeState::Acked;
}
