// An actor's cue log as another machine is sent it: the way each cue falls beside the rest of it, for next to nothing
// where nobody's gravity is turned.

#include <gtest/gtest.h>

#include "../support/OwedToAPeer.h"
#include "../support/TurnedUps.h"
#include "ReplicatedPair.h"
#include "StubPrefabSpawner.h"

#include <abilities/AbilityCueLog.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetReplicationComponents.h>
#include <net/ReplicationCodec.h>
#include <net/ReplicationImage.h>
#include <world/GravityFrame.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace
{
constexpr std::size_t kFrameBits = 8 * sizeof(Quatf);
constexpr std::size_t kRunsAnEntry = 5;
// Whether the counters and the list are sent, the length of the list, and for each entry whether that is.
constexpr std::size_t kListWithoutACue = 2 + 8 + kAbilityCueLogCapacity;
static_assert(kAbilityCueLogCapacity < 0x80, "A length under 128 is one group of eight bits.");

struct SeenActor
{
    SeenActor()
    {
        for (World* world : { &Machines.Authority, &Machines.Client })
            (void)world->AddResource<GameplayTagRegistry>().RegisterTag("cue.struck");
        AddUnsentActor();
        Send();
    }

    // The actor from here on, which the peer has yet to hear of.
    void AddUnsentActor()
    {
        Actor = Machines.Authority.CreateEntity();
        Machines.Authority.AddComponent<NetReplicated>(Actor);
        Machines.Authority.AddComponent<AbilityCueLog>(Actor, AbilityCueLog{});
    }

    void MakeCue(const GravityFrame& gravityFrame)
    {
        const GameplayTagId struck = Machines.Authority.GetResource<GameplayTagRegistry>().FindTag("cue.struck");
        // Every part of it differs from that of the cue it writes over.
        const float shift = static_cast<float>(++CuesMade);
        (void)AppendAbilityCue(*Machines.Authority.TryGet<AbilityCueLog>(Actor), gravityFrame,
                               { .Cue = struck, .Activation = CuesMade, .Op = 3, .Tick = 40, .Point = Vec3d(shift, 2.0f, 3.0f),
                                 .Normal = Quatf::FromAxisAngle(Vec3d::Right(), 0.3f * shift).RotateVector(Vec3d::Up()),
                                 .Target = {} });
    }

    void Send() { Machines.Replicate(++Tick, Prefabs, Interpolation); }

    [[nodiscard]] OwedToAPeer Owed()
    {
        Machines.Changes.Update(Machines.Authority, Machines.Layout, Machines.Identity, ++Machines.Generation);
        return OwedOf<AbilityCueLog>(Machines.Layout, Machines.Changes, Machines.Peer, Machines.Identity.TryFind(Actor));
    }

    std::size_t BitsOfOneMore(const GravityFrame& gravityFrame)
    {
        MakeCue(gravityFrame);
        const std::size_t bits = Owed().Bits;
        Send();
        return bits;
    }

    [[nodiscard]] const AbilityCueLog& Made() const
    {
        return *std::as_const(Machines.Authority).TryGet<AbilityCueLog>(Actor);
    }
    [[nodiscard]] const AbilityCueLog& Received() const
    {
        return *Machines.Client.TryGet<AbilityCueLog>(Machines.Mirror(Actor));
    }

    ReplicatedPair Machines;
    StubPrefabSpawner Prefabs;
    ReplicationInterpolation Interpolation;
    EntityId Actor;
    std::uint64_t Tick = 0;
    std::uint64_t CuesMade = 0;
};
} // namespace

