#include <net/NetChannel.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

namespace
{
    // Shortest signed distance around the 16-bit circle. Comparing sequences as
    // plain integers reads a wrap as sixty-five thousand packets of reordering
    // and throws away everything after it.
    constexpr std::uint16_t kSequenceHalf = 32768;

    // Where the ack window sits in every packet, so a resend can refresh it in
    // place rather than rebuilding the packet around unchanged payload bytes.
    constexpr std::size_t kAckOffset = 4;
    constexpr std::size_t kAckBitsOffset = 6;
}

static_assert(kNetReliableWindow <= kNetAckHistoryBits + 1,
              "the reliable send window must fit the ack window: a datagram the "
              "receiver cannot acknowledge resends forever");

bool NetSequenceGreaterThan(std::uint16_t lhs, std::uint16_t rhs)
{
    return ((lhs > rhs) && (lhs - rhs <= kSequenceHalf))
        || ((lhs < rhs) && (rhs - lhs > kSequenceHalf));
}

std::vector<std::byte> NetChannelSet::BuildPacket(NetChannelKind kind,
                                                  std::uint16_t packetSequence,
                                                  std::span<const std::byte> payload,
                                                  std::uint16_t messageId,
                                                  std::uint8_t fragmentIndex,
                                                  std::uint8_t fragmentCount) const
{
    std::vector<std::byte> packet;
    packet.reserve(kNetPacketHeaderBytes + kNetReliableHeaderBytes + payload.size());

    const auto push16 = [&packet](std::uint16_t value) {
        packet.push_back(static_cast<std::byte>(value & 0xFF));
        packet.push_back(static_cast<std::byte>(value >> 8));
    };

    const bool fragmentedUnreliable = kind == NetChannelKind::UnreliableSequenced && fragmentCount > 1;
    packet.push_back(static_cast<std::byte>(kind));
    packet.push_back(static_cast<std::byte>(fragmentedUnreliable ? kNetPacketFragmented : 0));
    push16(packetSequence);
    // Every packet carries the ack window, whichever channel it belongs to, so
    // a steady stream of unreliable traffic acknowledges reliable messages
    // without the reliable channel having to send anything of its own.
    push16(NewestReliable);
    for (int shift = 0; shift < 32; shift += 8)
        packet.push_back(static_cast<std::byte>((ReliableHistory >> shift) & 0xFF));

    if (kind == NetChannelKind::ReliableOrdered)
        push16(messageId);
    if (kind == NetChannelKind::ReliableOrdered || fragmentedUnreliable)
    {
        packet.push_back(static_cast<std::byte>(fragmentIndex));
        packet.push_back(static_cast<std::byte>(fragmentCount));
    }

    packet.insert(packet.end(), payload.begin(), payload.end());
    return packet;
}

bool NetChannelSet::Send(NetChannelKind kind, std::span<const std::byte> message, NetReliableUse use)
{
    if (kind == NetChannelKind::UnreliableSequenced)
    {
        if (message.size() > kNetMaxUnreliableMessageBytes)
            return false;
        if (message.size() <= kNetMaxPayloadBytes)
        {
            PendingUnreliable.push_back(Packet{ BuildPacket(kind, NextUnreliableSequence++, message, 0, 0, 1) });
            return true;
        }
        // Consecutive sequences, so each fragment's sequence less its index
        // names the message.
        const std::size_t count =
            (message.size() + kNetMaxUnreliableFragmentPayloadBytes - 1) / kNetMaxUnreliableFragmentPayloadBytes;
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::size_t offset = index * kNetMaxUnreliableFragmentPayloadBytes;
            const std::size_t length = std::min(kNetMaxUnreliableFragmentPayloadBytes, message.size() - offset);
            PendingUnreliable.push_back(Packet{ BuildPacket(kind, NextUnreliableSequence++,
                                                            message.subspan(offset, length), 0,
                                                            static_cast<std::uint8_t>(index),
                                                            static_cast<std::uint8_t>(count)) });
        }
        return true;
    }

    if (message.size() > kNetMaxReliableMessageBytes)
        return false;

    const std::size_t fragmentCount =
        message.empty()
            ? 1
            : (message.size() + kNetMaxFragmentPayloadBytes - 1) / kNetMaxFragmentPayloadBytes;

    // Each fragment is a datagram, so a fragmented message counts for all of them.
    if (!HasReliableRoom(use, fragmentCount))
        return false;

    const std::uint16_t messageId = NextMessageId++;
    for (std::size_t index = 0; index < fragmentCount; ++index)
    {
        const std::size_t offset = index * kNetMaxFragmentPayloadBytes;
        const std::size_t length =
            message.empty()
                ? 0
                : std::min(kNetMaxFragmentPayloadBytes, message.size() - offset);
        const std::uint16_t sequence = NextReliableSequence++;
        // Wrapping onto zero would reopen the same hole 65535 messages into a
        // session rather than at the start of one.
        if (NextReliableSequence == 0)
            NextReliableSequence = 1;
        Outstanding.push_back(Outbound{
            .Sequence = sequence,
            .Use = use,
            .Packet = BuildPacket(kind,
                                  sequence,
                                  message.subspan(offset, length),
                                  messageId,
                                  static_cast<std::uint8_t>(index),
                                  static_cast<std::uint8_t>(fragmentCount)),
        });
    }
    return true;
}

