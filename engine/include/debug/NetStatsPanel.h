#pragma once

#include <debug/IDebugPanel.h>

#include <memory>

class ClientPrediction;
class ReplicationInterpolation;
class ReplicationRuntime;
class ConsoleRegistry;
class NetSession;
class NetStats;
class NetClientClock;
class PeerCommandRuntime;

//=============================================================================
// NetStatsPanel
//
// Debug-overlay window over a live session: role and identity, traffic rates by
// payload kind, and one row per peer with the round trip, the strike count, and
// how its input is arriving: how early at worst, how many ticks had none, and
// how much came too late to run.
//
// Holds the session slot rather than the session, because a session comes and
// goes underneath a panel that is registered once for the process. Draws a line
// saying so when there is none, which is the normal state for a single-player
// game and not a fault worth hiding.
//=============================================================================
class NetStatsPanel : public IDebugPanel
{
public:
    NetStatsPanel(const std::unique_ptr<NetSession>& session,
                  const NetStats& traffic,
                  const NetClientClock& clock,
                  const ClientPrediction& prediction,
                  const ReplicationInterpolation& interpolation,
                  const ReplicationRuntime& replication,
                  PeerCommandRuntime& commands,
                  ConsoleRegistry& console);

    DebugWindowDesc Describe() const override;
    void DrawContents() override;

private:
    const std::unique_ptr<NetSession>& Session;
    const NetStats& Traffic;
    const NetClientClock& Clock;
    const ClientPrediction& Prediction;
    const ReplicationInterpolation& Interpolation;
    const ReplicationRuntime& Replication;
    PeerCommandRuntime& Commands;
    ConsoleRegistry& Console;
};
