// What one sweep does to a character's crossing, decided with no World:
// docs/zone/links.md, "State".

#include <movement/LinkCrossingDecision.h>

#include <gtest/gtest.h>

#include <string_view>
#include <vector>

namespace
{
    using enum ApertureContact;
    using enum CrossingRefusal;
    using Event = LinkCrossingEventKind;

    constexpr LinkId kDoor{ 0xe1 };
    constexpr LinkId kWindow{ 0xe2 };
    constexpr ZoneId kHall{ 0x82 };
    const Vec3d kLanding{ 39.5f, 1.0f, 0.25f };

    LinkCrossing Overlapping(LinkId link, DockSide side, CrossingRefusal refusal = None)
    {
        return { .Link = link, .Entered = side, .Phase = CrossingPhase::Overlapping, .Refusal = refusal };
    }

    LinkCrossing Committed(LinkId link, DockSide side)
    {
        return { .Link = link, .Entered = side, .Phase = CrossingPhase::Committed };
    }

    ApertureSight Sight(LinkId link, DockSide side, ApertureContact contact)
    {
        ApertureSight seen{ .Link = link, .Side = side, .Contact = contact };
        if (contact == CentrePassed)
            seen.Arrival = ArrivalPlace{ .Zone = kHall, .Centre = kLanding };
        return seen;
    }

    ApertureSight InFloor(ApertureSight seen)
    {
        seen.InFloor = true;
        return seen;
    }

    ApertureSight CanCatchOnRim(ApertureSight seen)
    {
        seen.InFloor = true;
        seen.CanCatchOnRim = true;
        return seen;
    }

    LinkCrossing Falling(LinkCrossing crossing)
    {
        crossing.FellThrough = true;
        return crossing;
    }

    // The resident end of a link whose other zone is not.
    ApertureSight Waiting(ApertureSight seen)
    {
        seen.Arrival.reset();
        return seen;
    }

    struct Told
    {
        Event Kind;
        LinkCrossing Of;
        CrossingRefusal Why = None;
    };

    struct Case
    {
        std::string_view Name;
        LinkCrossing Crossing;
        ApertureSight Seen;
        CrossingRefusal Refusal;
        LinkCrossing Next;
        CrossingAction Action;
        std::vector<Told> Events;
    };

    const LinkCrossing kClear{};
    constexpr DockSide A = DockSide::A;
    constexpr DockSide B = DockSide::B;
    const LinkCrossing kAtDoor = Overlapping(kDoor, A);
    // Came in at the door's side A, so it clears side B.
    const LinkCrossing kThroughDoor = Committed(kDoor, A);

    void ExpectDecided(const Case& row)
    {
        SCOPED_TRACE(row.Name);
        const CrossingDecision decided = DecideLinkCrossing(row.Crossing, row.Seen, row.Refusal);
        EXPECT_EQ(decided.Next, row.Next);
        EXPECT_EQ(decided.Action, row.Action);
        ASSERT_EQ(decided.Events().size(), row.Events.size());
        for (std::size_t index = 0; index < row.Events.size(); ++index)
        {
            const LinkCrossingEvent& event = decided.Events()[index];
            const Told& told = row.Events[index];
            EXPECT_EQ(event.Kind, told.Kind) << index;
            EXPECT_EQ(event.Link, told.Of.Link) << index;
            EXPECT_EQ(event.Entered, told.Of.Entered) << index;
            EXPECT_EQ(event.Refusal, told.Why) << index;
            const bool commits = told.Kind == Event::Committed;
            EXPECT_EQ(event.Destination, commits ? kHall : ZoneId{}) << index;
            EXPECT_EQ(event.Centre, commits ? kLanding : Vec3d::Zero()) << index;
        }
    }
}

