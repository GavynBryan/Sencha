#include <gtest/gtest.h>

#include <net/NetPlayerCommand.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

//=============================================================================
// The input channel's value layer: what a command is on the wire, and how one
// peer's arriving commands meet the tick rate that consumes them.
//
// Everything here is pure. A command crossing this boundary has come from a
// machine nobody controls, so the decoder is written to be read by a reviewer
// and every field a peer can set is bounded here rather than downstream.
//=============================================================================

namespace
{
    InputActionValue Digital(bool held, bool pressed, bool fired)
    {
        InputActionValue value;
        InputActionFlags flags = InputActionFlags::None;
        if (held)
            flags |= InputActionFlags::Held;
        if (pressed)
            flags |= InputActionFlags::Pressed;
        if (fired)
            flags |= InputActionFlags::Fired;
        value.Flags = flags;
        return value;
    }

    InputActionValue Axis(float x, float y)
    {
        InputActionValue value;
        value.X = x;
        value.Y = y;
        return value;
    }

    NetCommandRecord RecordAt(std::uint64_t tick, std::uint8_t actions)
    {
        NetCommandRecord record;
        record.Tick = tick;
        record.ActionCount = actions;
        return record;
    }

    // A command carrying `count` consecutive ticks ending at `newest`, each with
    // a two-action vocabulary: an axis and a button.
    NetPlayerCommand CommandEndingAt(std::uint64_t newest, std::uint8_t count)
    {
        NetPlayerCommand command;
        command.RecordCount = count;
        for (std::uint8_t index = 0; index < count; ++index)
        {
            NetCommandRecord& record = command.Records[index];
            record = RecordAt(newest - index, 2);
            // A different aim per record, because that is the thing the wire
            // has to keep distinct: one sample applied to the whole window is
            // what made the two machines frame the same input differently.
            record.Yaw = 1.25f + static_cast<float>(index);
            record.Pitch = -0.5f + 0.05f * static_cast<float>(index);
            record.Actions[0] = Axis(0.5f, -0.25f);
            record.Actions[1] = Digital(true, index == count - 1, true);
        }
        return command;
    }

    // Encodes into a datagram-sized buffer and decodes it back.
    struct RoundTrip
    {
        std::array<std::byte, 1024> Buffer{};
        std::size_t Encoded = 0;
        NetPlayerCommand Decoded;
        bool Ok = false;

        explicit RoundTrip(const NetPlayerCommand& command,
                           std::size_t capacityBytes = 1024)
        {
            NetBitWriter writer(std::span<std::byte>(Buffer).subspan(0, capacityBytes));
            Encoded = NetEncodePlayerCommand(command, writer);
            if (Encoded == 0 || writer.Overflowed())
                return;
            NetBitReader reader(
                std::span<const std::byte>(Buffer).subspan(0, writer.BytesWritten()));
            Ok = NetDecodePlayerCommand(reader, Decoded);
        }
    };
}

//-----------------------------------------------------------------------------
// Codec
//-----------------------------------------------------------------------------

TEST(NetPlayerCommandCodec, RoundTripsAimAndEveryRecord)
{
    const NetPlayerCommand sent = CommandEndingAt(1000, 4);
    const RoundTrip trip(sent);

    ASSERT_TRUE(trip.Ok);
    EXPECT_EQ(trip.Encoded, 4u);
    ASSERT_EQ(trip.Decoded.RecordCount, 4);

    for (std::size_t index = 0; index < 4; ++index)
    {
        const NetCommandRecord& in = sent.Records[index];
        const NetCommandRecord& out = trip.Decoded.Records[index];
        EXPECT_EQ(out.Tick, in.Tick) << "record " << index;
        EXPECT_FLOAT_EQ(out.Yaw, in.Yaw)
            << "record " << index << " lost the aim it was taken with";
        // Pitch is quantized over the range a neck covers, so it survives to
        // finer than anything a display can show rather than exactly.
        EXPECT_NEAR(out.Pitch, in.Pitch, 1e-4f) << "record " << index;
        ASSERT_EQ(out.ActionCount, in.ActionCount) << "record " << index;
        EXPECT_FLOAT_EQ(out.Actions[0].X, in.Actions[0].X) << "record " << index;
        EXPECT_FLOAT_EQ(out.Actions[0].Y, in.Actions[0].Y) << "record " << index;
        EXPECT_EQ(static_cast<std::uint8_t>(out.Actions[1].Flags),
                  static_cast<std::uint8_t>(in.Actions[1].Flags))
            << "record " << index;
    }
}