bool NetChannelSet::HasReliableRoom(NetReliableUse use, std::size_t datagrams) const
{
    const std::size_t used = ReliableWindowUsed();
    const auto facts =
        static_cast<std::size_t>(std::ranges::count(Outstanding, NetReliableUse::LastingFacts, &Outbound::Use));
    switch (use)
    {
    case NetReliableUse::Session: return used + datagrams <= kNetReliableWindow;
    case NetReliableUse::CosmeticVerbs: return used - facts + datagrams <= kNetCosmeticReliableShare;
    case NetReliableUse::LastingFacts:
        return facts + datagrams <= kNetFactReliableShare
            && used + datagrams <= kNetCosmeticReliableShare + kNetFactReliableShare;
    }
    return false;
}

std::size_t NetChannelSet::ReliableWindowUsed() const
{
    // The span of sequences and not the count of datagrams: one straggler behind newer, acknowledged ones would
    // otherwise fall further back than the ack history is deep, and resend for the life of the session.
    return Outstanding.empty() ? 0
                               : static_cast<std::uint16_t>(NextReliableSequence - Outstanding.front().Sequence);
}

std::vector<NetChannelSet::Packet> NetChannelSet::Drain(double nowSeconds)
{
    std::vector<Packet> out;

    for (Outbound& outbound : Outstanding)
    {
        const bool due =
            !outbound.EverSent
            || (nowSeconds - outbound.LastSentSeconds) >= ResendSeconds;
        if (!due)
            continue;

        if (outbound.EverSent)
            ++ResendCount;

        // The ack window is refreshed in place before every send: a resend that
        // repeated a stale ack would tell the peer nothing it did not already
        // know, and the ack is the only thing in the packet that has aged.
        std::vector<std::byte>& packet = outbound.Packet;
        packet[kAckOffset] = static_cast<std::byte>(NewestReliable & 0xFF);
        packet[kAckOffset + 1] = static_cast<std::byte>(NewestReliable >> 8);
        for (int shift = 0; shift < 32; shift += 8)
        {
            packet[kAckBitsOffset + shift / 8] =
                static_cast<std::byte>((ReliableHistory >> shift) & 0xFF);
        }

        out.push_back(Packet{ packet });
        outbound.EverSent = true;
        outbound.LastSentSeconds = nowSeconds;
    }

    // After the reliable ones, so what a frame says about an entity arrives before the snapshot that ends it.
    out.insert(out.end(), std::make_move_iterator(PendingUnreliable.begin()),
               std::make_move_iterator(PendingUnreliable.end()));
    PendingUnreliable.clear();
    return out;
}

void NetChannelSet::AckOutbound(std::uint16_t ack, std::uint32_t ackBits)
{
    // Nothing received, so nothing proved. Every packet carries an ack whether
    // or not its sender has anything to report, and reading the empty one as
    // proof of sequence zero is how a first reliable message retired itself
    // against a peer that had never seen it.
    if (ack == 0)
        return;

    const auto acked = [&](std::uint16_t sequence) {
        if (sequence == ack)
            return true;
        if (NetSequenceGreaterThan(sequence, ack))
            return false;
        const std::uint16_t distance = static_cast<std::uint16_t>(ack - sequence);
        if (distance == 0 || distance > kNetAckHistoryBits)
            return false;
        return (ackBits & (1u << (distance - 1))) != 0;
    };

    std::erase_if(Outstanding,
                  [&](const Outbound& outbound) { return acked(outbound.Sequence); });
}

