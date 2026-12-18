#include <movement/LinkCrossingDecision.h>

namespace
{
    LinkCrossingEvent EventOf(LinkCrossingEventKind kind, const LinkCrossing& crossing,
                              CrossingRefusal refusal = CrossingRefusal::None)
    {
        return LinkCrossingEvent{ .Kind = kind, .Link = crossing.Link, .Entered = crossing.Entered, .Refusal = refusal };
    }

    // No crossing is under way, or its character is still in front of the aperture it entered.
    void DecideEntering(const LinkCrossing& crossing, const ApertureSight& seen, CrossingRefusal refusal,
                        CrossingDecision& decision)
    {
        LinkCrossing entered{ .Link = seen.End.Id, .Entered = seen.End.Side, .Phase = CrossingPhase::Overlapping };
        switch (seen.Contact)
        {
        case ApertureContact::Gone:
            decision.Record(EventOf(LinkCrossingEventKind::Abandoned, crossing));
            return;
        case ApertureContact::Apart:
            if (crossing.Phase == CrossingPhase::Overlapping)
                decision.Record(EventOf(LinkCrossingEventKind::BackedOut, crossing));
            return;
        case ApertureContact::Touching:
            entered.Refusal = crossing.Refusal;
            break;
        case ApertureContact::CentreBehind:
            entered.Refusal = refusal;
            decision.Record(EventOf(LinkCrossingEventKind::CentreBehind, entered, refusal));
            if (seen.InFloor)
                decision.Action = CrossingAction::PutOnRim;
            break;
        case ApertureContact::CentrePassed:
            if (seen.Arrival && refusal == CrossingRefusal::None)
            {
                entered.Phase = CrossingPhase::Committed;
                LinkCrossingEvent committed = EventOf(LinkCrossingEventKind::Committed, entered);
                committed.Destination = seen.Arrival->Zone;
                committed.Centre = seen.Arrival->Centre;
                decision.Record(committed);
                decision.Action = CrossingAction::GoThrough;
                decision.Next = entered;
                return;
            }
            entered.Refusal = refusal;
            break;
        }
        decision.Next = entered;
        if (CentreReachedPlane(seen.Contact) && refusal != CrossingRefusal::None)
        {
            decision.Action = CrossingAction::Hold;
            decision.Record(EventOf(LinkCrossingEventKind::Held, entered, refusal));
        }
        if (crossing.Phase == CrossingPhase::Clear)
            decision.Record(EventOf(LinkCrossingEventKind::OverlapBegan, entered, entered.Refusal));
    }

    // The character came through and has not cleared the exit, which is what `seen` shows.
    void DecideClearing(const LinkCrossing& crossing, const ApertureSight& seen, CrossingDecision& decision)
    {
        if (seen.Contact == ApertureContact::Gone)
            decision.Record(EventOf(LinkCrossingEventKind::Abandoned, crossing));
        else if (seen.Contact == ApertureContact::Apart)
            decision.Record(EventOf(LinkCrossingEventKind::Cleared, crossing));
        else
            decision.Next = crossing;
        if (seen.Contact == ApertureContact::CentreBehind)
        {
            decision.Action = CrossingAction::Hold;
            decision.Record(EventOf(LinkCrossingEventKind::Held, crossing, CrossingRefusal::ReverseBeforeClear));
        }
    }
}

CrossingDecision DecideLinkCrossing(const LinkCrossing& crossing, const ApertureSight& seen, CrossingRefusal refusal)
{
    CrossingDecision decision;
    if (crossing.Phase != CrossingPhase::Committed)
        DecideEntering(crossing, seen, refusal, decision);
    else if (CrossingIsAt(crossing, seen.End.Id, seen.End.Side) && seen.Contact != ApertureContact::CentrePassed)
        DecideClearing(crossing, seen, decision);
    else
    {
        // Straight back through the exit, or through another aperture before clearing it, is a crossing of its own.
        decision.Record(EventOf(LinkCrossingEventKind::Cleared, crossing));
        DecideEntering(LinkCrossing{}, seen, refusal, decision);
    }
    return decision;
}
