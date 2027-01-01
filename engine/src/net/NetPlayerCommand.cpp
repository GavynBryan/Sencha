#include <net/NetPlayerCommand.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    // Widths. Six bits carry the action cap, eight carry how far back a record
    // sits from the newest one in the same command.
    constexpr std::uint8_t kActionCountBits = 6;
    constexpr std::uint8_t kTickDeltaBits = 8;
    constexpr std::uint8_t kFlagBits = 5;
    constexpr std::uint8_t kEdgeCountBits = 6;
    constexpr std::uint8_t kEdgeActionBits = 5;
    constexpr std::uint8_t kEdgeKindBits = 2;
    constexpr std::uint64_t kMaxTickDelta = 255;

    // Yaw travels at full width: it is a running total with no bound the input
    // layer promises, so a range would silently wrap someone who kept turning.
    // Pitch is bounded by the neck it describes, so sixteen bits over that
    // range is finer than any display can show.
    constexpr std::uint8_t kPitchBits = 16;
    constexpr float kPitchLimit = 1.5707964f;
    constexpr std::size_t kAimBits = 32 + kPitchBits;

    static_assert(kNetMaxCommandActions <= (1u << kActionCountBits),
                  "the action cap has to be expressible in the count field");
    static_assert(kNetMaxCommandActions <= (1u << kEdgeActionBits),
                  "every action an edge can name has to fit its field");
    static_assert(InputActionEdgeList::Capacity < (1u << kEdgeCountBits),
                  "a full edge list has to be expressible in the count field");

    void WritePitch(float pitch, NetBitWriter& writer)
    {
        const float clamped = std::clamp(pitch, -kPitchLimit, kPitchLimit);
        const float unit = (clamped + kPitchLimit) / (2.0f * kPitchLimit);
        constexpr std::uint32_t steps = (1u << kPitchBits) - 1u;
        writer.WriteBits(
            static_cast<std::uint32_t>(unit * static_cast<float>(steps) + 0.5f),
            kPitchBits);
    }

    [[nodiscard]] bool ReadPitch(NetBitReader& reader, float& pitch)
    {
        std::uint32_t raw = 0;
        if (!reader.ReadBits(kPitchBits, raw))
            return false;
        constexpr std::uint32_t steps = (1u << kPitchBits) - 1u;
        const float unit = static_cast<float>(raw) / static_cast<float>(steps);
        pitch = unit * (2.0f * kPitchLimit) - kPitchLimit;
        return true;
    }

    [[nodiscard]] bool HasAxis(const InputActionValue& value)
    {
        return value.X != 0.0f || value.Y != 0.0f;
    }

    // Exactly what one record costs, including the bit that says whether
    // another follows it. Axes are counted rather than assumed because most
    // actions are buttons, and a bound that assumed otherwise would refuse
    // redundancy that fits comfortably.
    [[nodiscard]] std::size_t RecordBits(const NetCommandRecord& record,
                                         std::uint8_t actionCount,
                                         bool newest)
    {
        std::size_t bits = (newest ? 0 : kTickDeltaBits) + kAimBits + 1 + (record.Serial != 0 ? 32 : 0);
        for (std::uint8_t index = 0; index < actionCount; ++index)
        {
            bits += kFlagBits + 1;
            if (HasAxis(record.Actions[index]))
                bits += 64;
        }
        bits += kEdgeCountBits;
        for (const InputActionEdge& edge : record.Edges.View())
            if (edge.Action < actionCount)
                bits += kEdgeActionBits + kEdgeKindBits;
        return bits + 1;
    }

    void WriteRecord(const NetCommandRecord& record, std::uint8_t actionCount,
                     NetBitWriter& writer)
    {
        writer.WriteFloat(record.Yaw);
        WritePitch(record.Pitch, writer);
        writer.WriteBool(record.Serial != 0);
        if (record.Serial != 0)
            writer.WriteBits(record.Serial, 32);

        for (std::uint8_t index = 0; index < actionCount; ++index)
        {
            const InputActionValue& value = record.Actions[index];
            writer.WriteBits(static_cast<std::uint32_t>(value.Flags), kFlagBits);

            // Axes travel at full width. An action's magnitude is not bounded
            // by anything the input layer promises -- a pointer delta is an
            // axis too -- so a quantized range would silently clamp a value the
            // sender meant.
            const bool axis = HasAxis(value);
            writer.WriteBool(axis);
            if (axis)
            {
                writer.WriteFloat(value.X);
                writer.WriteFloat(value.Y);
            }
        }

        std::uint32_t edges = 0;
        for (const InputActionEdge& edge : record.Edges.View())
            if (edge.Action < actionCount)
                ++edges;
        writer.WriteBits(edges, kEdgeCountBits);
        for (const InputActionEdge& edge : record.Edges.View())
        {
            if (edge.Action >= actionCount)
                continue;
            writer.WriteBits(edge.Action, kEdgeActionBits);
            writer.WriteBits(static_cast<std::uint32_t>(edge.Kind), kEdgeKindBits);
        }
    }

    [[nodiscard]] bool ReadRecord(NetBitReader& reader, std::uint8_t actionCount,
                                  NetCommandRecord& record)
    {
        record.ActionCount = actionCount;
        if (!reader.ReadFloat(record.Yaw) || !ReadPitch(reader, record.Pitch))
            return false;
        // A non-finite aim frames every wish direction derived from it, so it
        // is refused at the boundary rather than downstream.
        if (!std::isfinite(record.Yaw))
            return false;
        bool relocated = false;
        if (!reader.ReadBool(relocated) || (relocated && !reader.ReadBits(32, record.Serial)))
            return false;

        for (std::uint8_t index = 0; index < actionCount; ++index)
        {
            std::uint32_t flags = 0;
            if (!reader.ReadBits(kFlagBits, flags))
                return false;

            InputActionValue value;
            value.Flags = static_cast<InputActionFlags>(flags);

            bool axis = false;
            if (!reader.ReadBool(axis))
                return false;
            if (axis)
            {
                if (!reader.ReadFloat(value.X) || !reader.ReadFloat(value.Y))
                    return false;
                // A non-finite axis poisons every consumer downstream of it and
                // is the first thing anyone sends when probing a server.
                if (!std::isfinite(value.X) || !std::isfinite(value.Y))
                    return false;
            }
            record.Actions[index] = value;
        }

        std::uint32_t edges = 0;
        if (!reader.ReadBits(kEdgeCountBits, edges) || edges > InputActionEdgeList::Capacity)
            return false;
        record.Edges.Clear();
        for (std::uint32_t index = 0; index < edges; ++index)
        {
            std::uint32_t action = 0;
            std::uint32_t kind = 0;
            if (!reader.ReadBits(kEdgeActionBits, action) || !reader.ReadBits(kEdgeKindBits, kind))
                return false;
            if (action >= actionCount || kind > static_cast<std::uint32_t>(InputEdgeKind::InterruptedRelease))
                return false;
            record.Edges.Append({ static_cast<std::uint8_t>(action), static_cast<InputEdgeKind>(kind) });
        }
        return true;
    }

    // What a tick that is filled in keeps.
    //
    // Held survives: a player holding forward through a dropped datagram is
    // still holding forward. The edges do not: repeating a press would fire the
    // same jump again on every filled tick. Fired is the action's own mode
    // stamped by the sender, and the receiver does not know which mode that
    // was -- but a fire that is still held is a hold-mode fire and belongs with
    // the hold, while one that is not is an edge and goes with the edges.
    void ClearEdges(InputActionValue& value)
    {
        const bool held = value.IsHeld();
        InputActionFlags flags = InputActionFlags::None;
        if (held)
        {
            flags |= InputActionFlags::Held;
            if (value.WasFired())
                flags |= InputActionFlags::Fired;
        }
        value.Flags = flags;
    }

    // Puts the edges of a record that is not run ahead of a newer one's own, in
    // order: a press that lived only there is a request the player made once.
    // Levels and axes are states, and the newer record's are the true ones.
    void CarryEdges(const NetCommandRecord& older, NetCommandRecord& newer)
    {
        constexpr std::uint8_t edgeMask =
            static_cast<std::uint8_t>(InputActionFlags::Pressed)
            | static_cast<std::uint8_t>(InputActionFlags::Released)
            | static_cast<std::uint8_t>(InputActionFlags::Fired)
            | static_cast<std::uint8_t>(InputActionFlags::Interrupted);

        InputActionEdgeList carried = older.Edges;
        for (const InputActionEdge& edge : newer.Edges.View())
            carried.Append(edge);
        carried.Overflowed = carried.Overflowed || newer.Edges.Overflowed;
        newer.Edges = carried;

        const std::uint8_t count = std::min(older.ActionCount, newer.ActionCount);
        for (std::uint8_t index = 0; index < count; ++index)
        {
            const std::uint8_t edges =
                static_cast<std::uint8_t>(older.Actions[index].Flags) & edgeMask;
            newer.Actions[index].Flags = static_cast<InputActionFlags>(
                static_cast<std::uint8_t>(newer.Actions[index].Flags) | edges);
        }
    }
}

