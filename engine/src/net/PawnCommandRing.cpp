#include <net/PawnCommandRing.h>

#include <math/geometry/3d/AimAngles.h>

#include <cassert>

void PawnCommandRing::Push(const PawnCommandTick& record)
{
    assert((Count == 0 || record.Tick > Newest) && "no tick is commanded twice, nor after a later one");
    if (Count == kDepth)
    {
        // The oldest goes, and the ring remembers losing it: a replay asked to
        // start from before this point cannot be honest about what it skipped.
        LostThrough = Records[Head].Tick;
        Records[Head] = record;
        Head = (Head + 1) % kDepth;
    }
    else
    {
        Records[(Head + Count) % kDepth] = record;
        ++Count;
    }
    Newest = record.Tick;
}

void PawnCommandRing::Clear()
{
    Head = 0;
    Count = 0;
    Newest = 0;
    LostThrough = 0;
}

void PawnCommandRing::DropThrough(std::uint64_t tick)
{
    while (Count > 0 && At(0).Tick <= tick)
    {
        Head = (Head + 1) % kDepth;
        --Count;
    }
}

const PawnCommandTick& PawnCommandRing::Recent(std::size_t index) const
{
    // Newest first, counting back from the end of the window.
    return At(Count - 1 - index);
}

NetCommandRecord WireRecordOf(const PawnCommandTick& tick)
{
    NetCommandRecord record;
    record.Tick = tick.Tick;
    record.Serial = tick.ConfirmedSerial;
    const AimAngles confirmed = AimBeforeTurn({ tick.Yaw, tick.Pitch }, tick.AimTurnSinceConfirmed);
    record.Yaw = confirmed.Yaw;
    record.Pitch = confirmed.Pitch;
    record.ActionCount = tick.ActionCount;
    for (std::uint8_t action = 0; action < record.ActionCount; ++action)
        record.Actions[action] = tick.Actions[action];
    record.Edges = tick.Edges;
    return record;
}
