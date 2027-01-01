#include <gtest/gtest.h>

#include <net/LoopbackTransport.h>
#include <net/NetSession.h>
#include <net/SimulatedTransport.h>

#include <cstdint>

//=============================================================================
// A whole session over a connection that is behaving badly.
//
// Two sessions, a real handshake and real keepalives, with an impairment schedule
// between them. Seeded and stepped by hand, so a failure replays from its seed.
// What a bad link does to a player's input is in InputTimingTests.cpp.
//=============================================================================

namespace
{
    constexpr double kTickSeconds = 1.0 / 60.0;

    NetIdentity LinkIdentity()
    {
        NetIdentity identity;
        identity.ModuleFingerprint = 0xA11CE;
        identity.WorldIdentity = 0xB0B;
        identity.FixedTickRateMilliHz = 60000;
        return identity;
    }

    struct Endpoint
    {
        Endpoint(LoopbackNetwork& network, const NetImpairment& impairment)
            : Wire(network), Link(Wire, impairment), Session(Link)
        {
        }

        LoopbackTransport Wire;
        SimulatedTransport Link;
        NetSession Session;
    };

    class DegradedLink
    {
    public:
        explicit DegradedLink(const NetImpairment& impairment)
            : Host(Network, impairment), Client(Network, impairment)
        {
        }

        [[nodiscard]] bool Join(int maxSteps)
        {
            if (!Host.Session.Host(0, LinkIdentity()))
                return false;
            if (!Client.Session.Connect(Host.Session.LocalAddress(), LinkIdentity()))
                return false;
            for (int step = 0; step < maxSteps && !Client.Session.IsConnected(); ++step)
                Step();
            return Client.Session.IsConnected();
        }

        void Step()
        {
            Now += kTickSeconds;
            (void)Host.Session.Pump(Now);
            (void)Client.Session.Pump(Now);
            Host.Session.Flush(Now);
            Client.Session.Flush(Now);
        }

        LoopbackNetwork Network;
        Endpoint Host;
        Endpoint Client;
        double Now = 0.0;
    };
}

// A fifth of everything lost, for long enough that the ten-second timeout would
// have fired several times over if keepalives were not surviving it.
TEST(NetDegradedLink, AClientSurvivesSustainedLoss)
{
    NetImpairment impairment;
    impairment.LossPercent = 20;
    impairment.Seed = 20260808;

    DegradedLink link(impairment);
    ASSERT_TRUE(link.Join(600)) << "the handshake never completed through the loss";

    for (int step = 0; step < 3600; ++step)  // a minute at sixty ticks
        link.Step();

    EXPECT_TRUE(link.Client.Session.IsConnected())
        << "the client timed out on a connection that was merely lossy";
    EXPECT_EQ(link.Host.Session.PeerCount(), 1u)
        << "the authority dropped a peer that was still talking";

    const NetPeer* peer = link.Host.Session.FindPeer(link.Client.Session.LocalPeerId());
    ASSERT_NE(peer, nullptr);
    EXPECT_EQ(peer->State, NetPeerState::Connected);
    EXPECT_EQ(peer->Strikes, 0u)
        << "lost datagrams were counted against the peer as protocol violations";

    // The impairment has to have happened, or this test proves the happy path
    // under a different name.
    EXPECT_GT(link.Client.Link.Dropped(), 0u);
    EXPECT_GT(link.Host.Link.Dropped(), 0u);
}

// A client places its first command by it, so it cannot wait for a keepalive.
TEST(NetDegradedLink, TheRoundTripIsKnownOnJoining)
{
    NetImpairment delayed;
    delayed.LatencySteps = 4; // there, and as long back
    delayed.Seed = 7;

    DegradedLink link(delayed);
    ASSERT_TRUE(link.Join(600));
    const double ticks = static_cast<double>(link.Client.Session.RoundTripMicroseconds()) * 1.0e-6 / kTickSeconds;
    EXPECT_GE(ticks, 7.5);
    EXPECT_LE(ticks, 10.5);
}