// A button carries no axis, and the encoder does not spend the bits. The saving
// is what makes an eight-tick redundancy window affordable on every command.
TEST(NetPlayerCommandCodec, ButtonsCostNoAxisBits)
{
    NetPlayerCommand buttons;
    buttons.RecordCount = 1;
    buttons.Records[0] = RecordAt(1, 8);
    for (std::uint8_t index = 0; index < 8; ++index)
        buttons.Records[0].Actions[index] = Digital(true, false, true);

    NetPlayerCommand axes = buttons;
    for (std::uint8_t index = 0; index < 8; ++index)
        axes.Records[0].Actions[index] = Axis(1.0f, 1.0f);

    std::array<std::byte, 1024> a{};
    std::array<std::byte, 1024> b{};
    NetBitWriter buttonWriter(a);
    NetBitWriter axisWriter(b);
    ASSERT_EQ(NetEncodePlayerCommand(buttons, buttonWriter), 1u);
    ASSERT_EQ(NetEncodePlayerCommand(axes, axisWriter), 1u);

    EXPECT_EQ(axisWriter.BitsWritten() - buttonWriter.BitsWritten(), 8u * 64u);
}

// Redundancy is a courtesy and the newest record is the message, so a buffer
// that cannot hold the window drops the oldest rather than the whole command.
TEST(NetPlayerCommandCodec, DropsOldRedundancyRatherThanTheCommand)
{
    const NetPlayerCommand sent = CommandEndingAt(500, 8);

    // Sized to fit the header and roughly two records.
    const RoundTrip trip(sent, 48);

    ASSERT_TRUE(trip.Ok);
    EXPECT_GE(trip.Encoded, 1u);
    EXPECT_LT(trip.Encoded, 8u) << "the buffer cannot hold the whole window";
    EXPECT_EQ(trip.Decoded.RecordCount, trip.Encoded);
    EXPECT_EQ(trip.Decoded.Records[0].Tick, 500u)
        << "the newest tick is the one that must survive";
}

TEST(NetPlayerCommandCodec, WritesNothingWhenEvenTheNewestRecordDoesNotFit)
{
    std::array<std::byte, 4> tiny{};
    NetBitWriter writer(tiny);
    EXPECT_EQ(NetEncodePlayerCommand(CommandEndingAt(7, 3), writer), 0u);
    EXPECT_EQ(writer.BitsWritten(), 0u)
        << "a header written for records that do not fit would claim input the "
           "message does not carry";
}

TEST(NetPlayerCommandCodec, RefusesATruncatedMessage)
{
    const NetPlayerCommand sent = CommandEndingAt(90, 3);
    std::array<std::byte, 1024> buffer{};
    NetBitWriter writer(buffer);
    ASSERT_GT(NetEncodePlayerCommand(sent, writer), 0u);

    for (std::size_t bytes = 0; bytes < writer.BytesWritten(); ++bytes)
    {
        NetBitReader reader(
            std::span<const std::byte>(buffer).subspan(0, bytes));
        NetPlayerCommand out;
        EXPECT_FALSE(NetDecodePlayerCommand(reader, out))
            << "accepted a message cut to " << bytes << " bytes";
    }
}

