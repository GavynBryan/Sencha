#include <gtest/gtest.h>

#include "../support/TurnedUps.h"

#include <authored/CosmeticVerbLog.h>
#include <authored/VerbBinding.h>
#include <authored/VerbDispatcher.h>
#include <authored/VerbRegistry.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/LoopbackTransport.h>
#include <net/NetChannel.h>
#include <net/NetCosmeticRelay.h>
#include <net/NetCosmeticVerb.h>
#include <net/NetSession.h>
#include <net/ReplicationCodec.h>
#include <world/GravityFrame.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <vector>

// A cosmetic verb the authority's own content ran, on its way to every other machine: how it is written, what is
// refused, that each machine runs it once, and what gives way when there is too much of it.

namespace
{
constexpr double kTickSeconds = 1.0 / 60.0;

DataFieldSchema Optional(DataFieldSchema inner)
{
    DataFieldSchema field = MakeDataField(DataFieldKind::Optional, inner.Key, inner.Key);
    field.Required = false;
    field.Children.push_back(std::move(inner));
    return field;
}

VerbDefinition Verb(std::string name, AuthoredScope scope, VerbKind kind = VerbKind::Instant)
{
    VerbDefinition verb;
    verb.Name = std::move(name);
    verb.Scope = scope;
    verb.Kind = kind;
    verb.Prediction = scope == AuthoredScope::Cosmetic ? AuthoredPrediction::Presentation
                                                       : AuthoredPrediction::AuthorityOnly;
    verb.Arguments.Children.push_back(MakeDataField(DataFieldKind::String, "sound", "Sound"));
    verb.Arguments.Children.push_back(Optional(MakeDataField(DataFieldKind::Entity, "target", "Target")));
    verb.Arguments.Children.back().Reference.OmitUnreplicated = true;
    return verb;
}

struct HeardSound
{
    std::string Sound;
    EntityId Target;
    std::optional<::GravityFrame> GravityFrame;
};

// One machine: its world, its vocabulary, and what it was asked to present.
struct Machine
{
    Machine()
    {
        WorldState.RegisterComponent<PersistentIdComponent>();
        WorldState.RegisterComponent<GravityFrame>();
        WorldState.RegisterComponent<Parent>();
        Index = &WorldState.AddResource<PersistentEntityIndex>();
        VerbRegistrationScope scope(Verbs, "test");
        (void)scope.Declare(Verb("test.sound", AuthoredScope::Cosmetic));
        (void)scope.Declare(Verb("test.loop", AuthoredScope::Cosmetic, VerbKind::Lease));
        (void)scope.Declare(Verb("test.damage", AuthoredScope::Gameplay));
        // As camera.shake: with no target it is for every view.
        VerbDefinition viewOf = Verb("test.view_of", AuthoredScope::Cosmetic);
        viewOf.Arguments.Children[1].Reference.OmitUnreplicated = false;
        (void)scope.Declare(std::move(viewOf));
        EXPECT_TRUE(scope.Commit());
        Dispatcher.SetEntityIndex(Index);
        Dispatcher.SetWorld(&WorldState);
    }

    void Present()
    {
        for (const char* name : { "test.sound", "test.loop", "test.damage", "test.view_of" })
            Tokens.push_back(Dispatcher.Bind(Verbs.Find(name), *this));
    }

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        std::string_view sound;
        HeardSound heard;
        (void)invocation.Arguments->TryGetString(0, sound);
        (void)invocation.Arguments->TryGetEntity(1, heard.Target);
        heard.Sound = sound;
        if (invocation.GravityFrame != nullptr)
            heard.GravityFrame = *invocation.GravityFrame;
        Heard.push_back(heard);
        return VerbAdmission::Accepted;
    }

    EntityId Placed(std::uint64_t id)
    {
        const EntityId entity = WorldState.CreateEntity();
        WorldState.AddComponent<PersistentIdComponent>(entity, { PersistentEntityId{ id } });
        return entity;
    }

    VerbInvocationResult Run(std::string sound, AuthoredValue target = {}, std::uint64_t tick = 1,
                             std::string_view verb = "test.sound", bool authorityAlone = true)
    {
        return RunAs({ .Tick = tick, .RelayToPeers = authorityAlone }, std::move(sound), std::move(target), verb);
    }

