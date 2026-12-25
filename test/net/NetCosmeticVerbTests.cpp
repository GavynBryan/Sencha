#include "PresentingMachines.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetChannel.h>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

// A cosmetic verb the authority's own content ran, on its way to every other machine: how it is written, what is
// refused, that each machine runs it once, and what gives way when there is too much of it.

namespace
{
// As a verb that leaves out none of its arguments.
std::vector<std::byte> Encoded(const NetCosmeticVerb& verb, const NetWireNames& names, NetEncodeResult& status)
{
    VerbDefinition definition;
    definition.Name = verb.Verb;
    definition.Arguments.Children.resize(verb.Arguments.Size());
    std::vector<std::byte> bytes(8192);
    NetWriter writer(bytes);
    status = NetEncodeCosmeticVerb(definition, verb.Arguments, names, writer);
    bytes.resize(writer.Size());
    return bytes;
}
} // namespace

TEST(NetCosmeticVerbWire, EveryKindOfValueThatTravelsArrivesAsItLeft)
{
    GameplayTagRegistry tags;
    const GameplayTagId red = *tags.RegisterTag("Test.Red");
    const EntityId here{ 7, 3 };
    const EntityId there{ 90, 1 };
    const NetWireNames names{ .Tags = &tags,
                              .IdOf = [&](EntityId entity) { return entity == here ? NetEntityId{ 55 } : NetEntityId{}; },
                              .EntityOf = [&](NetEntityId id) { return id.Value == 55 ? there : EntityId{}; } };
    const AssetRef clip{ .Type = AssetType::Audio, .Path = "asset://a.wav" };
    const AssetRef data{ .Type = AssetType::Data, .Path = "asset://a.sdata" };
    const std::vector<AuthoredValue> sent{ AuthoredValue{},
                                           AuthoredValue::Bool(true),
                                           AuthoredValue::Int(-5),
                                           AuthoredValue::Float(0.1),
                                           AuthoredValue::String("hello"),
                                           AuthoredValue::Enum("expire"),
                                           AuthoredValue::Vector({ { 1.5, -2.0, 3.25 }, 3 }),
                                           AuthoredValue::Asset(clip),
                                           AuthoredValue::DataAsset(data),
                                           AuthoredValue::Tag(red),
                                           AuthoredValue::Entity(here),
                                           AuthoredValue::PersistentEntity(PersistentEntityId{ 42 }),
                                           AuthoredValue::Array({ AuthoredValue::Int(1), AuthoredValue::Entity(here) }),
                                           AuthoredValue::Record({ AuthoredValue{}, AuthoredValue::Bool(true) }),
                                           AuthoredValue::Entity({}) };
    NetCosmeticVerb verb{ .Verb = "audio.play", .Arguments = AuthoredArguments(sent.size()) };
    for (std::size_t i = 0; i < sent.size(); ++i)
        verb.Arguments.Set(i, sent[i]);

    NetEncodeResult status = NetEncodeResult::Unsendable;
    const std::vector<std::byte> bytes = Encoded(verb, names, status);
    ASSERT_EQ(status, NetEncodeResult::Ok);
    NetCosmeticVerb back;
    ASSERT_EQ(NetDecodeCosmeticVerb(bytes, names, back), NetDecodeResult::Ok);

    EXPECT_EQ(back.Verb, "audio.play");
    ASSERT_EQ(back.Arguments.Size(), sent.size());
    for (std::size_t i = 0; i < sent.size(); ++i)
        EXPECT_EQ(back.Arguments.At(i).Kind(), sent[i].Kind()) << i;
    double number = 0.0;
    std::int64_t whole = 0;
    AuthoredVectorValue vector;
    const AssetRef* reference = nullptr;
    GameplayTagId tag;
    EntityId entity;
    PersistentEntityId placed;
    EXPECT_TRUE(back.Arguments.TryGetInt(2, whole) && whole == -5);
    EXPECT_TRUE(back.Arguments.TryGetFloat(3, number) && number == 0.1);
    EXPECT_TRUE(back.Arguments.TryGetVector(6, vector) && vector.Components[2] == 3.25);
    EXPECT_TRUE(back.Arguments.TryGetDataAsset(8, reference) && reference->Path == data.Path);
    EXPECT_TRUE(back.Arguments.TryGetTag(9, tag) && tag == red);
    EXPECT_TRUE(back.Arguments.TryGetEntity(10, entity) && entity == there);
    EXPECT_TRUE(back.Arguments.TryGetPersistentEntity(11, placed) && placed.Value == 42);
    ASSERT_EQ(back.Arguments.At(12).Children().size(), 2u);
    EXPECT_TRUE(back.Arguments.At(12).Children()[1].TryGetEntity(entity) && entity == there);
    ASSERT_EQ(back.Arguments.At(13).Children().size(), 2u);
    EXPECT_TRUE(back.Arguments.At(13).Children()[0].IsNone());
    EXPECT_TRUE(back.Arguments.TryGetEntity(14, entity) && !entity.IsValid());

    for (std::size_t length = 0; length < bytes.size(); ++length)
        EXPECT_EQ(NetDecodeCosmeticVerb(std::span(bytes).first(length), names, back), NetDecodeResult::Malformed) << length;
    std::vector<std::byte> trailing = bytes;
    trailing.push_back(std::byte{ 0 });
    EXPECT_EQ(NetDecodeCosmeticVerb(trailing, names, back), NetDecodeResult::Malformed);
}

