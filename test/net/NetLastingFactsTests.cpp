#include "JoinedSessions.h"

#include <core/logging/LoggingProvider.h>
#include <net/NetLastingFacts.h>
#include <net/NetProtocol.h>

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// What is so on the authority until it changes: every peer knows the newest of it, whenever it joined, and nothing
// it is not to be told of.

namespace
{
constexpr ZoneId kArena{ 0xa3 };

std::span<const std::byte> BytesOf(std::string_view text) { return std::as_bytes(std::span(text)); }

struct FactToTell
{
    std::uint64_t Version = 1;
    std::string Text;
    ZoneId Zone{};
};

struct ToldSession : JoinedSessions
{
    NetFactPublisher::PublishStats Tell(const std::map<std::uint64_t, FactToTell>& facts)
    {
        Facts.BeginPass(Now);
        for (const auto& [id, fact] : facts)
            if (const NetFactKey key{ NetFactKind::LogicGraph, id }; !Facts.Keep(key, fact.Zone, fact.Version))
                Facts.Set(key, fact.Zone, fact.Version, BytesOf(fact.Text));
        Facts.EndPass();
        return Facts.Publish(HostSession, [&](PeerId, ZoneId zone) { return zone == Loaded; });
    }

    // What the client was told, by id.
    std::map<std::uint64_t, std::string> Known(int frames = 2)
    {
        Exchange(frames);
        for (const std::vector<std::byte>& payload : Received)
            EXPECT_TRUE(Told.Receive(payload));
        Received.clear();
        std::map<std::uint64_t, std::string> known;
        for (const NetFactStore::Fact& fact : Told.Of(NetFactKind::LogicGraph))
            known[fact.Key.Id] = std::string(reinterpret_cast<const char*>(fact.Bytes.data()), fact.Bytes.size());
        return known;
    }

    void Rest() { Exchange(static_cast<int>(kNetFactRestSeconds / kTickSeconds) + 1); }

    NetFactPublisher Facts;
    NetFactStore Told;
    // The one zone the client has open.
    ZoneId Loaded;
};

using Texts = std::map<std::uint64_t, std::string>;
} // namespace

TEST(NetLastingFacts, APeerIsToldOnceAndAgainOnlyWhenItChanges)
{
    ToldSession session;
    EXPECT_EQ(session.Tell({ { 1, { .Text = "shut" } }, { 2, { .Text = "lit" } } }).Messages, 1u);
    EXPECT_EQ(session.Known(), (Texts{ { 1, "shut" }, { 2, "lit" } }));
    session.Rest();
    EXPECT_EQ(session.Tell({ { 1, { .Text = "shut" } }, { 2, { .Text = "lit" } } }).Messages, 0u);
    EXPECT_EQ(session.Tell({ { 1, { .Version = 2, .Text = "open" } }, { 2, { .Text = "lit" } } }).Messages, 1u);
    EXPECT_EQ(session.Known(), (Texts{ { 1, "open" }, { 2, "lit" } }));
    session.Rest();
    EXPECT_EQ(session.Tell({ { 1, { .Version = 3, .Text = "open" } }, { 2, { .Text = "lit" } } }).Messages, 0u)
        << "a new version that says the same";
}

TEST(NetLastingFacts, OneThatIsNoLongerNamedIsOver)
{
    ToldSession session;
    (void)session.Tell({ { 1, { .Text = "shut" } }, { 2, { .Text = "lit" } } });
    (void)session.Known();
    EXPECT_EQ(session.Tell({ { 2, { .Text = "lit" } } }).Messages, 1u);
    EXPECT_EQ(session.Known(), (Texts{ { 2, "lit" } }));
}

TEST(NetLastingFacts, OneThatChangesEveryFrameIsToldAsItIsWhenItHasRested)
{
    ToldSession session;
    std::uint32_t messages = 0;
    std::uint64_t version = 0;
    constexpr int kFrames = 60;
    for (int i = 0; i < kFrames; ++i)
    {
        ++version;
        messages += session.Tell({ { 1, { .Version = version, .Text = std::to_string(version) } } }).Messages;
        session.Exchange();
    }
    EXPECT_GE(messages, 8u);
    EXPECT_LE(messages, 11u) << "ten times a second";
    session.Rest();
    (void)session.Tell({ { 1, { .Version = version, .Text = std::to_string(version) } } });
    EXPECT_EQ(session.Known(), (Texts{ { 1, std::to_string(kFrames) } })) << "and the last of it is never missed";
}

TEST(NetLastingFacts, OneWhoJoinsLateIsToldWhatIsSoNow)
{
    ToldSession session;
    (void)session.Tell({ { 1, { .Text = "shut" } } });
    session.Rest();
    (void)session.Tell({ { 1, { .Version = 2, .Text = "open" } } });
    (void)session.Known();

    LoopbackTransport transport{ session.Network };
    NetSession late{ transport };
    ASSERT_TRUE(late.Connect(session.HostSession.LocalAddress(), SharedIdentity()));
    NetFactStore told;
    for (int i = 0; i < 12; ++i)
    {
        (void)session.Tell({ { 1, { .Version = 2, .Text = "open" } } });
        session.Exchange();
        for (const NetSession::Delivery& delivery : late.Pump(session.Now))
            if (!delivery.Payload.empty()
                && static_cast<NetPayloadKind>(delivery.Payload.front()) == NetPayloadKind::LastingFacts)
            {
                EXPECT_TRUE(told.Receive(delivery.Payload));
            }
        late.Flush(session.Now);
    }
    ASSERT_EQ(told.Count(), 1u);
    EXPECT_EQ(told.Of(NetFactKind::LogicGraph).front().Bytes.size(), 4u);
}