TEST(NetPlayerCommandCodec, RefusesNonFiniteAim)
{
    NetPlayerCommand sent = CommandEndingAt(3, 1);
    sent.Records[0].Yaw = std::numeric_limits<float>::quiet_NaN();

    std::array<std::byte, 1024> buffer{};
    NetBitWriter writer(buffer);
    ASSERT_GT(NetEncodePlayerCommand(sent, writer), 0u);

    NetBitReader reader(
        std::span<const std::byte>(buffer).subspan(0, writer.BytesWritten()));
    NetPlayerCommand out;
    EXPECT_FALSE(NetDecodePlayerCommand(reader, out));
}

TEST(NetPlayerCommandCodec, RefusesNonFiniteAxes)
{
    NetPlayerCommand sent = CommandEndingAt(3, 1);
    sent.Records[0].Actions[0] = Axis(std::numeric_limits<float>::infinity(), 0.0f);

    std::array<std::byte, 1024> buffer{};
    NetBitWriter writer(buffer);
    ASSERT_GT(NetEncodePlayerCommand(sent, writer), 0u);

    NetBitReader reader(
        std::span<const std::byte>(buffer).subspan(0, writer.BytesWritten()));
    NetPlayerCommand out;
    EXPECT_FALSE(NetDecodePlayerCommand(reader, out));
}

// Nothing a peer sends may size an allocation or an index. Every bit pattern is
// fed through the decoder; the only requirement is that it never reports
// success with a count past the cap.
TEST(NetPlayerCommandCodec, NoBitPatternExceedsTheCaps)
{
    std::vector<std::byte> buffer(96);
    std::uint32_t state = 0x1234567u;
    for (int iteration = 0; iteration < 20000; ++iteration)
    {
        for (std::byte& byte : buffer)
        {
            state = state * 1664525u + 1013904223u;
            byte = static_cast<std::byte>((state >> 16) & 0xFFu);
        }

        NetBitReader reader(buffer);
        NetPlayerCommand out;
        if (!NetDecodePlayerCommand(reader, out))
            continue;

        ASSERT_LE(out.RecordCount, kNetMaxCommandRecords);
        // Zero is the acknowledgement-only form and is a whole message, so it
        // is no longer evidence of a decode that should have failed. What still
        // has to hold is that whatever records it does claim are inside the
        // caps and consistent with the tick it named as newest.
        for (const NetCommandRecord& record : out.Ticks())
        {
            ASSERT_LE(record.ActionCount, kNetMaxCommandActions);
            ASSERT_LE(record.Tick, out.Records[0].Tick)
                << "a record claimed to be newer than the command's newest tick";
        }
    }
}

//-----------------------------------------------------------------------------
// Arrival buffer
//-----------------------------------------------------------------------------

namespace
{
    NetPlayerCommand Alone(const NetCommandRecord& record)
    {
        NetPlayerCommand command;
        command.RecordCount = 1;
        command.Records[0] = record;
        return command;
    }

    NetCommandRecord TapAt(std::uint64_t tick)
    {
        NetCommandRecord record = RecordAt(tick, 1);
        record.Actions[0] = Digital(false, true, true);
        record.Edges.Append({ 0, InputEdgeKind::Press });
        record.Edges.Append({ 0, InputEdgeKind::Release });
        return record;
    }

    NetCommandRecord TakenAt(NetPeerCommandBuffer& buffer, std::uint64_t tick)
    {
        NetCommandRecord record;
        EXPECT_TRUE(buffer.Take(tick, record)) << "tick " << tick;
        return record;
    }
}

TEST(NetPeerCommandBuffer, HasNoInputBeforeAPeerHasSpoken)
{
    NetPeerCommandBuffer buffer;
    NetCommandRecord record;
    EXPECT_FALSE(buffer.Take(1, record))
        << "a silent peer has no input, which is not the same as zeroed input";
    EXPECT_FALSE(buffer.LeastLead().has_value());
}