TEST(NetCosmeticVerbWire, AnIdentityTheAuthorityMintedTravelsAsTheEntityThatHasIt)
{
    const PersistentEntityId minted{ PersistentEntityIdRuntimeBit | 5 };
    const EntityId pawn{ 3, 1 };
    FoundEntity found{ .Presence = EntityPresence::Here, .Entity = pawn };
    const NetWireNames names{ .IdOf = [&](EntityId entity) { return entity == pawn ? NetEntityId{ 8 } : NetEntityId{}; },
                              .EntityOf = [&](NetEntityId) { return pawn; },
                              .Find = [&](PersistentEntityId) { return found; } };
    std::array<std::byte, 64> bytes;
    const auto back = [&] {
        NetWriter writer(bytes);
        EXPECT_EQ(NetWriteAuthoredValue(writer, names, AuthoredValue::PersistentEntity(minted), false),
                  NetEncodeResult::Ok);
        NetReader reader(writer.Written());
        AuthoredValue value;
        EXPECT_EQ(NetReadAuthoredValue(reader, names, value), NetDecodeResult::Ok);
        EntityId entity;
        EXPECT_TRUE(value.TryGetEntity(entity));
        return entity;
    };
    EXPECT_EQ(back(), pawn);
    found = { .Presence = EntityPresence::Ended };
    EXPECT_FALSE(back().IsValid());
    found = { .Presence = EntityPresence::Away };
    NetWriter writer(bytes);
    EXPECT_EQ(NetWriteAuthoredValue(writer, names, AuthoredValue::PersistentEntity(minted), false),
              NetEncodeResult::Unsendable);
}