    VerbInvocationResult RunAs(const VerbInvocationSource& source, std::string sound, AuthoredValue target = {},
                               std::string_view verb = "test.sound")
    {
        CompiledVerbBinding binding;
        binding.Catalog = Verbs.Catalog();
        binding.Verb = Verbs.Find(verb);
        binding.Revision = Verbs.Revision(binding.Verb);
        binding.Constants.Resize(2);
        binding.Constants.Set(0, AuthoredValue::String(std::move(sound)));
        binding.Constants.Set(1, std::move(target));
        return Dispatcher.Invoke(binding, {}, source);
    }

    World WorldState;
    PersistentEntityIndex* Index = nullptr;
    VerbRegistry Verbs;
    VerbDispatcher Dispatcher{ Verbs };
    std::vector<VerbBindingToken> Tokens;
    std::vector<HeardSound> Heard;
};

NetIdentity SharedIdentity()
{
    return NetIdentity{ .ModuleFingerprint = 1, .WorldIdentity = 2, .FixedTickRateMilliHz = 60000 };
}

// A host and a client machine joined by real sessions over an in-process network.
struct JoinedMachines
{
    JoinedMachines()
    {
        Host.Present();
        Client.Present();
        Host.Dispatcher.SetCosmeticLog(&HostRelay.Log());
        EXPECT_TRUE(HostSession.Host(0, SharedIdentity()));
        EXPECT_TRUE(ClientSession.Connect(HostSession.LocalAddress(), SharedIdentity()));
        Exchange(6);
        EXPECT_TRUE(ClientSession.IsConnected());
    }

    void Exchange(int frames = 1, bool clientAnswers = true)
    {
        for (int i = 0; i < frames; ++i)
        {
            Now += kTickSeconds;
            (void)HostSession.Pump(Now);
            HostSession.Flush(Now);
            if (!clientAnswers)
                continue;
            for (const NetSession::Delivery& delivery : ClientSession.Pump(Now))
                Received.push_back(delivery.Payload);
            ClientSession.Flush(Now);
        }
    }

    NetCosmeticRelay::PublishStats Publish(std::uint64_t tick)
    {
        return HostRelay.Publish(HostSession, Host.Verbs, HostNames, { tick, kTickSeconds });
    }

    void RunReceived(std::uint64_t appliedTick = 0)
    {
        for (const std::vector<std::byte>& payload : Received)
            EXPECT_TRUE(ClientRelay.Receive(payload, Client.Dispatcher, ClientNames, { appliedTick, kTickSeconds }));
        Received.clear();
    }

    Machine Host;
    Machine Client;
    NetCosmeticRelay HostRelay;
    NetCosmeticRelay ClientRelay;
    NetVerbNames HostNames;
    NetVerbNames ClientNames;
    LoopbackNetwork Network;
    LoopbackTransport HostTransport{ Network };
    LoopbackTransport ClientTransport{ Network };
    NetSession HostSession{ HostTransport };
    NetSession ClientSession{ ClientTransport };
    double Now = 0.0;
    std::vector<std::vector<std::byte>> Received;
};

// As a verb that leaves out none of its arguments.
std::vector<std::byte> Encoded(const NetCosmeticVerb& verb, const NetVerbNames& names, NetVerbEncode& status)
{
    VerbDefinition definition;
    definition.Name = verb.Verb;
    definition.Arguments.Children.resize(verb.Arguments.Size());
    std::vector<std::byte> bytes(8192);
    NetWriter writer(bytes);
    status = NetEncodeCosmeticVerb(definition, verb.Arguments, verb.GravityFrame, names, writer);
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
    const NetVerbNames names{ .Tags = &tags,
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
                                           AuthoredValue::PersistentEntity(PersistentEntityId{ 42 }) };
    NetCosmeticVerb verb{ .Verb = "audio.play", .Arguments = AuthoredArguments(sent.size()) };
    for (std::size_t i = 0; i < sent.size(); ++i)
        verb.Arguments.Set(i, sent[i]);

    NetVerbEncode status = NetVerbEncode::Unsendable;
    const std::vector<std::byte> bytes = Encoded(verb, names, status);
    ASSERT_EQ(status, NetVerbEncode::Ok);
    NetCosmeticVerb back;
    ASSERT_EQ(NetDecodeCosmeticVerb(bytes, names, back), NetVerbDecode::Ok);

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

    for (std::size_t length = 0; length < bytes.size(); ++length)
        EXPECT_EQ(NetDecodeCosmeticVerb(std::span(bytes).first(length), names, back), NetVerbDecode::Malformed) << length;
    std::vector<std::byte> trailing = bytes;
    trailing.push_back(std::byte{ 0 });
    EXPECT_EQ(NetDecodeCosmeticVerb(trailing, names, back), NetVerbDecode::Malformed);
}