// The whole contract: a record runs on the tick it names, however it came.
TEST(NetPeerCommandBuffer, RunsEachRecordOnTheTickItNames)
{
    NetPeerCommandBuffer buffer;
    buffer.Receive(CommandEndingAt(43, 1));
    buffer.Receive(CommandEndingAt(42, 3)); // overtaken: 40, 41, 42

    NetCommandRecord record;
    EXPECT_FALSE(buffer.Take(39, record)) << "input was run before its tick";
    for (std::uint64_t tick = 40; tick <= 43; ++tick)
        EXPECT_EQ(TakenAt(buffer, tick).Tick, tick);
    EXPECT_EQ(buffer.FilledTicks(), 0u);
    EXPECT_EQ(buffer.RanThrough(), 43u);
}

TEST(NetPeerCommandBuffer, ARecordSentAgainIsNotRunAgain)
{
    NetPeerCommandBuffer buffer;
    buffer.Receive(Alone(TapAt(20)));
    EXPECT_TRUE(TakenAt(buffer, 20).Actions[0].WasFired());

    buffer.Receive(Alone(TapAt(20)));
    EXPECT_FALSE(TakenAt(buffer, 21).Actions[0].WasFired());
    EXPECT_EQ(buffer.LateRecords(), 0u) << "it was not late, only repeated";
}

TEST(NetPeerCommandBuffer, KeepsNothingFurtherAheadThanItsCapacity)
{
    NetPeerCommandBuffer buffer;
    buffer.Receive(CommandEndingAt(1, 1));
    (void)TakenAt(buffer, 1);
    buffer.Receive(CommandEndingAt(2, 1));
    // The place that two is kept in, a turn later.
    buffer.Receive(CommandEndingAt(2 + NetPeerCommandBuffer::kCapacity, 1));

    EXPECT_EQ(TakenAt(buffer, 2).Tick, 2u) << "what is too far ahead took the place of what is next";
    EXPECT_EQ(buffer.FilledTicks(), 0u);
    EXPECT_GE(buffer.LeastLead().value(), 0);
}

//-----------------------------------------------------------------------------
// A tick whose record has not come
//
// Input rides an unreliable channel, so this has to come to something playable
// and not to a stop.
//-----------------------------------------------------------------------------

TEST(NetPeerCommandBufferGap, GoesOnHoldingWhatWasHeld)
{
    NetPeerCommandBuffer buffer;
    NetCommandRecord held = RecordAt(5, 2);
    held.Actions[0] = Axis(0.0f, 1.0f);
    held.Actions[1] = Digital(true, true, true);
    held.Edges.Append({ 1, InputEdgeKind::Press });
    buffer.Receive(Alone(held));
    (void)TakenAt(buffer, 5);

    for (std::uint64_t tick = 6; tick <= 10; ++tick)
    {
        const NetCommandRecord record = TakenAt(buffer, tick);
        EXPECT_EQ(record.Tick, tick);
        EXPECT_FLOAT_EQ(record.Actions[0].Y, 1.0f)
            << "a player holding forward through a lost datagram still is";
        EXPECT_TRUE(record.Actions[1].IsHeld());
        EXPECT_TRUE(record.Actions[1].WasFired()) << "a hold-mode action fires while it is held";
        EXPECT_FALSE(record.Actions[1].WasPressed());
        EXPECT_EQ(record.Edges.Count, 0u) << "repeating the list would press again";
    }
    EXPECT_EQ(buffer.FilledTicks(), 5u);
    EXPECT_EQ(buffer.RanThrough(), 10u) << "a filled tick is answered too";
}

TEST(NetPeerCommandBufferGap, ATapIsNotRepeated)
{
    NetPeerCommandBuffer buffer;
    buffer.Receive(Alone(TapAt(9)));
    EXPECT_TRUE(TakenAt(buffer, 9).Actions[0].WasPressed());

    const NetCommandRecord filled = TakenAt(buffer, 10);
    EXPECT_FALSE(filled.Actions[0].WasPressed());
    EXPECT_FALSE(filled.Actions[0].WasFired());
    EXPECT_FALSE(filled.Actions[0].IsHeld());
}

