// An actor's cue log as another machine is sent it: the way each cue falls beside the rest of it, for next to nothing
// where nobody's gravity is turned.

#include <gtest/gtest.h>

#include "../support/TurnedUps.h"

#include <abilities/AbilityCueLog.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/ReplicationCodec.h>
#include <net/ReplicationImage.h>
#include <net/ReplicationLayout.h>
#include <net/ReplicationWireContext.h>
#include <world/GravityFrame.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace
{
GravityFrame On(const Quatf& ground) { return { *CanonicalGravityFrame(ground) }; }

struct CueWire
{
    CueWire()
    {
        EXPECT_TRUE(Layout.AddCodec<AbilityCueLog>()) << Layout.ErrorDetail();
        Component = Layout.Find(ResolveComponentTypeId<AbilityCueLog>());
        Struck = *Entities.AddResource<GameplayTagRegistry>().RegisterTag("cue.struck");
    }

    [[nodiscard]] ReplicationWireContext Context() const { return { .Entities = &Entities, .Entity = {} }; }

    [[nodiscard]] AbilityCueEntry Cue(const GravityFrame& gravityFrame) const
    {
        return { .Cue = Struck, .Activation = 77, .Op = 3, .Tick = 40, .Point = Vec3d(1.0f, 2.0f, 3.0f),
                 .Normal = Vec3d::Up(), .Target = {}, .GravityFrame = gravityFrame };
    }

    [[nodiscard]] ReplicationImage ImageOf(const AbilityCueLog& log) const
    {
        ReplicationImage image(*Component);
        ReplicationCodec<AbilityCueLog>::ToWire(Context(), log, image);
        return image;
    }

    // What changed from `before` to `after`, as a snapshot writes it.
    struct Sent
    {
        std::vector<std::byte> Bytes;
        std::size_t Bits = 0;
    };

    [[nodiscard]] Sent Delta(const ReplicationImage& before, const ReplicationImage& after) const
    {
        const std::uint64_t changed = ReplicationChangedFields(*Component, after.Bytes(), before.Bytes());
        const ReplicatedList& list = Component->Lists[0];
        std::vector<std::uint64_t> elements;
        if ((changed & ListBit()) != 0)
            for (std::size_t i = 0; i < after.Count(0); ++i)
            {
                const std::span<const std::byte> now = after.Elements(0).subspan(i * list.Stride, list.Stride);
                const std::span<const std::byte> was = i < before.Count(0)
                    ? before.Elements(0).subspan(i * list.Stride, list.Stride)
                    : std::span<const std::byte>(list.ElementDefault);
                elements.push_back(ReplicationChangedElementRuns(list, now, was));
            }
        Sent sent{ .Bytes = std::vector<std::byte>(1024) };
        NetBitWriter writer(sent.Bytes);
        EXPECT_TRUE(ReplicationEncodeComponent(*Component, after.Bytes(), changed, writer, elements));
        sent.Bits = writer.BitsWritten();
        EXPECT_EQ(sent.Bits, ReplicationEncodedComponentBits(*Component, after.Bytes(), changed, elements));
        return sent;
    }

    [[nodiscard]] std::uint64_t ListBit() const { return std::uint64_t{ 1 } << Component->Fields.size(); }

    [[nodiscard]] ReplicationDecodeError Receive(std::span<const std::byte> bytes, ReplicationImage& mirrored) const
    {
        NetBitReader reader(bytes);
        return ReplicationDecodeImage(*Component, reader, mirrored);
    }

    ReplicationLayout Layout;
    const ReplicatedComponent* Component = nullptr;
    World Entities;
    GameplayTagId Struck;
};
} // namespace