// Three times round the ring, so that every slot is written over by one that falls another way, some snapshots carrying
// several cues.
TEST(AbilityCueLogWire, EveryCueArrivesWithTheWayItFallsAsTheRingGoesRound)
{
    SeenActor seen;
    const std::array ways{ GravityFrame{}, GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f)), GravityFrame{},
                           GravityFrameTurnedBy(TurnedByDegrees(37.0f, 71.0f, -112.0f)),
                           GravityFrameTurnedBy(TurnedByDegrees(180.0f, 50.0f, 0.0f)) };
    for (std::size_t made = 0; made < 3 * kAbilityCueLogCapacity;)
    {
        for (const std::size_t upTo = made + 1 + made % 3; made < upTo; ++made)
            seen.MakeCue(ways[made % ways.size()]);
        seen.Send();
        for (std::size_t slot = 0; slot < kAbilityCueLogCapacity; ++slot)
        {
            const AbilityCueEntry& sent = seen.Made().Entries[slot];
            const AbilityCueEntry& arrived = seen.Received().Entries[slot];
            EXPECT_EQ(arrived.Seq, sent.Seq);
            EXPECT_TRUE(SameFrameBytes(arrived.GravityFrame, sent.GravityFrame)) << "slot " << slot << " after " << made;
        }
    }
    // Nobody is turned any more.
    for (std::size_t made = 0; made < kAbilityCueLogCapacity; ++made)
        seen.MakeCue({});
    seen.Send();
    for (const AbilityCueEntry& entry : seen.Received().Entries)
        EXPECT_TRUE(TurnsNothing(entry.GravityFrame));
}

TEST(AbilityCueLogWire, ACueOnTheFloorCostsNoFrameAndASlotIsSentOneOnlyWhenItChanges)
{
    constexpr std::size_t kCueWithoutAFrame = kListWithoutACue + kRunsAnEntry + 8 * sizeof(AbilityCueWireTicks)
                                            + 8 * sizeof(AbilityCueWireWords) + 3 * kAbilityHitPointBits
                                            + 3 * kAbilityHitNormalBits + 8 * sizeof(AbilityCueWireCounters);
    SeenActor onTheFloor;
    EXPECT_EQ(onTheFloor.BitsOfOneMore({}), kCueWithoutAFrame);

    // As someone keeps who went through a doorway that turned them about up.
    SeenActor turnedAboutUp;
    const GravityFrame yawed = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 57.0f, 0.0f));
    EXPECT_EQ(turnedAboutUp.BitsOfOneMore(yawed), kCueWithoutAFrame);
    EXPECT_EQ(UpOf(turnedAboutUp.Received().Entries[1].GravityFrame), UpOf(yawed));

    SeenActor onAWall;
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    // Half round the ring on the floor first: the slots before the one that turns are not sent with it.
    for (std::size_t made = 0; made < kAbilityCueLogCapacity / 2; ++made)
        EXPECT_EQ(onAWall.BitsOfOneMore({}), kCueWithoutAFrame);
    for (std::size_t made = 0; made < 3 * kAbilityCueLogCapacity; ++made)
        EXPECT_EQ(onAWall.BitsOfOneMore(wall),
                  kCueWithoutAFrame + (made < kAbilityCueLogCapacity ? kFrameBits : 0))
            << made << ": once a slot, for every cue after falls as the one before it there did";
}

TEST(AbilityCueLogWire, AnActorThatMadeNoCueIsFirstSentTheListAndNoneOfItsEntries)
{
    SeenActor seen;
    seen.AddUnsentActor();
    const OwedToAPeer first = seen.Owed();
    EXPECT_EQ(first.Bits, kListWithoutACue);
    EXPECT_EQ(first.Elements, std::vector<std::uint64_t>(kAbilityCueLogCapacity, 0));
    seen.Send();
    EXPECT_EQ(seen.Owed().Bits, 0u) << "not mentioned again";
}

#ifndef NDEBUG
TEST(AbilityCueLogWire, ACueWhoseEntrySaysWhichWayItFallsIsRefusedLoudly)
{
    AbilityCueLog log;
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    EXPECT_DEATH((void)AppendAbilityCue(log, {}, { .Cue = {}, .Target = {}, .GravityFrame = wall }), "beside the entry");
}
#endif

