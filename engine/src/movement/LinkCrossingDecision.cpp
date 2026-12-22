#include <movement/LinkCrossingDecision.h>

#include <cassert>

namespace
{
    constexpr LinkCrossing CrossingEnded{};

    LinkCrossingEvent EventOf(LinkCrossingEventKind kind, const LinkCrossing& crossing,
                              CrossingRefusal refusal = CrossingRefusal::None)
    {
        return LinkCrossingEvent{ .Kind = kind, .Link = crossing.Link, .Entered = crossing.Entered, .Refusal = refusal };
    }

    CrossingAction KeepingOut(const ApertureSight& seen)
    {
        return seen.InFloor ? CrossingAction::PutOnRimElseHoldInFront : CrossingAction::HoldInFront;
    }

    void GoThrough(LinkCrossing entered, const ApertureSight& seen, CrossingDecision& decision)
    {
        assert(seen.Arrival && "an end still waiting for its other zone always refuses");
        entered.Phase = CrossingPhase::Committed;
        LinkCrossingEvent committed = EventOf(LinkCrossingEventKind::Committed, entered);
        committed.Destination = seen.Arrival->Zone;
        committed.Centre = seen.Arrival->Centre;
        decision.Record(committed);
        decision.Action = CrossingAction::GoThrough;
        decision.Next = entered;
    }

    // No crossing is under way, or its character is still in front of the aperture it entered.
    void DecideEntering(const LinkCrossing& crossing, const ApertureSight& seen, CrossingRefusal refusal,
                        CrossingDecision& decision)
    {
        LinkCrossing entered{ .Link = seen.Link, .Entered = seen.Side, .Phase = CrossingPhase::Overlapping };
        switch (seen.Contact)
        {
        case ApertureContact::Gone:
            decision.Record(EventOf(LinkCrossingEventKind::Abandoned, crossing));
            decision.Next = CrossingEnded;
            return;
        case ApertureContact::Apart:
            if (crossing.Phase == CrossingPhase::Overlapping)
                decision.Record(EventOf(LinkCrossingEventKind::BackedOut, crossing));
            decision.Next = CrossingEnded;
            return;
        case ApertureContact::Touching:
            entered.Refusal = crossing.Refusal;
            if (seen.CaughtByRim)
                decision.Action = CrossingAction::CatchOnRim;
            break;
        case ApertureContact::CentreBehind:
            entered.Refusal = refusal;
            decision.Record(EventOf(LinkCrossingEventKind::CentreBehind, entered, refusal));
            break;
        case ApertureContact::CentrePassed:
            if (refusal != CrossingRefusal::None)
            {
                entered.Refusal = refusal;
                break;
            }
            if (seen.CaughtByRim)
            {
                decision.Action = CrossingAction::CatchOnRim;
                break;
            }
            GoThrough(entered, seen, decision);
            return;
        }
        decision.Next = entered;
        if (CentreReachedPlane(seen.Contact) && refusal != CrossingRefusal::None)
        {
            decision.Action = KeepingOut(seen);
            decision.Record(EventOf(LinkCrossingEventKind::Held, entered, refusal));
        }
        else if (seen.Contact == ApertureContact::CentreBehind && seen.InFloor)
            decision.Action = CrossingAction::PutOnRimElseLeave;
        if (crossing.Phase == CrossingPhase::Clear)
            decision.Record(EventOf(LinkCrossingEventKind::OverlapBegan, entered, entered.Refusal));
    }

    // The character came through and has not cleared the exit, which is what `seen` shows.
    void DecideClearing(const LinkCrossing& crossing, const ApertureSight& seen, CrossingDecision& decision)
    {
        switch (seen.Contact)
        {
        case ApertureContact::Gone:
            decision.Record(EventOf(LinkCrossingEventKind::Abandoned, crossing));
            decision.Next = CrossingEnded;
            break;
        case ApertureContact::Apart:
            decision.Record(EventOf(LinkCrossingEventKind::Cleared, crossing));
            decision.Next = CrossingEnded;
            break;
        case ApertureContact::Touching:
            decision.Next = crossing;
            break;
        case ApertureContact::CentreBehind:
            decision.Next = crossing;
            decision.Action = KeepingOut(seen);
            decision.Record(EventOf(LinkCrossingEventKind::Held, crossing, CrossingRefusal::ReverseBeforeClear));
            break;
        case ApertureContact::CentrePassed:
            assert(false && "a centre that passed is a new crossing, not a clearing one");
            decision.Next = crossing;
            break;
        }
    }
}

bool ClearingItsExit(const LinkCrossing& crossing, const ApertureSight& seen)
{
    return crossing.Phase == CrossingPhase::Committed && CrossingIsAt(crossing, seen.Link, seen.Side)
        && seen.Contact != ApertureContact::CentrePassed;
}

CrossingDecision DecideLinkCrossing(const LinkCrossing& crossing, const ApertureSight& seen, CrossingRefusal refusal)
{
    CrossingDecision decision;
    if (ClearingItsExit(crossing, seen))
        DecideClearing(crossing, seen, decision);
    else if (crossing.Phase != CrossingPhase::Committed)
        DecideEntering(crossing, seen, refusal, decision);
    else
    {
        // Straight back through the exit, or through another aperture before clearing it, is a crossing of its own.
        decision.Record(EventOf(LinkCrossingEventKind::Cleared, crossing));
        DecideEntering(CrossingEnded, seen, refusal, decision);
    }
    // Being stood on the rim ends the fall at once. It lands a tick or more later and would be caught again until then.
    decision.Next.FellThrough = decision.Action != CrossingAction::CatchOnRim
        && (crossing.FellThrough || (decision.Action == CrossingAction::GoThrough && seen.InFloor));
    return decision;
}
