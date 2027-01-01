#pragma once

#include <cstdint>

//=============================================================================
// NetClientClock
//
// What a client calls its ticks on the authority's clock. Two machines at the
// same fixed step count from their own start, so there are two answers:
//
//   the tick that arrives  the newest one the authority has told this machine
//                          about. What is shown of others is dated from it.
//   the tick commanded     the one the authority will run this machine's input
//                          on, ahead of that by the round trip and a little.
//
// A commanded tick is the local tick plus an offset that stays put, so the ticks
// this machine names count up one by one, none twice and none left out, and the
// authority runs each on the tick it names. What changes is how fast the local
// ticks go by: the authority reports how early the input comes
// (NetPeerCommandBuffer::LeastLead), and Pace runs this machine a little faster
// or slower until that is what is wanted (docs/plans/networking.md, section 7.3).
//
// Pure: every input is a parameter.
//=============================================================================
class NetClientClock
{
public:
    // How much faster or slower ticks go by while the lead is corrected. Too
    // little to see: a tick is made up in under a second.
    static constexpr double kPaceChange = 0.02;

    static constexpr std::int64_t kDefaultWantedLead = 1;

    // How far above the wanted lead is still left alone. The report looks back
    // over a second, so a correction goes on for that and a round trip after it
    // was enough, which at kPaceChange is under two ticks. Any narrower and the
    // clock would swing between too early and too late.
    static constexpr std::int64_t kLeadTolerance = 2;

    // Input this late is not made up a little at a time.
    static constexpr std::int64_t kFarBehindTicks = 8;

    // Another tick arriving than expected by more than this is a stall, not
    // jitter.
    static constexpr std::int64_t kArrivalSnapTicks = 8;

    // On admission. The authority named its tick half a round trip ago, and the
    // first command takes another half to reach it.
    void Join(std::uint64_t authorityTick, std::uint64_t localTick, std::uint64_t roundTripMicroseconds,
              double tickSeconds);
    [[nodiscard]] bool HasJoined() const { return Joined; }

    // Each snapshot, with the tick the authority had run when it sent it.
    void Heard(std::uint64_t authorityTick, std::uint64_t localTick);

    // Each snapshot that says how early this machine's input has been.
    void Steer(std::int64_t leastLead, std::uint64_t authorityTick, std::uint64_t localTick);

    // How early the worst of the input should be. The authority's to set.
    void SetWantedLead(std::int64_t ticks) { WantedLead = ticks; }
    [[nodiscard]] std::int64_t GetWantedLead() const { return WantedLead; }

    // How fast this machine's fixed ticks should go by, as a share of real time.
    [[nodiscard]] double Pace() const;

    [[nodiscard]] std::uint64_t ArrivingTickAt(std::uint64_t localTick) const;
    [[nodiscard]] std::uint64_t CommandTickAt(std::uint64_t localTick) const;
    // The same as numbers to add to a local tick.
    [[nodiscard]] std::int64_t ArrivalOffset() const { return Arrival; }
    [[nodiscard]] std::int64_t CommandOffset() const { return Command; }

    // With the session. The wanted lead is a setting and stays.
    void Reset();

private:
    std::int64_t WantedLead = kDefaultWantedLead;
    std::int64_t Arrival = 0;
    std::int64_t Command = 0;
    double SteeredPace = 1.0;
    std::uint64_t NewestHeard = 0;
    // Ticks stand still until the authority has got this far.
    std::uint64_t HeldUntil = 0;
    // Until the authority has run this tick, what it reports is still partly
    // about input from before the offset last moved.
    std::uint64_t ReportsCountFrom = 0;
    bool Joined = false;
};