// What was pressed only in a record that came too late was still asked for.
TEST(NetPeerCommandBufferGap, ALateTapJoinsTheNextTickOnce)
{
    NetPeerCommandBuffer buffer;
    buffer.Receive(CommandEndingAt(5, 1));
    (void)TakenAt(buffer, 5);
    (void)TakenAt(buffer, 6);
    (void)TakenAt(buffer, 7);

    // Newest first off the wire, and every one of them eight times over.
    for (int again = 0; again < 8; ++again)
    {
        buffer.Receive(Alone(TapAt(7)));
        buffer.Receive(Alone(TapAt(6)));
    }
    buffer.Receive(Alone(RecordAt(8, 1)));

    const NetCommandRecord record = TakenAt(buffer, 8);
    EXPECT_EQ(record.Tick, 8u);
    EXPECT_TRUE(record.Actions[0].WasFired());
    EXPECT_FALSE(record.Actions[0].IsHeld()) << "held is a state, and the record that is run has it";
    EXPECT_EQ(record.Edges.Count, 4u) << "two taps, once each";
    EXPECT_EQ(buffer.LateRecords(), 2u);
    EXPECT_EQ(TakenAt(buffer, 9).Edges.Count, 0u);
}

TEST(NetPeerCommandBufferGap, ALateRecordSaysWhatIsHeldNow)
{
    NetPeerCommandBuffer buffer;
    NetCommandRecord held = RecordAt(1, 1);
    held.Actions[0] = Digital(true, true, true);
    buffer.Receive(Alone(held));
    (void)TakenAt(buffer, 1);
    EXPECT_TRUE(TakenAt(buffer, 2).Actions[0].IsHeld());

    buffer.Receive(Alone(RecordAt(2, 1)));
    EXPECT_FALSE(TakenAt(buffer, 3).Actions[0].IsHeld()) << "it was let go of on the tick that was filled in";
}

// A tick that has been run is over, and one nobody is waiting for is not input.
TEST(NetPeerCommandBufferGap, NothingIsAddedToATickThatWasRun)
{
    NetPeerCommandBuffer buffer;
    buffer.Receive(CommandEndingAt(100, 1));
    (void)TakenAt(buffer, 100);
    buffer.Receive(Alone(TapAt(100)));
    buffer.Receive(Alone(TapAt(40)));
    EXPECT_EQ(TakenAt(buffer, 101).Edges.Count, 0u);
}

TEST(NetPeerCommandBufferGap, AnOvertakenRecordDoesNotDragTheAimBack)
{
    NetPeerCommandBuffer buffer;
    NetCommandRecord newer = RecordAt(60, 1);
    newer.Yaw = 2.0f;
    NetCommandRecord older = RecordAt(59, 1);
    older.Yaw = 1.0f;
    buffer.Receive(Alone(newer));
    buffer.Receive(Alone(older));

    EXPECT_FLOAT_EQ(TakenAt(buffer, 60).Yaw, 2.0f);
    EXPECT_FLOAT_EQ(TakenAt(buffer, 61).Yaw, 2.0f);
}

//-----------------------------------------------------------------------------
// How early the input is, which is what a client steers its clock by
//-----------------------------------------------------------------------------

TEST(NetPeerCommandBufferLead, IsWhatTheWorstTickOfTheLastSecondHad)
{
    NetPeerCommandBuffer buffer;
    constexpr std::uint64_t kLead = 3;
    const auto run = [&](std::uint64_t from, std::uint64_t to, std::uint64_t lead) {
        for (std::uint64_t tick = from; tick < to; ++tick)
        {
            buffer.Receive(CommandEndingAt(tick + lead, 8));
            (void)TakenAt(buffer, tick);
        }
    };
    run(100, 200, kLead);
    EXPECT_EQ(buffer.LeastLead(), 3) << "the ticks sent again are not input that is late";

    (void)TakenAt(buffer, 200); // one datagram lost
    EXPECT_EQ(buffer.LeastLead(), 2);
    run(201, 201 + NetPeerCommandBuffer::kLeadWindow, kLead);
    EXPECT_EQ(buffer.LeastLead(), 3) << "and it is forgotten after the window";
}