void NetChannelSet::RecordReliableReceipt(std::uint16_t sequence)
{
    if (!SeenReliable)
    {
        SeenReliable = true;
        NewestReliable = sequence;
        ReliableHistory = 0;
        return;
    }

    if (NetSequenceGreaterThan(sequence, NewestReliable))
    {
        const std::uint16_t shift = static_cast<std::uint16_t>(sequence - NewestReliable);
        // The old newest becomes a history bit; anything shifted past 32 falls
        // off, which is what bounds the window.
        if (shift >= kNetAckHistoryBits)
            ReliableHistory = 0;
        else
            ReliableHistory = (ReliableHistory << shift) | (1u << (shift - 1));
        NewestReliable = sequence;
        return;
    }

    const std::uint16_t distance = static_cast<std::uint16_t>(NewestReliable - sequence);
    if (distance > 0 && distance <= kNetAckHistoryBits)
        ReliableHistory |= (1u << (distance - 1));
}

std::vector<std::vector<std::byte>> NetChannelSet::Receive(
    std::span<const std::byte> packet, NetDecodeError& error)
{
    error = NetDecodeError::None;
    std::vector<std::vector<std::byte>> delivered;

    if (packet.size() < kNetPacketHeaderBytes)
    {
        error = NetDecodeError::Truncated;
        return delivered;
    }

    const auto read16 = [&packet](std::size_t at) {
        return static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(packet[at])
            | (static_cast<std::uint16_t>(packet[at + 1]) << 8));
    };

    // Membership, not an upper bound. The bound worked only while the kinds
    // started at zero, and they no longer do: a leading byte below the range
    // would have been cast to a kind nothing handles and fallen through the
    // channel-specific branches as though it were reliable.
    const auto kindRaw = static_cast<std::uint8_t>(packet[0]);
    if (kindRaw != static_cast<std::uint8_t>(NetChannelKind::UnreliableSequenced)
        && kindRaw != static_cast<std::uint8_t>(NetChannelKind::ReliableOrdered))
    {
        error = NetDecodeError::UnknownMessage;
        return delivered;
    }
    const auto kind = static_cast<NetChannelKind>(kindRaw);
    const std::uint16_t sequence = read16(2);
    const std::uint16_t ack = read16(kAckOffset);
    std::uint32_t ackBits = 0;
    for (int shift = 0; shift < 32; shift += 8)
        ackBits |= static_cast<std::uint32_t>(packet[kAckBitsOffset + shift / 8]) << shift;

    // Acks ride every packet, so this runs before anything channel-specific.
    AckOutbound(ack, ackBits);

    if (kind == NetChannelKind::UnreliableSequenced)
        return ReceiveUnreliable(packet, sequence, error);

    if (packet.size() < kNetPacketHeaderBytes + kNetReliableHeaderBytes)
    {
        error = NetDecodeError::Truncated;
        return delivered;
    }

    const std::uint16_t messageId = read16(kNetPacketHeaderBytes);
    const auto fragmentIndex =
        static_cast<std::uint8_t>(packet[kNetPacketHeaderBytes + 2]);
    const auto fragmentCount =
        static_cast<std::uint8_t>(packet[kNetPacketHeaderBytes + 3]);

    // Checked before either value sizes or indexes anything.
    if (fragmentCount == 0 || fragmentCount > kNetMaxFragments
        || fragmentIndex >= fragmentCount)
    {
        error = NetDecodeError::Malformed;
        return delivered;
    }

    RecordReliableReceipt(sequence);

    const std::span<const std::byte> payload =
        packet.subspan(kNetPacketHeaderBytes + kNetReliableHeaderBytes);

    // Ordering is by message id, so a duplicate of an already-delivered message
    // is discarded before any reassembly state is touched for it.
    if (NetSequenceGreaterThan(NextReliableDelivery, messageId))
    {
        ++DuplicateCount;
        return delivered;
    }

    std::vector<std::byte> message;
    if (fragmentCount > 1)
    {
        std::optional<std::vector<std::byte>> whole;
        if (!Reassemble(Reassemblies, kNetMaxPendingReassemblies, messageId, fragmentIndex, fragmentCount, payload,
                        whole))
        {
            error = NetDecodeError::Malformed;
            return delivered;
        }
        if (!whole)
            return delivered;
        message = std::move(*whole);
    }
    else
    {
        message.assign(payload.begin(), payload.end());
    }

    if (messageId != NextReliableDelivery)
    {
        // Arrived early. Held until the gap fills, because ordered means
        // ordered: releasing it now would hand the session a later message
        // before an earlier one it may depend on.
        if (!Held.contains(messageId))
            Held.emplace(messageId, std::move(message));
        else
            ++DuplicateCount;
        return delivered;
    }

    delivered.push_back(std::move(message));
    ++NextReliableDelivery;

    // Releasing this one may have completed the run behind it.
    for (auto it = Held.find(NextReliableDelivery); it != Held.end();
         it = Held.find(NextReliableDelivery))
    {
        delivered.push_back(std::move(it->second));
        Held.erase(it);
        ++NextReliableDelivery;
    }

    return delivered;
}