TEST(NetCosmeticVerbWire, WhatCannotTravelIsNotWritten)
{
    const NetWireNames names;
    const auto statusOf = [&](AuthoredValue value) {
        NetCosmeticVerb verb{ .Verb = "audio.play", .Arguments = AuthoredArguments(1) };
        verb.Arguments.Set(0, std::move(value));
        NetEncodeResult status = NetEncodeResult::Ok;
        (void)Encoded(verb, names, status);
        return status;
    };
    const auto nested = [](int depth) {
        AuthoredValue value = AuthoredValue::Bool(true);
        for (int i = 0; i < depth; ++i)
            value = AuthoredValue::Array({ value });
        return value;
    };
    EXPECT_EQ(statusOf(nested(kNetMaxValueDepth)), NetEncodeResult::Ok);
    EXPECT_EQ(statusOf(nested(kNetMaxValueDepth + 1)), NetEncodeResult::OverLimit);
    EXPECT_EQ(statusOf(AuthoredValue::Array(std::vector<AuthoredValue>(kNetMaxValueElements))), NetEncodeResult::Ok);
    EXPECT_EQ(statusOf(AuthoredValue::Record(std::vector<AuthoredValue>(kNetMaxValueElements + 1))),
              NetEncodeResult::OverLimit);
    EXPECT_EQ(statusOf(AuthoredValue::Tag(GameplayTagId{ 1 })), NetEncodeResult::Unsendable);
    EXPECT_EQ(statusOf(AuthoredValue::Entity(EntityId{ 1, 1 })), NetEncodeResult::Unsendable);
    EXPECT_EQ(statusOf(AuthoredValue::String(std::string(kNetMaxValueTextBytes, 'a'))), NetEncodeResult::Ok);
    EXPECT_EQ(statusOf(AuthoredValue::String(std::string(kNetMaxValueTextBytes + 1, 'a'))), NetEncodeResult::OverLimit);

    NetEncodeResult status = NetEncodeResult::Ok;
    (void)Encoded({ .Verb = "a", .Arguments = AuthoredArguments(kNetMaxVerbArguments) }, names, status);
    EXPECT_EQ(status, NetEncodeResult::Ok);
    (void)Encoded({ .Verb = "a", .Arguments = AuthoredArguments(kNetMaxVerbArguments + 1) }, names, status);
    EXPECT_EQ(status, NetEncodeResult::Unsendable);
    (void)Encoded({ .Verb = std::string(kNetMaxVerbNameBytes, 'a'), .Arguments = {} }, names, status);
    EXPECT_EQ(status, NetEncodeResult::Ok);
    (void)Encoded({ .Verb = std::string(kNetMaxVerbNameBytes + 1, 'a'), .Arguments = {} }, names, status);
    EXPECT_EQ(status, NetEncodeResult::OverLimit);
}

TEST(NetCosmeticVerbWire, AnEntityThatIsNotHereMayComeAndATagThisBuildLacksNeverWill)
{
    GameplayTagRegistry theirs;
    GameplayTagRegistry ours;
    const AuthoredValue tag = AuthoredValue::Tag(*theirs.RegisterTag("Test.Red"));
    const AuthoredValue entity = AuthoredValue::Entity(EntityId{ 7, 1 });
    const NetWireNames there{ .Tags = &theirs, .IdOf = [](EntityId) { return NetEntityId{ 5 }; } };
    const NetWireNames here{ .Tags = &ours, .EntityOf = [](NetEntityId) { return EntityId{}; } };
    const auto readsAs = [&](const AuthoredValue& value) {
        std::array<std::byte, 64> bytes;
        NetWriter writer(bytes);
        EXPECT_EQ(NetWriteAuthoredValue(writer, there, value, false), NetEncodeResult::Ok);
        NetReader reader(writer.Written());
        AuthoredValue read;
        return NetReadAuthoredValue(reader, here, read);
    };
    EXPECT_EQ(readsAs(entity), NetDecodeResult::Absent);
    EXPECT_EQ(readsAs(tag), NetDecodeResult::Unknown);
    EXPECT_EQ(readsAs(AuthoredValue::Array({ entity, tag })), NetDecodeResult::Unknown);
    EXPECT_EQ(readsAs(AuthoredValue::Array({ tag, entity })), NetDecodeResult::Unknown);
}

TEST(NetCosmeticRelay, ASoundTheAuthorityStartsIsHeardOnceOnEveryMachine)
{
    JoinedMachines joined;
    EXPECT_TRUE(joined.Host.Run("bell").Accepted());
    EXPECT_EQ(joined.Publish(1).Messages, 1u);
    EXPECT_EQ(joined.Publish(2).Messages, 0u);
    joined.Exchange(60);
    joined.RunReceived();

    ASSERT_EQ(joined.Host.Heard.size(), 1u);
    ASSERT_EQ(joined.Client.Heard.size(), 1u);
    EXPECT_EQ(joined.Client.Heard[0].Sound, "bell");
    EXPECT_FALSE(joined.Client.Heard[0].Target.IsValid());
}

TEST(NetCosmeticRelay, AMachineThatPresentsNothingStillPassesTheSoundOn)
{
    JoinedMachines joined;
    joined.Host.Tokens.clear();
    EXPECT_TRUE(joined.Host.Run("bell").Accepted());
    (void)joined.Publish(1);
    joined.Exchange(2);
    joined.RunReceived();
    EXPECT_TRUE(joined.Host.Heard.empty());
    EXPECT_EQ(joined.Client.Heard.size(), 1u);

    joined.Host.Dispatcher.SetCosmeticLog(nullptr);
    EXPECT_EQ(joined.Host.Run("bell").Status, VerbAdmission::Unavailable);
}