TEST(NetLastingFacts, OneInAZoneAPeerDoesNotHoldIsNotToldAndIsOverAsTheZoneGoes)
{
    ToldSession session;
    const std::map<std::uint64_t, FactToTell> facts{ { 1, { .Text = "arena", .Zone = kArena } }, { 2, { .Text = "all" } } };
    (void)session.Tell(facts);
    EXPECT_EQ(session.Known(), (Texts{ { 2, "all" } }));
    session.Loaded = kArena;
    (void)session.Tell(facts);
    EXPECT_EQ(session.Known(), (Texts{ { 1, "arena" }, { 2, "all" } }));
    session.Loaded = {};
    (void)session.Tell(facts);
    EXPECT_EQ(session.Known(), (Texts{ { 2, "all" } }));
}

TEST(NetLastingFacts, OneAtTheLimitIsToldAndOnePastItIsCountedAndLeavesTheRest)
{
    ToldSession session;
    (void)session.Tell({ { 1, { .Text = std::string(kNetMaxFactBytes, 'a') } }, { 2, { .Text = "lit" } } });
    EXPECT_EQ(session.Facts.RefusedNow(), 0u);
    const Texts known = session.Known(30);
    ASSERT_EQ(known.size(), 2u);
    EXPECT_EQ(known.at(1).size(), kNetMaxFactBytes);

    session.Rest();
    (void)session.Tell({ { 1, { .Version = 2, .Text = std::string(kNetMaxFactBytes + 1, 'a') } }, { 2, { .Text = "lit" } } });
    EXPECT_EQ(session.Facts.RefusedNow(), 1u);
    EXPECT_EQ(session.Known(30), (Texts{ { 2, "lit" } })) << "what it said last is no longer so";
}

TEST(NetLastingFacts, APeerThatStopsAnsweringKeepsHalfItsReliableRoomForTheRest)
{
    ToldSession session;
    session.Exchange(10);
    const PeerId peer = session.HostSession.ConnectedPeers().front();
    std::map<std::uint64_t, FactToTell> facts;
    for (std::uint64_t id = 0; id < kNetReliableWindow * 2; ++id)
        facts[id] = { .Text = std::string(kNetMaxFragmentPayloadBytes / 2, 'a') };
    (void)session.Tell(facts);
    EXPECT_LE(session.HostSession.FindPeer(peer)->Channels.ReliableWindowUsed(), kNetContentReliableShare);
    for (int i = 0; i < 400 && session.Told.Count() < facts.size(); ++i)
    {
        // What a client has received goes back on what it sends, as its commands do each frame.
        const std::byte command{ 0x7F };
        EXPECT_TRUE(session.ClientSession.Send(PeerId{}, NetChannelKind::UnreliableSequenced, std::span(&command, 1)));
        (void)session.Known(1);
        (void)session.Tell(facts);
    }
    EXPECT_EQ(session.Told.Count(), facts.size()) << "and all of it comes in time";
}

TEST(NetLastingFacts, OneThatWaitsKeepsWhatWasToldOfIt)
{
    ToldSession session;
    (void)session.Tell({ { 1, { .Text = "shut" } } });
    (void)session.Known();
    session.Facts.BeginPass(session.Now);
    session.Facts.Wait({ NetFactKind::LogicGraph, 1 });
    session.Facts.EndPass();
    (void)session.Facts.Publish(session.HostSession, [](PeerId, ZoneId) { return true; });
    EXPECT_EQ(session.Known(), (Texts{ { 1, "shut" } }));
}

TEST(NetLastingFacts, AMessageThatEndsMidwayOrNamesAnUnknownKindIsMalformed)
{
    std::vector<std::byte> bytes(64);
    NetWriter writer(bytes);
    writer.WriteU8(static_cast<std::uint8_t>(NetPayloadKind::LastingFacts));
    writer.WriteU8(1);
    writer.WriteU8(static_cast<std::uint8_t>(NetFactKind::HeldVerb));
    writer.WriteU64(7);
    writer.WriteBytes(BytesOf("abc"), 3);
    bytes.resize(writer.Size());
    for (std::size_t length = 0; length < bytes.size(); ++length)
        EXPECT_EQ(NetFactStore().Receive(std::span(bytes).first(length)), length == 1) << length;
    NetFactStore store;
    EXPECT_TRUE(store.Receive(bytes));
    EXPECT_EQ(store.Of(NetFactKind::HeldVerb).size(), 1u);
    bytes[2] = std::byte{ 99 };
    EXPECT_FALSE(store.Receive(bytes));
}