std::size_t NetEncodePlayerCommand(const NetPlayerCommand& command,
                                   NetBitWriter& writer)
{
    if (command.RecordCount == 0)
        return 0;

    const std::uint8_t actions = static_cast<std::uint8_t>(
        std::min<std::size_t>(command.Records[0].ActionCount, kNetMaxCommandActions));
    const std::uint64_t newestTick = command.Records[0].Tick;

    // The whole set is decided before any of it is written. Each record ends
    // with a bit saying whether another follows, and a bit writer cannot be
    // rewound to correct one: running out halfway would leave a message
    // claiming input it does not carry.
    const std::size_t headerBits = kActionCountBits + 64 + 64 + 1;
    std::size_t budget = writer.BitsRemaining();
    if (budget < headerBits)
        return 0;
    budget -= headerBits;

    std::size_t count = 0;
    const std::size_t available =
        std::min<std::size_t>(command.RecordCount, kNetMaxCommandRecords);
    for (std::size_t index = 0; index < available; ++index)
    {
        const NetCommandRecord& record = command.Records[index];
        // Older than the window can express, so this record and everything
        // behind it is dropped. Redundancy is a courtesy; the newest record is
        // the message.
        if (index > 0
            && (record.Tick > newestTick || newestTick - record.Tick > kMaxTickDelta))
        {
            break;
        }

        const std::size_t cost = RecordBits(record, actions, index == 0);
        if (cost > budget)
            break;
        budget -= cost;
        ++count;
    }

    if (count == 0)
        return 0;

    writer.WriteBits(command.SnapshotAck.Newest(), 32);
    writer.WriteBits(command.SnapshotAck.Window(), 32);
    // Whether any input follows. The acknowledgement above travels either way,
    // which is what lets a client with nothing to say still confirm what it has
    // applied.
    writer.WriteBool(true);
    writer.WriteBits(actions, kActionCountBits);
    writer.WriteU64(newestTick);

    for (std::size_t index = 0; index < count; ++index)
    {
        if (index > 0)
        {
            writer.WriteBits(
                static_cast<std::uint32_t>(newestTick - command.Records[index].Tick),
                kTickDeltaBits);
        }
        WriteRecord(command.Records[index], actions, writer);
        writer.WriteBool(index + 1 < count);
    }

    return writer.Overflowed() ? 0 : count;
}