TEST(NetCosmeticRelay, OnlyCosmeticVerbsOfProducersTheAuthorityRunsAloneAreSent)
{
    JoinedMachines joined;
    EXPECT_TRUE(joined.Host.Run("hurt", {}, 1, "test.damage").Accepted());
    EXPECT_TRUE(joined.Host.Run("click", {}, 1, "test.sound", false).Accepted());
    EXPECT_TRUE(joined.HostRelay.Log().Records().empty());
}

TEST(NetCosmeticRelay, APlacedEntityIsNamedEvenAfterTheAuthorityDestroysIt)
{
    JoinedMachines joined;
    (void)joined.Client.WorldState.CreateEntity();
    const EntityId clientCrate = joined.Client.Placed(77);
    const EntityId hostCrate = joined.Host.Placed(77);
    ASSERT_NE(hostCrate, clientCrate);

    EXPECT_TRUE(joined.Host.Run("crack", AuthoredValue::Entity(hostCrate)).Accepted());
    joined.Host.WorldState.DestroyEntity(hostCrate);
    (void)joined.Publish(1);
    joined.Exchange(2);
    joined.RunReceived();

    ASSERT_EQ(joined.Client.Heard.size(), 1u);
    EXPECT_EQ(joined.Client.Heard[0].Target, clientCrate);
}

TEST(NetCosmeticRelay, ASpawnedEntityIsWaitedForUntilItIsPublishedAndNoLonger)
{
    JoinedMachines joined;
    const EntityId spawned = joined.Host.WorldState.CreateEntity();
    const EntityId mirrored = joined.Client.WorldState.CreateEntity();
    NetEntityId id;
    joined.HostNames.IdOf = [&](EntityId) { return id; };
    joined.HostNames.WillBeNamed = [&](EntityId entity) { return entity == spawned; };
    joined.ClientNames.EntityOf = [&](NetEntityId named) { return named.Value == 5 ? mirrored : EntityId{}; };

    (void)joined.Host.Run("roar", AuthoredValue::Entity(spawned), 10);
    EXPECT_EQ(joined.Publish(10).Messages, 0u);
    id = NetEntityId{ 5 };
    EXPECT_EQ(joined.Publish(13).Messages, 1u);
    joined.Exchange(2);
    joined.RunReceived();
    ASSERT_EQ(joined.Client.Heard.size(), 1u);
    EXPECT_EQ(joined.Client.Heard[0].Target, mirrored);

    id = {};
    (void)joined.Host.Run("roar", AuthoredValue::Entity(spawned), 20);
    EXPECT_EQ(joined.Publish(50).Messages, 0u);
    EXPECT_EQ(joined.HostRelay.Sent().Expired, 0u);
    EXPECT_EQ(joined.Publish(51).Messages, 0u);
    EXPECT_EQ(joined.HostRelay.Sent().Expired, 1u);
    EXPECT_TRUE(joined.HostRelay.Log().Records().empty());
}

TEST(NetCosmeticRelay, ASoundOnAnEntityNoOtherMachineIsToldOfIsSentAtOnceWithoutIt)
{
    JoinedMachines joined;
    joined.HostNames.WillBeNamed = [](EntityId) { return false; };
    (void)joined.Host.Run("clang", AuthoredValue::Entity(joined.Host.WorldState.CreateEntity()));
    EXPECT_EQ(joined.Publish(1).Messages, 1u);
    joined.Exchange(2);
    joined.RunReceived();
    ASSERT_EQ(joined.Client.Heard.size(), 1u);
    EXPECT_EQ(joined.Client.Heard[0].Sound, "clang");
    EXPECT_FALSE(joined.Client.Heard[0].Target.IsValid());
    EXPECT_EQ(joined.HostRelay.Sent().Lost(), 0u);
}

TEST(NetCosmeticRelay, AVerbThatMeansSomethingElseWithoutAnEntityNoOtherMachineIsToldOfIsNotSent)
{
    JoinedMachines joined;
    joined.HostNames.WillBeNamed = [](EntityId) { return false; };
    (void)joined.Host.Run("flinch", AuthoredValue::Entity(joined.Host.WorldState.CreateEntity()), 1, "test.view_of");
    EXPECT_EQ(joined.Publish(1).Messages, 0u);
    EXPECT_EQ(joined.HostRelay.Sent().Unsendable, 1u);
    EXPECT_TRUE(joined.HostRelay.Log().Records().empty());
}