// Three ticks in one datagram: the first of them has the least to spare.
TEST(NetPeerCommandBufferLead, OfAClientThatRunsSeveralTicksAFrameIsItsWorstTicks)
{
    NetPeerCommandBuffer buffer;
    for (std::uint64_t tick = 10; tick < 100; ++tick)
    {
        if (tick % 3 == 0)
            buffer.Receive(CommandEndingAt(tick + 2, 8));
        NetCommandRecord record;
        (void)buffer.Take(tick, record);
    }
    EXPECT_EQ(buffer.LeastLead(), 0);
}

// Refused as too far ahead, and still known to be, or its client would never
// hear that it has to wait.
TEST(NetPeerCommandBufferLead, IsKnownOfAPeerTooFarAheadToKeep)
{
    NetPeerCommandBuffer buffer;
    for (std::uint64_t tick = 10; tick < 100; ++tick)
    {
        buffer.Receive(CommandEndingAt(tick + 2, 8));
        NetCommandRecord record;
        (void)buffer.Take(tick, record);
    }
    ASSERT_EQ(buffer.LeastLead(), 2);
    buffer.Receive(CommandEndingAt(160, 8));
    (void)TakenAt(buffer, 100);
    EXPECT_EQ(buffer.LeastLead(), 60) << "at once, whatever the last second was like";
}

//-----------------------------------------------------------------------------
// Acknowledgement without input
//
// The command message is the only thing carrying a snapshot acknowledgement, so
// until it could travel empty, a client with nothing simulated could not
// confirm what it had applied -- and a client with nothing simulated is exactly
// a client that has not been given a pawn yet.
//-----------------------------------------------------------------------------

TEST(NetPlayerCommandCodec, AnAcknowledgementTravelsWithNoInputBehindIt)
{
    NetSnapshotAck ack;
    ack.Observe(7);
    ack.Observe(9);

    std::array<std::byte, 64> buffer{};
    NetBitWriter writer(buffer);
    ASSERT_TRUE(NetEncodeCommandAck(ack, writer));
    ASSERT_FALSE(writer.Overflowed());

    NetBitReader reader(writer.Written());
    NetPlayerCommand out;
    ASSERT_TRUE(NetDecodePlayerCommand(reader, out));

    EXPECT_EQ(out.RecordCount, 0);
    EXPECT_TRUE(out.SnapshotAck.Confirms(9));
    EXPECT_TRUE(out.SnapshotAck.Confirms(7));
    EXPECT_FALSE(out.SnapshotAck.Confirms(8));
}

// The buffer the authority reads snapshot acknowledgements from takes one that
// came alone, or a client that simulates nothing is never credited with what
// it applied and is sent everything again on every snapshot.
TEST(NetPeerCommandBuffer, TakesAnAcknowledgementThatCameWithNoInput)
{
    NetPlayerCommand command;
    command.SnapshotAck.Observe(5);

    NetPeerCommandBuffer buffer;
    buffer.Receive(command);

    EXPECT_TRUE(buffer.SnapshotAck().Confirms(5));
    NetCommandRecord record;
    EXPECT_FALSE(buffer.Take(1, record)) << "an acknowledgement alone is not input";
}