TEST(LinkCrossingDecision, WithNoCrossingUnderWay)
{
    const LinkCrossing refused = Overlapping(kDoor, A, Direction);
    const LinkCrossing blocked = Overlapping(kDoor, A, RelocationRefused);
    const Case rows[] = {
        { "nothing near", kClear, {}, None, kClear, CrossingAction::None, {} },
        { "reaches the plane", kClear, Sight(kDoor, A, Touching), None, kAtDoor, CrossingAction::None,
          { { Event::OverlapBegan, kAtDoor } } },
        { "passes", kClear, Sight(kDoor, A, CentrePassed), None, kThroughDoor, CrossingAction::GoThrough,
          { { Event::Committed, kThroughDoor } } },
        { "passes, by the other side", kClear, Sight(kDoor, B, CentrePassed), None, Committed(kDoor, B),
          CrossingAction::GoThrough, { { Event::Committed, Committed(kDoor, B) } } },
        { "passes, refused", kClear, Sight(kDoor, A, CentrePassed), Direction, refused, CrossingAction::HoldInFront,
          { { Event::Held, refused, Direction }, { Event::OverlapBegan, refused, Direction } } },
        { "passes, the relocation refused", kClear, Sight(kDoor, A, CentrePassed), RelocationRefused, blocked,
          CrossingAction::HoldInFront,
          { { Event::Held, blocked, RelocationRefused }, { Event::OverlapBegan, blocked, RelocationRefused } } },
        { "passes where the link still waits", kClear, Waiting(Sight(kDoor, A, CentrePassed)), DestinationNotResident,
          Overlapping(kDoor, A, DestinationNotResident), CrossingAction::HoldInFront,
          { { Event::Held, kAtDoor, DestinationNotResident },
            { Event::OverlapBegan, kAtDoor, DestinationNotResident } } },
        { "behind, by the rim band", kClear, Sight(kDoor, A, CentreBehind), None, kAtDoor, CrossingAction::None,
          { { Event::CentreBehind, kAtDoor }, { Event::OverlapBegan, kAtDoor } } },
        { "behind, refused", kClear, Sight(kDoor, A, CentreBehind), Direction, refused, CrossingAction::HoldInFront,
          { { Event::CentreBehind, refused, Direction },
            { Event::Held, refused, Direction },
            { Event::OverlapBegan, refused, Direction } } },
        { "behind, in a floor", kClear, InFloor(Sight(kDoor, A, CentreBehind)), None, kAtDoor,
          CrossingAction::PutOnRimElseLeave, { { Event::CentreBehind, kAtDoor }, { Event::OverlapBegan, kAtDoor } } },
    };
    for (const Case& row : rows)
        ExpectDecided(row);
}

