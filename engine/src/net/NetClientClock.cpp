#include <net/NetClientClock.h>

#include <net/NetPlayerCommand.h>

#include <algorithm>
#include <cmath>

namespace
{
constexpr auto kCapacity = static_cast<std::int64_t>(NetPeerCommandBuffer::kCapacity);
constexpr auto kLeadWindow = static_cast<std::uint64_t>(NetPeerCommandBuffer::kLeadWindow);

std::int64_t Between(std::uint64_t later, std::uint64_t earlier)
{
    return static_cast<std::int64_t>(later) - static_cast<std::int64_t>(earlier);
}

// There is no tick before zero.
std::uint64_t Shifted(std::uint64_t tick, std::int64_t offset)
{
    return static_cast<std::uint64_t>(std::max<std::int64_t>(0, static_cast<std::int64_t>(tick) + offset));
}
} // namespace

void NetClientClock::Join(std::uint64_t authorityTick, std::uint64_t localTick, std::uint64_t roundTripMicroseconds,
                          double tickSeconds)
{
    const double roundTripTicks = std::ceil(static_cast<double>(roundTripMicroseconds) * 1.0e-6 / tickSeconds);
    Arrival = Between(authorityTick, localTick);
    Command = Arrival + static_cast<std::int64_t>(roundTripTicks) + WantedLead;
    NewestHeard = authorityTick;
    Joined = true;
}

void NetClientClock::Heard(std::uint64_t authorityTick, std::uint64_t localTick)
{
    NewestHeard = std::max(NewestHeard, authorityTick);
    const std::int64_t change = Between(authorityTick, localTick) - Arrival;
    Arrival += std::abs(change) > kArrivalSnapTicks ? change : std::clamp<std::int64_t>(change, -1, 1);
}

void NetClientClock::Steer(std::int64_t leastLead, std::uint64_t authorityTick, std::uint64_t localTick)
{
    if (authorityTick < ReportsCountFrom)
        return;
    const std::int64_t early = leastLead - WantedLead;
    SteeredPace = early < 0 ? 1.0 + kPaceChange : early > kLeadTolerance ? 1.0 - kPaceChange : 1.0;

    // A stall at either end. Names are skipped to catch up, as the authority has
    // run those ticks; to fall back, ticks wait, since none may be named twice.
    const bool isFarBehind = early < -kFarBehindTicks;
    const bool isPastKeeping = leastLead >= kCapacity;
    if (!isFarBehind && !isPastKeeping)
        return;
    if (isFarBehind)
        Command -= early;
    else
        HeldUntil = authorityTick + static_cast<std::uint64_t>(early);
    ReportsCountFrom = CommandTickAt(localTick) + kLeadWindow;
    SteeredPace = 1.0;
}

double NetClientClock::Pace() const
{
    return NewestHeard < HeldUntil ? 0.0 : SteeredPace;
}

std::uint64_t NetClientClock::ArrivingTickAt(std::uint64_t localTick) const
{
    return Shifted(localTick, Arrival);
}

std::uint64_t NetClientClock::CommandTickAt(std::uint64_t localTick) const
{
    return Shifted(localTick, Command);
}

void NetClientClock::Reset()
{
    const std::int64_t wanted = WantedLead;
    *this = NetClientClock{};
    WantedLead = wanted;
}