// It has to be smaller than the thing it exists to avoid, or a client sending
// one every flush would cost more than the resends it prevents.
TEST(NetPlayerCommandCodec, AnAcknowledgementCostsLessThanACommand)
{
    NetSnapshotAck ack;
    ack.Observe(3);

    std::array<std::byte, 128> ackBuffer{};
    NetBitWriter ackWriter(ackBuffer);
    ASSERT_TRUE(NetEncodeCommandAck(ack, ackWriter));

    std::array<std::byte, 128> commandBuffer{};
    NetBitWriter commandWriter(commandBuffer);
    NetPlayerCommand command = CommandEndingAt(4, 2);
    command.SnapshotAck = ack;
    ASSERT_GT(NetEncodePlayerCommand(command, commandWriter), 0u);

    EXPECT_LT(ackWriter.BitsWritten(), commandWriter.BitsWritten());
}

TEST(NetPlayerCommandCodec, ATruncatedAcknowledgementIsRefused)
{
    NetSnapshotAck ack;
    ack.Observe(5);

    std::array<std::byte, 64> buffer{};
    NetBitWriter writer(buffer);
    ASSERT_TRUE(NetEncodeCommandAck(ack, writer));

    for (std::size_t cut = 0; cut < writer.BytesWritten(); ++cut)
    {
        NetBitReader reader(writer.Written().subspan(0, cut));
        NetPlayerCommand out;
        EXPECT_FALSE(NetDecodePlayerCommand(reader, out))
            << "accepted an acknowledgement cut to " << cut << " bytes";
    }
}

//-----------------------------------------------------------------------------
// Ordered edges on the wire
//-----------------------------------------------------------------------------

namespace
{
    std::vector<InputActionEdge> EdgesOf(const NetCommandRecord& record)
    {
        return { record.Edges.View().begin(), record.Edges.View().end() };
    }
}

TEST(NetPlayerCommandEdges, TheEdgeListCrossesTheWireInOrder)
{
    NetPlayerCommand command;
    command.RecordCount = 1;
    command.Records[0] = RecordAt(40, 2);
    command.Records[0].Actions[0] = Digital(true, true, true);
    command.Records[0].Actions[1].Flags = InputActionFlags::Released | InputActionFlags::Interrupted;
    const std::vector<InputActionEdge> sent{ { 1, InputEdgeKind::InterruptedRelease },
                                             { 0, InputEdgeKind::Press },
                                             { 0, InputEdgeKind::Release },
                                             { 0, InputEdgeKind::Press } };
    for (const InputActionEdge& edge : sent)
        command.Records[0].Edges.Append(edge);

    std::array<std::byte, 512> bytes{};
    NetBitWriter writer(bytes);
    ASSERT_EQ(NetEncodePlayerCommand(command, writer), 1u);
    NetBitReader reader(std::span<const std::byte>(bytes).subspan(0, writer.BytesWritten()));
    NetPlayerCommand decoded;
    ASSERT_TRUE(NetDecodePlayerCommand(reader, decoded));
    EXPECT_EQ(EdgesOf(decoded.Records[0]), sent);
    EXPECT_TRUE(decoded.Records[0].Actions[1].WasInterrupted());
}

TEST(NetPlayerCommandEdges, AnEdgeForAnActionTheRecordDoesNotCarryIsNotSent)
{
    NetPlayerCommand command;
    command.RecordCount = 1;
    command.Records[0] = RecordAt(3, 1);
    command.Records[0].Edges.Append({ 0, InputEdgeKind::Press });
    command.Records[0].Edges.Append({ 5, InputEdgeKind::Press });

    std::array<std::byte, 256> bytes{};
    NetBitWriter writer(bytes);
    ASSERT_EQ(NetEncodePlayerCommand(command, writer), 1u);
    NetBitReader reader(std::span<const std::byte>(bytes).subspan(0, writer.BytesWritten()));
    NetPlayerCommand decoded;
    ASSERT_TRUE(NetDecodePlayerCommand(reader, decoded));
    EXPECT_EQ(EdgesOf(decoded.Records[0]), (std::vector<InputActionEdge>{ { 0, InputEdgeKind::Press } }));
}