TEST(LinkCrossingDecision, InFrontOfTheApertureItEntered)
{
    const LinkCrossing refused = Overlapping(kDoor, A, DestinationNoLogic);
    const Case rows[] = {
        { "backs out", kAtDoor, Sight(kDoor, A, Apart), None, kClear, CrossingAction::None,
          { { Event::BackedOut, kAtDoor } } },
        { "backs out, held before", refused, Sight(kDoor, A, Apart), None, kClear, CrossingAction::None,
          { { Event::BackedOut, kAtDoor } } },
        { "stays", kAtDoor, Sight(kDoor, A, Touching), None, kAtDoor, CrossingAction::None, {} },
        { "steps back from a plane that held it", refused, Sight(kDoor, A, Touching), None, refused,
          CrossingAction::None, {} },
        { "passes", kAtDoor, Sight(kDoor, A, CentrePassed), None, kThroughDoor, CrossingAction::GoThrough,
          { { Event::Committed, kThroughDoor } } },
        { "passes once the refusal lifts", refused, Sight(kDoor, A, CentrePassed), None, kThroughDoor,
          CrossingAction::GoThrough, { { Event::Committed, kThroughDoor } } },
        { "passes, refused", kAtDoor, Sight(kDoor, A, CentrePassed), DestinationNoLogic, refused,
          CrossingAction::HoldInFront, { { Event::Held, refused, DestinationNoLogic } } },
        { "passes again under the refusal a client keeps", refused, Sight(kDoor, A, CentrePassed), refused.Refusal,
          refused, CrossingAction::HoldInFront, { { Event::Held, refused, DestinationNoLogic } } },
        { "passes, the relocation refused", kAtDoor, Sight(kDoor, A, CentrePassed), RelocationRefused,
          Overlapping(kDoor, A, RelocationRefused), CrossingAction::HoldInFront,
          { { Event::Held, kAtDoor, RelocationRefused } } },
        { "refused in a floor", kAtDoor, InFloor(Sight(kDoor, A, CentrePassed)), DestinationNoLogic, refused,
          CrossingAction::PutOnRimElseHoldInFront, { { Event::Held, refused, DestinationNoLogic } } },
        { "behind", refused, Sight(kDoor, A, CentreBehind), None, kAtDoor, CrossingAction::None,
          { { Event::CentreBehind, kAtDoor } } },
        { "behind, refused", kAtDoor, Sight(kDoor, A, CentreBehind), DestinationNoLogic, refused,
          CrossingAction::HoldInFront,
          { { Event::CentreBehind, refused, DestinationNoLogic }, { Event::Held, refused, DestinationNoLogic } } },
        { "behind, in a floor", kAtDoor, InFloor(Sight(kDoor, A, CentreBehind)), None, kAtDoor,
          CrossingAction::PutOnRimElseLeave, { { Event::CentreBehind, kAtDoor } } },
        { "behind and refused in a floor", kAtDoor, InFloor(Sight(kDoor, A, CentreBehind)), DestinationNoLogic, refused,
          CrossingAction::PutOnRimElseHoldInFront,
          { { Event::CentreBehind, refused, DestinationNoLogic }, { Event::Held, refused, DestinationNoLogic } } },
        { "its link goes", refused, Sight(kDoor, A, Gone), None, kClear, CrossingAction::None,
          { { Event::Abandoned, kAtDoor } } },
    };
    for (const Case& row : rows)
        ExpectDecided(row);
}

TEST(LinkCrossingDecision, ClearingTheExitItCameOutOf)
{
    const Case rows[] = {
        { "clears it", kThroughDoor, Sight(kDoor, B, Apart), None, kClear, CrossingAction::None,
          { { Event::Cleared, kThroughDoor } } },
        { "still reaches it", kThroughDoor, Sight(kDoor, B, Touching), None, kThroughDoor, CrossingAction::None, {} },
        { "back behind it outside the rectangle", kThroughDoor, Sight(kDoor, B, CentreBehind), None, kThroughDoor,
          CrossingAction::HoldInFront, { { Event::Held, kThroughDoor, ReverseBeforeClear } } },
        { "back behind it, whatever the link allows", kThroughDoor, InFloor(Sight(kDoor, B, CentreBehind)), Direction,
          kThroughDoor, CrossingAction::PutOnRimElseHoldInFront,
          { { Event::Held, kThroughDoor, ReverseBeforeClear } } },
        { "its link goes", kThroughDoor, Sight(kDoor, B, Gone), None, kClear, CrossingAction::None,
          { { Event::Abandoned, kThroughDoor } } },
        { "straight back through it", kThroughDoor, Sight(kDoor, B, CentrePassed), None, Committed(kDoor, B),
          CrossingAction::GoThrough, { { Event::Cleared, kThroughDoor }, { Event::Committed, Committed(kDoor, B) } } },
        { "straight back, refused", kThroughDoor, Sight(kDoor, B, CentrePassed), Direction,
          Overlapping(kDoor, B, Direction), CrossingAction::HoldInFront,
          { { Event::Cleared, kThroughDoor },
            { Event::Held, Overlapping(kDoor, B), Direction },
            { Event::OverlapBegan, Overlapping(kDoor, B), Direction } } },
        { "through another aperture", kThroughDoor, Sight(kWindow, A, CentrePassed), None, Committed(kWindow, A),
          CrossingAction::GoThrough,
          { { Event::Cleared, kThroughDoor }, { Event::Committed, Committed(kWindow, A) } } },
        { "behind another aperture, refused", kThroughDoor, Sight(kWindow, A, CentreBehind), Direction,
          Overlapping(kWindow, A, Direction), CrossingAction::HoldInFront,
          { { Event::Cleared, kThroughDoor },
            { Event::CentreBehind, Overlapping(kWindow, A), Direction },
            { Event::Held, Overlapping(kWindow, A), Direction },
            { Event::OverlapBegan, Overlapping(kWindow, A), Direction } } },
        { "through the side it entered", kThroughDoor, Sight(kDoor, A, CentrePassed), None, kThroughDoor,
          CrossingAction::GoThrough, { { Event::Cleared, kThroughDoor }, { Event::Committed, kThroughDoor } } },
    };
    for (const Case& row : rows)
        ExpectDecided(row);
}