bool NetEncodeCommandAck(const NetSnapshotAck& ack, NetBitWriter& writer)
{
    if (writer.BitsRemaining() < 64 + 1)
        return false;
    writer.WriteBits(ack.Newest(), 32);
    writer.WriteBits(ack.Window(), 32);
    writer.WriteBool(false);
    return !writer.Overflowed();
}

bool NetDecodePlayerCommand(NetBitReader& reader, NetPlayerCommand& out)
{
    out = NetPlayerCommand{};

    std::uint32_t actions = 0;
    std::uint64_t newestTick = 0;
    std::uint32_t ackNewest = 0;
    std::uint32_t ackWindow = 0;
    bool hasRecords = false;
    if (!reader.ReadBits(32, ackNewest)
        || !reader.ReadBits(32, ackWindow)
        || !reader.ReadBool(hasRecords))
    {
        return false;
    }
    if (!hasRecords)
    {
        // An acknowledgement and nothing else. Valid, and the whole message.
        out.SnapshotAck.Observe(ackNewest);
        for (std::uint32_t back = NetSnapshotAck::kWindow; back > 0; --back)
        {
            if ((ackWindow & (1u << (back - 1))) != 0 && ackNewest > back)
                out.SnapshotAck.Observe(ackNewest - back);
        }
        return true;
    }
    if (!reader.ReadBits(kActionCountBits, actions) || !reader.ReadU64(newestTick))
    {
        return false;
    }
    // Rebuilt through the type's own accumulation so a peer cannot hand over a
    // window that names sequences ahead of the one it claims is newest.
    out.SnapshotAck.Observe(ackNewest);
    for (std::uint32_t back = NetSnapshotAck::kWindow; back > 0; --back)
    {
        if ((ackWindow & (1u << (back - 1))) != 0 && ackNewest > back)
            out.SnapshotAck.Observe(ackNewest - back);
    }

    if (actions > kNetMaxCommandActions)
        return false;

    const std::uint8_t actionCount = static_cast<std::uint8_t>(actions);
    for (std::size_t index = 0; index < kNetMaxCommandRecords; ++index)
    {
        NetCommandRecord& record = out.Records[index];
        if (index == 0)
        {
            record.Tick = newestTick;
        }
        else
        {
            std::uint32_t delta = 0;
            if (!reader.ReadBits(kTickDeltaBits, delta))
                return false;
            // Deltas run backwards from the newest tick, so a record can never
            // claim to be newer than the one that named the tick.
            if (delta > newestTick)
                return false;
            record.Tick = newestTick - delta;
        }

        if (!ReadRecord(reader, actionCount, record))
            return false;
        out.RecordCount = static_cast<std::uint8_t>(index + 1);

        bool more = false;
        if (!reader.ReadBool(more))
            return false;
        if (!more)
            return true;
    }

    // The continuation bit was still set at the cap: a sender claiming more
    // records than the format allows.
    return false;
}

