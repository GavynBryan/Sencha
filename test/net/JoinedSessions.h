#pragma once

#include <net/LoopbackTransport.h>
#include <net/NetSession.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <span>
#include <vector>

inline constexpr double kTickSeconds = 1.0 / 60.0;

inline NetIdentity SharedIdentity()
{
    return NetIdentity{ .ModuleFingerprint = 1, .WorldIdentity = 2, .FixedTickRateMilliHz = 60000 };
}

// A host and a client that has been admitted, over an in-process network.
struct JoinedSessions
{
    JoinedSessions()
    {
        EXPECT_TRUE(HostSession.Host(0, SharedIdentity()));
        EXPECT_TRUE(ClientSession.Connect(HostSession.LocalAddress(), SharedIdentity()));
        Exchange(6);
        EXPECT_TRUE(ClientSession.IsConnected());
    }

    // What a client has received goes back on what it sends, which is its commands, each frame.
    void SendCommand()
    {
        const std::byte command{ 0x7F };
        if (ClientSession.IsConnected())
        {
            EXPECT_TRUE(ClientSession.Send(PeerId{}, NetChannelKind::UnreliableSequenced, std::span(&command, 1)));
        }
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
            SendCommand();
            ClientSession.Flush(Now);
        }
    }

    LoopbackNetwork Network;
    LoopbackTransport HostTransport{ Network };
    LoopbackTransport ClientTransport{ Network };
    NetSession HostSession{ HostTransport };
    NetSession ClientSession{ ClientTransport };
    double Now = 0.0;
    std::vector<std::vector<std::byte>> Received;
};