TEST(NetCosmeticRelay, ASoundOnAnEntityThisMachineLacksIsSkippedAndTheRestRun)
{
    JoinedMachines joined;
    joined.HostNames.IdOf = [](EntityId) { return NetEntityId{ 9 }; };
    (void)joined.Host.Run("far", AuthoredValue::Entity(joined.Host.WorldState.CreateEntity()));
    (void)joined.Host.Run("near");
    (void)joined.Publish(1);
    joined.Exchange(2);
    joined.RunReceived();
    ASSERT_EQ(joined.Client.Heard.size(), 1u);
    EXPECT_EQ(joined.Client.Heard[0].Sound, "near");
    EXPECT_EQ(joined.ClientRelay.Received().Unknown, 1u);
}

TEST(NetCosmeticRelay, ASoundThatArrivesASecondLateIsNotPlayed)
{
    JoinedMachines joined;
    (void)joined.Host.Run("bang", {}, 100);
    (void)joined.Publish(100);
    (void)joined.Host.Run("bang", {}, 101);
    (void)joined.Publish(101);
    joined.Exchange(2);
    joined.RunReceived(161);
    EXPECT_EQ(joined.Client.Heard.size(), 1u);
    EXPECT_EQ(joined.ClientRelay.Received().Late, 1u);
}

TEST(NetCosmeticRelay, ACrowdOfSoundsLeavesOneDatagramAFrameAndKeepsItsOrder)
{
    JoinedMachines joined;
    const std::string padding(200, '.');
    for (int i = 0; i < 12; ++i)
        (void)joined.Host.Run(std::to_string(i) + padding);
    std::size_t messages = 0;
    for (std::uint64_t tick = 1; (tick == 1 || joined.HostRelay.WaitingForRoom() > 0) && tick < 20; ++tick)
    {
        const NetCosmeticRelay::PublishStats sent = joined.Publish(tick);
        EXPECT_LE(sent.BytesQueued, kNetMaxFragmentPayloadBytes);
        messages += sent.Messages;
        joined.Exchange(2);
    }
    EXPECT_GT(messages, 1u);
    joined.RunReceived();
    ASSERT_EQ(joined.Client.Heard.size(), 12u);
    for (int i = 0; i < 12; ++i)
        EXPECT_EQ(joined.Client.Heard[i].Sound, std::to_string(i) + padding);
    EXPECT_EQ(joined.HostRelay.Sent().Lost(), 0u);
}

TEST(NetCosmeticRelay, TheLogTakesItsLimitAndCountsTheRest)
{
    JoinedMachines joined;
    for (std::size_t i = 0; i < CosmeticVerbLog::kCapacity; ++i)
        (void)joined.Host.Run("x");
    (void)joined.Publish(1);
    EXPECT_EQ(joined.HostRelay.Sent().OverLimit, 0u);

    JoinedMachines crowded;
    for (std::size_t i = 0; i < CosmeticVerbLog::kCapacity + 1; ++i)
        (void)crowded.Host.Run("x");
    (void)crowded.Publish(1);
    EXPECT_EQ(crowded.HostRelay.Sent().OverLimit, 1u);
}

TEST(NetCosmeticRelay, WhatWaitsForRoomTakesItsLimitAndCountsTheRest)
{
    JoinedMachines joined;
    for (std::size_t i = 0; i < CosmeticVerbLog::kCapacity; ++i)
        (void)joined.Host.Run("x");
    (void)joined.Publish(1);
    const std::size_t room = CosmeticVerbLog::kCapacity - joined.HostRelay.WaitingForRoom();
    ASSERT_GT(room, 0u);
    ASSERT_LT(room, CosmeticVerbLog::kCapacity);
    for (std::size_t i = 0; i < room; ++i)
        (void)joined.Host.Run("x");
    (void)joined.Publish(1);
    EXPECT_EQ(joined.HostRelay.Sent().OverLimit, 0u);
    for (std::size_t i = 0; i < room + 1; ++i)
        (void)joined.Host.Run("x");
    (void)joined.Publish(1);
    EXPECT_EQ(joined.HostRelay.Sent().OverLimit, 1u);
}