void NetPeerCommandBuffer::Receive(const NetPlayerCommand& command)
{
    // An acknowledgement travels alone while a client simulates nothing.
    AckedSnapshot.Merge(command.SnapshotAck);
    // Oldest first, so that late edges join in the order they were made.
    for (std::size_t index = command.RecordCount; index-- > 0;)
        Keep(command.Records[index]);
}

void NetPeerCommandBuffer::Keep(const NetCommandRecord& record)
{
    // Before anything is refused: a peer far ahead has to be told how far.
    Newest = std::max(Newest, record.Tick);
    if (HasRun && record.Tick <= Ran)
    {
        KeepEdgesOfLate(record);
        return;
    }
    if (HasRun && record.Tick - Ran > kCapacity)
    {
        // This machine stalled. How early the input was before says nothing now.
        LeadCount = 0;
        return;
    }
    std::optional<NetCommandRecord>& place = Records[record.Tick % kCapacity];
    if (!place || place->Tick != record.Tick)
        place = record;
}

// The records sent again behind each new one have mostly been run; what counts
// is one whose tick was filled in, and only the first time it comes.
void NetPeerCommandBuffer::KeepEdgesOfLate(const NetCommandRecord& record)
{
    const std::uint64_t back = Ran - record.Tick;
    if (back >= kNetMaxCommandRecords || (Awaited & (1u << back)) == 0)
        return;
    Awaited &= ~(1u << back);
    ++Late;

    NetCommandRecord edges = record;
    if (LateEdges)
        CarryEdges(*LateEdges, edges);
    LateEdges = edges;
    if (!Held || record.Tick > Held->Tick)
        Held = record;
}

bool NetPeerCommandBuffer::Take(std::uint64_t tick, NetCommandRecord& out)
{
    std::optional<NetCommandRecord>& place = Records[tick % kCapacity];
    const bool arrived = place && place->Tick == tick;
    if (arrived)
        Held = *std::exchange(place, std::nullopt);
    NoteTaken(tick, !arrived);
    if (!Held)
        return false;

    out = *Held;
    if (!arrived)
    {
        out.Tick = tick;
        out.Edges.Clear();
        for (std::uint8_t index = 0; index < out.ActionCount; ++index)
            ClearEdges(out.Actions[index]);
        ++Filled;
    }
    if (LateEdges)
        CarryEdges(*std::exchange(LateEdges, std::nullopt), out);
    return true;
}

void NetPeerCommandBuffer::NoteTaken(std::uint64_t tick, bool filled)
{
    const std::uint64_t since = HasRun ? tick - Ran : kCapacity;
    Awaited = since < kCapacity ? Awaited << since : 0;
    Awaited |= filled ? 1u : 0u;
    Ran = tick;
    HasRun = true;
    if (Newest != 0)
        Leads[LeadCount++ % kLeadWindow] = static_cast<std::int64_t>(Newest) - static_cast<std::int64_t>(tick);
}

std::optional<std::int64_t> NetPeerCommandBuffer::LeastLead() const
{
    if (LeadCount == 0)
        return std::nullopt;
    const std::span<const std::int64_t> noted = std::span(Leads).first(std::min(LeadCount, kLeadWindow));
    return std::ranges::min(noted);
}