// None of these is what an authority of this build writes.
TEST(AbilityCueLogWire, EntriesThatMakeNoSenseArriveAsNoCueOrAsOneThatNamesNothing)
{
    SeenActor seen;
    seen.MakeCue({});
    const ReplicatedComponent& component = *seen.Machines.Layout.Find(ResolveComponentTypeId<AbilityCueLog>());
    const ReplicationWireContext context{ .Entities = &seen.Machines.Client, .Entity = {} };
    ReplicationImage image(component);
    const std::span<AbilityCueWireEntry> sent = image.Resize<AbilityCueWireEntry>(0, 3);
    sent[0].Words.Values[1] = 5; // with a serial of zero
    sent[0].Ticks.Values[2] = 9;
    sent[0].Point = Vec3d(1.0f, 2.0f, 3.0f);
    sent[1].Words.Values[0] = 1;
    sent[1].Words.Values[1] = 0xDEADBEEF; // no tag's
    sent[1].Words.Values[2] = 256;
    sent[1].Ticks.Values[2] = 1u << 30;
    sent[2].Words.Values[0] = 2 | 7u << 16;

    AbilityCueLog received = seen.Made();
    for (AbilityCueEntry& entry : received.Entries)
        entry.Seq = 40; // what the ring held before
    ReplicationCodec<AbilityCueLog>::FromWire(context, image, received);

    EXPECT_EQ(received.Entries[0].Seq, 0u);
    EXPECT_FALSE(received.Entries[0].Cue.IsValid());
    EXPECT_EQ(received.Entries[0].TargetName, 0u);
    EXPECT_EQ(received.Entries[0].Point, Vec3d::Zero());
    EXPECT_EQ(received.Entries[1].Seq, 1u);
    EXPECT_FALSE(received.Entries[1].Cue.IsValid());
    EXPECT_EQ(received.Entries[1].Ordinal, 255u) << "and not the first at its target";
    EXPECT_FALSE(received.Entries[1].Target.IsValid());
    EXPECT_EQ(received.Entries[2].Seq, 2u);
    EXPECT_EQ(received.Entries[2].Op, 7u);
    for (std::size_t slot = sent.size(); slot < kAbilityCueLogCapacity; ++slot)
        EXPECT_EQ(received.Entries[slot].Seq, 0u) << "slot " << slot << ", past the end of the list";
}

TEST(AbilityCueLogWire, AFrameThatIsNotFiniteIsRefusedAndAnyOtherGivesAnUp)
{
    SeenActor seen;
    const ReplicatedComponent& component = *seen.Machines.Layout.Find(ResolveComponentTypeId<AbilityCueLog>());
    const ReplicationImage empty(component);
    // The turned one is in the last slot, so its frame's four floats end the component.
    constexpr std::size_t kLastSlot = kAbilityCueLogCapacity - 1;
    for (std::size_t slot = 1; slot < kLastSlot; ++slot)
        seen.MakeCue({});
    seen.MakeCue(GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f)));
    ASSERT_FALSE(TurnsNothing(seen.Made().Entries[kLastSlot].GravityFrame));
    const OwedToAPeer sound = seen.Owed();

    // As a hostile authority may write them.
    const auto receiveForged = [&](const Quatf& rotation, ReplicationImage& mirrored) {
        std::vector<std::byte> bytes(sound.Bytes.size());
        NetBitReader reader(sound.Bytes);
        NetBitWriter writer(bytes);
        for (std::size_t bit = 0; bit < sound.Bits - kFrameBits; ++bit)
        {
            bool set = false;
            EXPECT_TRUE(reader.ReadBool(set));
            writer.WriteBool(set);
        }
        for (const float value : { rotation.X, rotation.Y, rotation.Z, rotation.W })
            writer.WriteFloat(value);
        NetBitReader forged(bytes);
        return ReplicationDecodeImage(component, forged, mirrored);
    };
    for (const float notFinite : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
    {
        ReplicationImage mirrored = empty;
        EXPECT_NE(receiveForged(Quatf(0.0f, notFinite, 0.0f, 1.0f), mirrored), ReplicationDecodeError::None);
    }
    for (const Quatf& rotation : { Quatf(0.0f, 0.0f, 0.0f, 0.0f), Quatf(3.0f, -9.0f, 4.0f, 0.5f),
                                   Quatf(1.0e30f, 0.0f, 1.0e30f, 0.0f), Quatf(1.0e-30f, 0.0f, 0.0f, 0.0f) })
    {
        ReplicationImage mirrored = empty;
        ASSERT_EQ(receiveForged(rotation, mirrored), ReplicationDecodeError::None) << rotation;
        AbilityCueLog received;
        ReplicationCodec<AbilityCueLog>::FromWire({ .Entities = &seen.Machines.Client, .Entity = {} }, mirrored, received);
        EXPECT_NEAR(UpOf(received.Entries[kLastSlot].GravityFrame).Magnitude(), 1.0f, 1.0e-6f) << rotation;
    }
}