namespace
{
NetCosmeticVerb SoundFalling(const GravityFrame& gravityFrame)
{
    NetCosmeticVerb verb{ .Verb = "audio.play", .Arguments = AuthoredArguments(1), .GravityFrame = gravityFrame };
    verb.Arguments.Set(0, AuthoredValue::Bool(true));
    return verb;
}
} // namespace

// What SoundFalling costs: the verb's name and the count of its arguments, then the argument's kind and its value.
constexpr std::size_t kLengthPrefix = sizeof(std::uint16_t);
constexpr std::size_t kCountByte = 1;
constexpr std::size_t kWithoutAFrame = kLengthPrefix + std::string_view("audio.play").size() + kCountByte + 1 + 1;
// One field, so one bit says that it is present; the four floats then end within the byte after them.
constexpr std::size_t kPresenceBits = 1;
constexpr std::size_t kEncodedFrame = (kPresenceBits + 8 * sizeof(Quatf) + 7) / 8;

TEST(NetCosmeticVerbWire, AGravityFrameArrivesToTheByteAndIsSentOnlyWhereItTurnsAnything)
{
    const NetVerbNames names;
    NetCosmeticVerb back;
    struct Told
    {
        const char* Name;
        GravityFrame Falls;
        bool Sent;
    };
    // The floor again after the others: what was decoded before leaves nothing.
    for (const Told& told : { Told{ "on the floor", {}, false },
                              Told{ "on a wall", GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f)), true },
                              Told{ "on no axis at all", GravityFrameTurnedBy(TurnedByDegrees(37.0f, 71.0f, -112.0f)), true },
                              Told{ "on the floor", {}, false } })
    {
        SCOPED_TRACE(told.Name);
        NetVerbEncode status = NetVerbEncode::Unsendable;
        const std::vector<std::byte> bytes = Encoded(SoundFalling(told.Falls), names, status);
        ASSERT_EQ(status, NetVerbEncode::Ok);
        EXPECT_EQ(bytes.size(), kWithoutAFrame + (told.Sent ? kLengthPrefix + kEncodedFrame : 0));
        ASSERT_EQ(NetDecodeCosmeticVerb(bytes, names, back), NetVerbDecode::Ok);
        EXPECT_TRUE(SameFrameBytes(back.GravityFrame, told.Falls)) << back.GravityFrame.Rotation;

        for (std::size_t length = 0; length < bytes.size(); ++length)
            EXPECT_EQ(NetDecodeCosmeticVerb(std::span(bytes).first(length), names, back), NetVerbDecode::Malformed) << length;
        std::vector<std::byte> trailing = bytes;
        trailing.push_back(std::byte{ 0 });
        EXPECT_EQ(NetDecodeCosmeticVerb(trailing, names, back), NetVerbDecode::Malformed);
    }
}

// The highest bit of the count says that a frame follows, and the rest is still held to the most arguments.
TEST(NetCosmeticVerbWire, ACountAboveTheMostArgumentsIsRefusedWithAFrameOrWithout)
{
    const NetVerbNames names;
    NetVerbEncode status = NetVerbEncode::Unsendable;
    std::vector<std::byte> bytes =
        Encoded(SoundFalling(GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f))), names, status);
    ASSERT_EQ(status, NetVerbEncode::Ok);
    const std::size_t countAt = kWithoutAFrame - 1 - 1 - kCountByte;
    constexpr std::uint8_t kFrameFollows = 0x80;
    ASSERT_EQ(std::to_integer<std::uint8_t>(bytes[countAt]), kFrameFollows | 1u);
    // Enough for every argument a count may claim, each a bool: the count alone is at fault.
    bytes.resize(bytes.size() + 2 * 0x7F, std::byte{ 0 });
    for (const std::uint8_t count : { std::uint8_t(kNetMaxVerbArguments + 1), std::uint8_t(0x7F),
                                      std::uint8_t(kFrameFollows | (kNetMaxVerbArguments + 1)), std::uint8_t(0xFF) })
    {
        bytes[countAt] = std::byte{ count };
        NetCosmeticVerb back;
        EXPECT_EQ(NetDecodeCosmeticVerb(bytes, names, back), NetVerbDecode::Malformed) << int(count);
        EXPECT_EQ(back.Arguments.Size(), 0u) << int(count) << ": refused before anything is made room for";
    }
}