TEST(LinkCrossingDecision, AFallThroughAFloorIsRememberedWhateverIsMetNext)
{
    const LinkCrossing fell = Falling(kThroughDoor);
    const Case rows[] = {
        { "through a floor", kClear, InFloor(Sight(kDoor, A, CentrePassed)), None, fell, CrossingAction::GoThrough,
          { { Event::Committed, kThroughDoor } } },
        { "clears the exit", fell, Sight(kDoor, B, Apart), None, Falling(kClear), CrossingAction::None,
          { { Event::Cleared, kThroughDoor } } },
        { "through a wall", fell, Sight(kWindow, A, CentrePassed), None, Falling(Committed(kWindow, A)),
          CrossingAction::GoThrough,
          { { Event::Cleared, kThroughDoor }, { Event::Committed, Committed(kWindow, A) } } },
        { "refused", fell, Sight(kWindow, A, CentrePassed), Direction, Falling(Overlapping(kWindow, A, Direction)),
          CrossingAction::HoldInFront,
          { { Event::Cleared, kThroughDoor },
            { Event::Held, Overlapping(kWindow, A), Direction },
            { Event::OverlapBegan, Overlapping(kWindow, A), Direction } } },
    };
    for (const Case& row : rows)
        ExpectDecided(row);
}

TEST(LinkCrossingDecision, TheRimCatchesOneThatWouldHaveGoneThrough)
{
    const LinkCrossing blocked = Overlapping(kDoor, A, Direction);
    const Case rows[] = {
        { "caught by the foot", Falling(kClear), CanCatchOnRim(Sight(kDoor, A, Touching)), None, Falling(kAtDoor),
          CrossingAction::CatchOnRim, { { Event::OverlapBegan, kAtDoor } } },
        { "caught", Falling(kClear), CanCatchOnRim(Sight(kDoor, A, CentrePassed)), None, Falling(kAtDoor),
          CrossingAction::CatchOnRim, { { Event::OverlapBegan, kAtDoor } } },
        { "caught as it clears the exit over it", Falling(kThroughDoor),
          CanCatchOnRim(Sight(kWindow, A, CentrePassed)), None, Falling(Overlapping(kWindow, A)),
          CrossingAction::CatchOnRim,
          { { Event::Cleared, kThroughDoor }, { Event::OverlapBegan, Overlapping(kWindow, A) } } },
        { "refused all the same", Falling(kClear), CanCatchOnRim(Sight(kDoor, A, CentrePassed)), Direction,
          Falling(blocked), CrossingAction::PutOnRimElseHoldInFront,
          { { Event::Held, blocked, Direction }, { Event::OverlapBegan, blocked, Direction } } },
    };
    for (const Case& row : rows)
        ExpectDecided(row);
}

TEST(LinkCrossingDecision, AnotherApertureReachedFirstEndsTheOneItOnlyTouches)
{
    const Case rows[] = {
        { "goes through it", kAtDoor, Sight(kWindow, A, CentrePassed), None, Committed(kWindow, A),
          CrossingAction::GoThrough,
          { { Event::BackedOut, kAtDoor }, { Event::Committed, Committed(kWindow, A) } } },
        { "touches it once clear", kAtDoor, Sight(kWindow, A, Touching), None, Overlapping(kWindow, A),
          CrossingAction::None,
          { { Event::BackedOut, kAtDoor }, { Event::OverlapBegan, Overlapping(kWindow, A) } } },
    };
    for (const Case& row : rows)
        ExpectDecided(row);
}