TEST(NetCosmeticRelay, APeerThatStopsAnsweringKeepsHalfItsReliableRoomForTheRest)
{
    JoinedMachines joined;
    joined.Exchange(10);
    const PeerId peer = joined.HostSession.ConnectedPeers().front();
    for (std::uint64_t tick = 1; tick <= kNetReliableWindow; ++tick)
    {
        (void)joined.Host.Run("x", {}, tick);
        (void)joined.Publish(tick);
    }
    EXPECT_EQ(joined.HostSession.FindPeer(peer)->Channels.ReliableWindowUsed(), kNetCosmeticReliableShare);
    EXPECT_EQ(joined.HostRelay.Sent().MissedByPeers, kNetReliableWindow - kNetCosmeticReliableShare);
    const std::array zone{ std::byte{ 1 } };
    EXPECT_TRUE(joined.HostSession.Send(peer, NetChannelKind::ReliableOrdered, zone));
}

TEST(NetCosmeticRelay, OneLostDatagramCountsWhatWasSentAfterItAgainstTheShare)
{
    JoinedMachines joined;
    joined.Exchange(10);
    const PeerId peer = joined.HostSession.ConnectedPeers().front();
    // Time stands still, so what was lost is not sent again.
    (void)joined.Host.Run("lost", {}, 1);
    (void)joined.Publish(1);
    joined.HostSession.Flush(joined.Now);
    (void)joined.ClientTransport.Receive();
    const std::array ack{ std::byte{ 1 } };
    for (std::uint64_t tick = 2; tick <= kNetReliableWindow; ++tick)
    {
        (void)joined.Host.Run("x", {}, tick);
        (void)joined.Publish(tick);
        joined.HostSession.Flush(joined.Now);
        (void)joined.ClientSession.Pump(joined.Now);
        ASSERT_TRUE(joined.ClientSession.Send(PeerId{}, NetChannelKind::UnreliableSequenced, ack));
        joined.ClientSession.Flush(joined.Now);
        (void)joined.HostSession.Pump(joined.Now);
    }
    const NetChannelSet& channels = joined.HostSession.FindPeer(peer)->Channels;
    EXPECT_EQ(channels.OutstandingReliable(), 1u);
    EXPECT_EQ(channels.ReliableWindowUsed(), kNetCosmeticReliableShare);
    EXPECT_EQ(joined.HostRelay.Sent().MissedByPeers, kNetReliableWindow - kNetCosmeticReliableShare);
}

TEST(NetCosmeticRelay, WhatWaitedTooLongLeavesItsRoomToWhatIsNew)
{
    JoinedMachines joined;
    for (std::size_t i = 0; i < CosmeticVerbLog::kCapacity; ++i)
        (void)joined.Host.Run(std::string(200, '.'), {}, 1);
    (void)joined.Publish(1);
    ASSERT_GT(joined.HostRelay.WaitingForRoom(), CosmeticVerbLog::kCapacity / 2);
    for (std::size_t i = 0; i < CosmeticVerbLog::kCapacity; ++i)
        (void)joined.Host.Run("new", {}, 1000);
    (void)joined.Publish(1000);
    EXPECT_EQ(joined.HostRelay.Sent().OverLimit, 0u);
}

TEST(NetCosmeticRelay, AProducerThatNamesNoTickMeansTheCurrentOne)
{
    JoinedMachines joined;
    (void)joined.Host.Run("bell", {}, 0);
    EXPECT_EQ(joined.Publish(5000).Messages, 1u);
    EXPECT_EQ(joined.HostRelay.Sent().Expired, 0u);
}