TEST(NetCosmeticVerbWire, AGravityFrameThatIsNotFiniteIsTakenByNeitherEnd)
{
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    const NetVerbNames names;
    for (const Quatf& rotation : { Quatf(kNaN, 0.0f, 0.0f, 1.0f), Quatf(0.0f, 0.0f, kInfinity, 1.0f) })
    {
        NetVerbEncode status = NetVerbEncode::Ok;
        (void)Encoded(SoundFalling({ rotation }), names, status);
        EXPECT_EQ(status, NetVerbEncode::Unsendable);
    }

    // As a hostile authority may write one.
    const auto forged = [&](bool present, const Quatf& rotation) {
        NetVerbEncode status = NetVerbEncode::Unsendable;
        std::vector<std::byte> bytes = Encoded(SoundFalling(GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f))), names, status);
        NetBitWriter writer{ std::span(bytes).last(kEncodedFrame) };
        writer.WriteBool(present);
        for (const float component : { rotation.X, rotation.Y, rotation.Z, rotation.W })
            writer.WriteFloat(component);
        NetCosmeticVerb back;
        const NetVerbDecode decoded = NetDecodeCosmeticVerb(bytes, names, back);
        if (decoded == NetVerbDecode::Ok)
        {
            EXPECT_NEAR(UpOf(back.GravityFrame).Magnitude(), 1.0f, 1.0e-6f) << rotation;
        }
        return decoded;
    };
    EXPECT_EQ(forged(true, Quatf(0.0f, 0.0f, 1.0f, 1.0f)), NetVerbDecode::Ok);
    EXPECT_EQ(forged(true, Quatf(kNaN, 0.0f, 0.0f, 1.0f)), NetVerbDecode::Malformed);
    EXPECT_EQ(forged(true, Quatf(0.0f, 0.0f, 0.0f, kInfinity)), NetVerbDecode::Malformed);
    EXPECT_EQ(forged(false, Quatf::Identity()), NetVerbDecode::Malformed);
    // Of no unit length, and taken as the component's is.
    for (const Quatf& rotation : { Quatf(0.0f, 0.0f, 0.0f, 0.0f), Quatf(3.0f, -9.0f, 4.0f, 0.5f),
                                   Quatf(1.0e30f, 0.0f, 1.0e30f, 0.0f), Quatf(1.0e-30f, 0.0f, 0.0f, 0.0f) })
        EXPECT_EQ(forged(true, rotation), NetVerbDecode::Ok) << rotation;
}