bool NetChannelSet::Reassemble(std::deque<Reassembly>& open, std::size_t cap, std::uint16_t id, std::uint8_t index,
                               std::uint8_t count, std::span<const std::byte> payload,
                               std::optional<std::vector<std::byte>>& whole)
{
    whole.reset();
    auto found = std::ranges::find(open, id, &Reassembly::MessageId);
    // The same id arriving with a different fragment count is a peer
    // contradicting itself; the partial state is not safe to extend.
    if (found != open.end() && found->Count != count)
        return false;
    if (found == open.end())
    {
        // Oldest out first. What a peer can make the receiver hold while a
        // reassembly never completes is bounded here, not by the peer.
        if (open.size() >= cap)
            open.pop_front();
        open.push_back(Reassembly{
            .MessageId = id,
            .Count = count,
            .Received = 0,
            .Parts = std::vector<std::vector<std::byte>>(count),
            .Seen = std::vector<bool>(count, false),
        });
        found = std::prev(open.end());
    }
    if (!found->Seen[index])
    {
        found->Seen[index] = true;
        ++found->Received;
        found->Parts[index].assign(payload.begin(), payload.end());
    }
    if (found->Received < found->Count)
        return true;
    std::vector<std::byte> message;
    for (const std::vector<std::byte>& part : found->Parts)
        message.insert(message.end(), part.begin(), part.end());
    open.erase(found);
    whole = std::move(message);
    return true;
}

std::vector<std::vector<std::byte>> NetChannelSet::ReceiveUnreliable(std::span<const std::byte> packet,
                                                                     std::uint16_t sequence, NetDecodeError& error)
{
    std::vector<std::vector<std::byte>> delivered;
    std::size_t at = kNetPacketHeaderBytes;
    std::uint8_t index = 0;
    std::uint8_t count = 1;
    if ((static_cast<std::uint8_t>(packet[1]) & kNetPacketFragmented) != 0)
    {
        if (packet.size() < kNetPacketHeaderBytes + kNetUnreliableFragmentHeaderBytes)
        {
            error = NetDecodeError::Truncated;
            return delivered;
        }
        index = static_cast<std::uint8_t>(packet[at]);
        count = static_cast<std::uint8_t>(packet[at + 1]);
        at += kNetUnreliableFragmentHeaderBytes;
        // Checked before either value sizes or indexes anything.
        if (count < 2 || count > kNetMaxFragments || index >= count)
        {
            error = NetDecodeError::Malformed;
            return delivered;
        }
    }
    const auto message = static_cast<std::uint16_t>(sequence - index);
    if (SeenUnreliable && !NetSequenceGreaterThan(message, NewestUnreliable))
    {
        ++StaleCount;
        return delivered;
    }
    const std::span<const std::byte> payload = packet.subspan(at);
    std::optional<std::vector<std::byte>> whole;
    if (count == 1)
        whole.emplace(payload.begin(), payload.end());
    else if (!Reassemble(UnreliableReassemblies, kNetMaxPendingUnreliableReassemblies, message, index, count, payload,
                         whole))
    {
        error = NetDecodeError::Malformed;
        return delivered;
    }
    if (!whole)
        return delivered;
    SeenUnreliable = true;
    NewestUnreliable = message;
    // Whatever of an older message is still arriving is superseded now.
    std::erase_if(UnreliableReassemblies,
                  [&](const Reassembly& open) { return !NetSequenceGreaterThan(open.MessageId, message); });
    delivered.push_back(std::move(*whole));
    return delivered;
}