// Three times round the ring, so that every slot is written over by one that falls another way, some snapshots carrying
// several cues.
TEST(AbilityCueLogWire, EveryCueArrivesWithTheWayItFallsAsTheRingGoesRound)
{
    CueWire wire;
    const std::array ways{ GravityFrame{}, On(TurnedByDegrees(0.0f, 0.0f, 90.0f)), GravityFrame{},
                           On(TurnedByDegrees(37.0f, 71.0f, -112.0f)), On(TurnedByDegrees(0.0f, 50.0f, 0.0f)) };
    AbilityCueLog log;
    AbilityCueLog received;
    ReplicationImage known = wire.ImageOf(log);
    ReplicationImage mirrored = known;
    for (std::size_t made = 0; made < 3 * kAbilityCueLogCapacity;)
    {
        for (const std::size_t upTo = made + 1 + made % 3; made < upTo; ++made)
            (void)AppendAbilityCue(log, wire.Cue(ways[made % ways.size()]));
        const ReplicationImage now = wire.ImageOf(log);
        ASSERT_EQ(wire.Receive(wire.Delta(known, now).Bytes, mirrored), ReplicationDecodeError::None);
        known = now;
        ReplicationCodec<AbilityCueLog>::FromWire(wire.Context(), mirrored, received);
        for (std::size_t slot = 0; slot < kAbilityCueLogCapacity; ++slot)
        {
            EXPECT_EQ(received.Entries[slot].Seq, log.Entries[slot].Seq);
            EXPECT_TRUE(SameFrameBytes(received.Entries[slot].GravityFrame, log.Entries[slot].GravityFrame))
                << "slot " << slot << " after " << made << " cues";
        }
    }
    // Nobody is turned any more, and nothing of it is left to send.
    for (std::size_t made = 0; made < kAbilityCueLogCapacity; ++made)
        (void)AppendAbilityCue(log, wire.Cue({}));
    const ReplicationImage unturned = wire.ImageOf(log);
    EXPECT_EQ(unturned.Count(0), 0u);
    ASSERT_EQ(wire.Receive(wire.Delta(known, unturned).Bytes, mirrored), ReplicationDecodeError::None);
    ReplicationCodec<AbilityCueLog>::FromWire(wire.Context(), mirrored, received);
    for (const AbilityCueEntry& entry : received.Entries)
        EXPECT_TRUE(TurnsNothing(entry.GravityFrame));
}

TEST(AbilityCueLogWire, ACueCostsOneBitMoreWhereNobodyIsTurnedAndATurnOnlyOnceASlot)
{
    CueWire wire;
    // A presence bit for each run, then the ticks, the words, the point, the normal and the counters.
    constexpr std::size_t kBeforeCuesHadAWayToFall = 33 + 192 + 96 + 48 + 24 + 64;
    constexpr std::size_t kFrame = 128;
    const auto costOfOne = [&](AbilityCueLog& log, const GravityFrame& gravityFrame) {
        const ReplicationImage before = wire.ImageOf(log);
        (void)AppendAbilityCue(log, wire.Cue(gravityFrame));
        return wire.Delta(before, wire.ImageOf(log)).Bits;
    };
    AbilityCueLog unturned;
    EXPECT_EQ(costOfOne(unturned, {}), kBeforeCuesHadAWayToFall + 1);

    const GravityFrame wall = On(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    AbilityCueLog turned;
    std::size_t frames = 0;
    for (std::size_t made = 0; made < 3 * kAbilityCueLogCapacity; ++made)
        frames += costOfOne(turned, wall) > kBeforeCuesHadAWayToFall + kFrame ? 1u : 0u;
    EXPECT_EQ(frames, kAbilityCueLogCapacity) << "a slot that falls as it did is not sent its frame again";
}

TEST(AbilityCueLogWire, AWayToFallThatIsNotFiniteIsRefusedAndAnyOtherAnswersAnUp)
{
    CueWire wire;
    const ReplicationImage empty = wire.ImageOf({});
    AbilityCueLog log;
    (void)AppendAbilityCue(log, wire.Cue(On(TurnedByDegrees(0.0f, 0.0f, 90.0f))));
    const CueWire::Sent sound = wire.Delta(empty, wire.ImageOf(log));

    // The frame's four floats come last. As a hostile authority may write them.
    const auto forged = [&](const Quatf& rotation) {
        std::vector<std::byte> bytes(sound.Bytes.size());
        NetBitReader reader(sound.Bytes);
        NetBitWriter writer(bytes);
        for (std::size_t bit = 0; bit < sound.Bits - 128; ++bit)
        {
            bool set = false;
            EXPECT_TRUE(reader.ReadBool(set));
            writer.WriteBool(set);
        }
        for (const float component : { rotation.X, rotation.Y, rotation.Z, rotation.W })
            writer.WriteFloat(component);
        return bytes;
    };
    for (const float notFinite : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
    {
        ReplicationImage mirrored = empty;
        EXPECT_NE(wire.Receive(forged(Quatf(0.0f, notFinite, 0.0f, 1.0f)), mirrored), ReplicationDecodeError::None);
    }
    for (const Quatf& rotation : { Quatf(0.0f, 0.0f, 0.0f, 0.0f), Quatf(3.0f, -9.0f, 4.0f, 0.5f),
                                   Quatf(1.0e30f, 0.0f, 1.0e30f, 0.0f), Quatf(1.0e-30f, 0.0f, 0.0f, 0.0f) })
    {
        ReplicationImage mirrored = empty;
        ASSERT_EQ(wire.Receive(forged(rotation), mirrored), ReplicationDecodeError::None) << rotation;
        AbilityCueLog received;
        ReplicationCodec<AbilityCueLog>::FromWire(wire.Context(), mirrored, received);
        EXPECT_NEAR(UpOf(received.Entries[1].GravityFrame).Magnitude(), 1.0f, 1.0e-6f) << rotation;
    }
}