TEST(NetCosmeticVerbWire, WhatCannotTravelIsNotWritten)
{
    const NetVerbNames names;
    const auto statusOf = [&](AuthoredValue value) {
        NetCosmeticVerb verb{ .Verb = "audio.play", .Arguments = AuthoredArguments(1) };
        verb.Arguments.Set(0, std::move(value));
        NetVerbEncode status = NetVerbEncode::Ok;
        (void)Encoded(verb, names, status);
        return status;
    };
    EXPECT_EQ(statusOf(AuthoredValue::Record({})), NetVerbEncode::Unsendable);
    EXPECT_EQ(statusOf(AuthoredValue::Array({})), NetVerbEncode::Unsendable);
    EXPECT_EQ(statusOf(AuthoredValue::Tag(GameplayTagId{ 1 })), NetVerbEncode::Unsendable);
    EXPECT_EQ(statusOf(AuthoredValue::Entity(EntityId{ 1, 1 })), NetVerbEncode::Unsendable);
    EXPECT_EQ(statusOf(AuthoredValue::String(std::string(kNetMaxVerbTextBytes, 'a'))), NetVerbEncode::Ok);
    EXPECT_EQ(statusOf(AuthoredValue::String(std::string(kNetMaxVerbTextBytes + 1, 'a'))), NetVerbEncode::Unsendable);

    NetVerbEncode status = NetVerbEncode::Ok;
    (void)Encoded({ .Verb = "a", .Arguments = AuthoredArguments(kNetMaxVerbArguments) }, names, status);
    EXPECT_EQ(status, NetVerbEncode::Ok);
    (void)Encoded({ .Verb = "a", .Arguments = AuthoredArguments(kNetMaxVerbArguments + 1) }, names, status);
    EXPECT_EQ(status, NetVerbEncode::Unsendable);
    (void)Encoded({ .Verb = std::string(kNetMaxVerbNameBytes, 'a'), .Arguments = {} }, names, status);
    EXPECT_EQ(status, NetVerbEncode::Ok);
    (void)Encoded({ .Verb = std::string(kNetMaxVerbNameBytes + 1, 'a'), .Arguments = {} }, names, status);
    EXPECT_EQ(status, NetVerbEncode::Unsendable);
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

// It falls as its producer does when it runs, unless the source names another way.
TEST(NetCosmeticRelay, AVerbIsShownFallingTheSameWayOnEveryMachineThoughItsProducerTurnsOverBeforeItIsSent)
{
    JoinedMachines joined;
    World& host = joined.Host.WorldState;
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const GravityFrame ceiling = GravityFrameTurnedBy(TurnedByDegrees(180.0f, 0.0f, 0.0f));
    const EntityId onTheWall = host.CreateEntity();
    host.AddComponent<GravityFrame>(onTheWall, wall);
    const EntityId inItsHand = host.CreateEntity();
    host.AddComponent(inItsHand, Parent{ onTheWall });
    const EntityId turnedAboutUp = host.CreateEntity();
    const GravityFrame yawed = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 57.0f, 0.0f));
    host.AddComponent<GravityFrame>(turnedAboutUp, yawed);
    const EntityId gone = host.CreateEntity();
    host.DestroyEntity(gone);
    const GravityFrame theWorlds;

    struct Asked
    {
        const char* By;
        EntityId Producer;
        const GravityFrame* Named;
        GravityFrame Falls;
    };
    for (const Asked& asked : { Asked{ "nobody", {}, nullptr, {} }, Asked{ "one that is gone", gone, nullptr, {} },
                                Asked{ "one on a wall", onTheWall, nullptr, wall },
                                Asked{ "what it holds", inItsHand, nullptr, wall },
                                Asked{ "one on a wall, of what fell to the ceiling", onTheWall, &ceiling, ceiling },
                                Asked{ "one on a wall, of what fell as the World does", onTheWall, &theWorlds, {} },
                                Asked{ "one turned about up", turnedAboutUp, nullptr, {} },
                                Asked{ "nobody, of what is turned about up", {}, &yawed, {} } })
    {
        SCOPED_TRACE(asked.By);
        joined.Host.Heard.clear();
        joined.Client.Heard.clear();
        const VerbInvocationSource source{
            .Producer = asked.Producer, .Tick = 1, .GravityFrame = asked.Named, .RelayToPeers = true };
        ASSERT_TRUE(joined.Host.RunAs(source, "sparks").Accepted());
        // Turned over since, before it is sent.
        ASSERT_TRUE(SetGravityFrame(host, onTheWall, Quatf::FromPitchYawRollDegrees(Vec3d(-90.0f, 0.0f, 0.0f)), { "test" }));
        (void)joined.Publish(1);
        joined.Exchange(2);
        joined.RunReceived();
        ASSERT_TRUE(SetGravityFrame(host, onTheWall, wall.Rotation, { "test" }));

        for (const Machine* machine : { &joined.Host, &joined.Client })
        {
            ASSERT_EQ(machine->Heard.size(), 1u);
            ASSERT_TRUE(machine->Heard[0].GravityFrame.has_value());
            EXPECT_TRUE(SameFrameBytes(*machine->Heard[0].GravityFrame, asked.Falls))
                << (machine == &joined.Host ? "host " : "client ") << machine->Heard[0].GravityFrame->Rotation;
        }
    }

    joined.Host.Heard.clear();
    ASSERT_TRUE(joined.Host.RunAs({ .Producer = onTheWall, .Tick = 1 }, "hurt", {}, "test.damage").Accepted());
    EXPECT_FALSE(joined.Host.Heard[0].GravityFrame.has_value()) << "a gameplay verb shows nothing";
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