TEST(NetCosmeticRelay, ASpawnedEntityThatDiesWhileItsSoundWaitsForRoomIsStillNamed)
{
    JoinedMachines joined;
    const EntityId mirrored = joined.Client.WorldState.CreateEntity();
    bool known = true;
    joined.HostNames.IdOf = [&](EntityId) { return known ? NetEntityId{ 5 } : NetEntityId{}; };
    joined.ClientNames.EntityOf = [&](NetEntityId) { return mirrored; };
    for (int i = 0; i < 8; ++i)
        (void)joined.Host.Run(std::string(200, '.'));
    (void)joined.Host.Run("death", AuthoredValue::Entity(joined.Host.WorldState.CreateEntity()));
    (void)joined.Publish(1);
    ASSERT_GT(joined.HostRelay.WaitingForRoom(), 0u);
    known = false;
    (void)joined.Publish(2);
    joined.Exchange(2);
    joined.RunReceived();
    ASSERT_EQ(joined.Client.Heard.size(), 9u);
    EXPECT_EQ(joined.Client.Heard.back().Target, mirrored);
}

TEST(NetCosmeticRelay, APlacedEntityThisMachineLacksIsCountedAsUnknown)
{
    JoinedMachines joined;
    (void)joined.Host.Run("crack", AuthoredValue::Entity(joined.Host.Placed(77)));
    (void)joined.Publish(1);
    joined.Exchange(2);
    joined.RunReceived();
    EXPECT_TRUE(joined.Client.Heard.empty());
    EXPECT_EQ(joined.ClientRelay.Received().Unknown, 1u);
    EXPECT_EQ(joined.ClientRelay.Received().Rejected, 0u);
}

TEST(NetCosmeticRelay, WithNobodyJoinedNothingIsKept)
{
    Machine host;
    NetCosmeticRelay relay;
    LoopbackNetwork network;
    LoopbackTransport transport{ network };
    NetSession session{ transport };
    ASSERT_TRUE(session.Host(0, SharedIdentity()));
    host.Dispatcher.SetCosmeticLog(&relay.Log());
    (void)host.Run("bell");
    ASSERT_EQ(relay.Log().Records().size(), 1u);
    (void)relay.Publish(session, host.Verbs, {}, { 1, kTickSeconds });
    EXPECT_TRUE(relay.Log().Records().empty());
    EXPECT_EQ(relay.Sent().Lost(), 0u);
}

TEST(NetCosmeticRelay, AnAuthorityCannotRunAnythingButAnInstantCosmeticVerb)
{
    Machine client;
    client.Present();
    NetCosmeticVerb verb{ .Verb = "test.damage", .Arguments = AuthoredArguments(2) };
    verb.Arguments.Set(0, AuthoredValue::String("x"));
    EXPECT_EQ(NetRunCosmeticVerb(verb, client.Dispatcher), VerbAdmission::ScopeMismatch);
    verb.Verb = "test.loop";
    EXPECT_EQ(NetRunCosmeticVerb(verb, client.Dispatcher), VerbAdmission::KindMismatch);
    verb.Verb = "test.nothing";
    EXPECT_EQ(NetRunCosmeticVerb(verb, client.Dispatcher), VerbAdmission::UnresolvedBinding);
    verb.Verb = "test.sound";
    verb.Arguments.Set(0, AuthoredValue::Int(3));
    EXPECT_EQ(NetRunCosmeticVerb(verb, client.Dispatcher), VerbAdmission::InvalidArguments);
    verb.Arguments.Resize(1);
    EXPECT_EQ(NetRunCosmeticVerb(verb, client.Dispatcher), VerbAdmission::InvalidArguments);
    EXPECT_TRUE(client.Heard.empty());
}

TEST(NetCosmeticVerbWire, ABatchThatEndsMidwayIsMalformed)
{
    std::array<std::byte, 64> bytes{};
    NetWriter writer(bytes);
    writer.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::CosmeticVerb));
    writer.WriteU64(9);
    const std::array verb{ std::byte{ 1 }, std::byte{ 2 } };
    writer.WriteBytes(verb, verb.size());
    const std::span<const std::byte> whole = writer.Written();
    constexpr std::size_t kHeader = 9;
    NetCosmeticVerbBatch batch;
    for (std::size_t length = 0; length < whole.size(); ++length)
        EXPECT_EQ(NetDecodeCosmeticVerbBatch(whole.first(length), batch), length == kHeader) << length;
    ASSERT_TRUE(NetDecodeCosmeticVerbBatch(whole, batch));
    EXPECT_EQ(batch.Tick, 9u);
    EXPECT_EQ(batch.Verbs.size(), 1u);
}
