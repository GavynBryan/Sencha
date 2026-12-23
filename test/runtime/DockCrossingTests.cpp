#include <gtest/gtest.h>

#include <zone/DockCrossing.h>
#include <zone/WorldConnectionComponents.h>

#include "ZoneDockFixture.h"

namespace
{

constexpr ZoneId ZoneA{ 0xa1 };
constexpr ZoneId ZoneB{ 0xa2 };
constexpr DockId Dock{ 0xd1 };

WorldPartitionIndex CrossingIndex(Vec3d normal = Vec3d{ 1, 0, 0 },
                                  Vec3d right = Vec3d{ 0, 0, 1 },
                                  Vec3d up = Vec3d{ 0, 1, 0 },
                                  uint32_t directions = DockDirectionBoth)
{
    DockEndpoint a{
        .Id = Dock,
        .OwnerZone = ZoneA,
        .OtherZone = ZoneB,
        .Side = DockSide::A,
        .Frame = ApertureFrame{ .Origin = {}, .Normal = normal, .Right = right,
                                .Up = up, .HalfExtents = { 2, 3 } },
        .Directions = directions,
    };
    DockEndpoint b = a;
    b.OwnerZone = ZoneB;
    b.OtherZone = ZoneA;
    b.Side = DockSide::B;
    b.Frame.Normal = -normal;
    b.Frame.Right = -right;

    WorldPartitionManifest manifest;
    ZoneHeader zoneA;
    zoneA.Id = ZoneA;
    zoneA.Docks.push_back(a);
    ZoneHeader zoneB;
    zoneB.Id = ZoneB;
    zoneB.Docks.push_back(b);
    manifest.Zones = { zoneA, zoneB };
    return WorldPartitionIndex::Build(manifest);
}

// The focus's use of the kernel: the zone a sweep reaches becomes the next
// sweep's zone.
DockTraversalResult Sweep(ZoneId& zone, ZoneTraversalState& state,
                          const WorldPartitionIndex& index, Vec3d position,
                          DockCrossingOptions options = {})
{
    const DockTraversalResult result = AdvanceZoneTraversal(zone, state, index, position, options);
    zone = ZoneReached(zone, result);
    return result;
}

} // namespace

TEST(DockCrossing, SweptCrossingHandlesFastMovement)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -20, 0, 0 } };

    const auto crossing = Sweep(zone, state, index, Vec3d{ 20, 0, 0 });

    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.Dock, Dock);
    EXPECT_EQ(crossing.From, ZoneA);
    EXPECT_EQ(crossing.To, ZoneB);
    EXPECT_EQ(zone, ZoneB);
    EXPECT_NEAR(crossing.CrossingPoint.X, 0.0f, 1e-5f);
}

// The dock plane passes through the origin, so a default position read as the
// previous sample would turn this first sample into a crossing.
TEST(DockCrossing, FirstSampleRecordsWithoutSweeping)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state;

    EXPECT_EQ(Sweep(zone, state, index, Vec3d{ 2, 0, 0 }).Status,
              DockTraversalStatus::None);
    EXPECT_EQ(zone, ZoneA);
    EXPECT_EQ(state.From, Vec3d(2, 0, 0));
}

TEST(DockCrossing, SampleLandingOnPlaneCrossesOnNextOutwardSample)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    EXPECT_EQ(Sweep(zone, state, index, Vec3d{ 0, 0, 0 }).Status,
              DockTraversalStatus::None);
    const DockTraversalResult crossing = Sweep(
        zone, state, index, Vec3d{ 1, 0, 0 });
    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.CrossingPoint, Vec3d::Zero());
}

TEST(DockCrossing, BoundedPlaneRejectsCrossingOutsideSurface)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -2, 0, 10 } };

    EXPECT_EQ(Sweep(zone, state, index, Vec3d{ 2, 0, 10 }).Status,
              DockTraversalStatus::None);
    EXPECT_EQ(zone, ZoneA);
}

TEST(DockCrossing, DirectionFlagsRejectReverseOnlyEndpoint)
{
    const WorldPartitionIndex index = CrossingIndex(
        Vec3d{ 1, 0, 0 }, Vec3d{ 0, 0, 1 }, Vec3d{ 0, 1, 0 }, DockDirectionBToA);
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -2, 0, 0 } };

    EXPECT_EQ(Sweep(zone, state, index, Vec3d{ 2, 0, 0 }).Status,
              DockTraversalStatus::None);
}

TEST(DockCrossing, LateDestinationReturnsClampAndRetriesFromSafeSourcePosition)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -2, 0, 0 } };
    const DockCrossingOptions blocked{ .RequireResidentDestination = true };

    const DockTraversalResult late = Sweep(
        zone, state, index, Vec3d{ 2, 0, 0 }, blocked);
    EXPECT_EQ(late.Status, DockTraversalStatus::BlockedDestinationNotReady);
    EXPECT_EQ(zone, ZoneA);
    EXPECT_LT(late.SafeSourcePosition.X, 0.0f);
    EXPECT_EQ(state.From, late.SafeSourcePosition);

    const ZoneId resident[] = { ZoneB };
    const DockCrossingOptions ready{
        .ResidentPhysicsZones = resident,
        .RequireResidentDestination = true,
    };
    const auto crossing = Sweep(zone, state, index, Vec3d{ 2, 0, 0 }, ready);
    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.To, ZoneB);
}

TEST(DockCrossing, GatePhysicsControlsPassageWithoutChangingTopology)
{
    const WorldPartitionIndex index = CrossingIndex();
    const DockGateBinding binding{ Dock };
    const ZoneId resident[] = { ZoneB };
    const DockCrossingOptions ready{
        .ResidentPhysicsZones = resident,
        .RequireResidentDestination = true,
    };
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const bool doorClosed = true;
    const Vec3d blockedPosition = doorClosed ? Vec3d{ -0.1f, 0, 0 }
                                             : Vec3d{ 1, 0, 0 };
    EXPECT_EQ(Sweep(zone, state, index, blockedPosition, ready).Status,
              DockTraversalStatus::None);
    EXPECT_EQ(zone, ZoneA);
    EXPECT_EQ(binding.Id, index.DocksFrom(ZoneA).front().Id);

    const auto crossing = Sweep(zone, state, index, Vec3d{ 1, 0, 0 }, ready);
    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.To, ZoneB);
    EXPECT_EQ(binding.Id, crossing.Dock);
}

TEST(DockCrossing, HorizontalDockUsesItsAuthoredBasis)
{
    const WorldPartitionIndex index = CrossingIndex(
        Vec3d{ 0, 1, 0 }, Vec3d{ 1, 0, 0 }, Vec3d{ 0, 0, 1 });
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ 0, -2, 0 } };

    const auto crossing = Sweep(zone, state, index, Vec3d{ 0, 2, 0 });
    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.To, ZoneB);
}

TEST(DockCrossing, DiagonalDockUsesItsAuthoredBasis)
{
    constexpr float diagonal = 0.70710678f;
    const Vec3d normal{ diagonal, 0, diagonal };
    const WorldPartitionIndex index = CrossingIndex(
        normal, Vec3d{ diagonal, 0, -diagonal }, Vec3d{ 0, 1, 0 });
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = -normal * 2.0f };

    const auto crossing = Sweep(zone, state, index, normal * 2.0f);
    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.To, ZoneB);
}

TEST(DockCrossing, FixedPlaneHysteresisSuppressesThresholdJitter)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };
    ASSERT_EQ(Sweep(zone, state, index, Vec3d{ 1, 0, 0 }).Status,
              DockTraversalStatus::Crossed);

    EXPECT_EQ(Sweep(zone, state, index, Vec3d{ -0.01f, 0, 0 }).Status,
              DockTraversalStatus::None);
    EXPECT_EQ(zone, ZoneB);
    EXPECT_EQ(state.Suppressed, Dock);
}

TEST(DockCrossing, ClearingPlaneHysteresisAllowsReversal)
{
    const WorldPartitionIndex index = CrossingIndex();
    ZoneId zone = ZoneA;
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };
    ASSERT_EQ(Sweep(zone, state, index, Vec3d{ 1, 0, 0 }).Status,
              DockTraversalStatus::Crossed);

    EXPECT_EQ(Sweep(zone, state, index, Vec3d{ 10, 0, 0 }).Status,
              DockTraversalStatus::None);
    EXPECT_FALSE(state.Suppressed.IsValid());

    const auto crossing = Sweep(zone, state, index, Vec3d{ -1, 0, 0 });
    ASSERT_EQ(crossing.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(crossing.From, ZoneB);
    EXPECT_EQ(crossing.To, ZoneA);
}

namespace
{

// Zones 1..count in a line along +X, one dock every `spacing` metres from x = 0.
WorldPartitionIndex LineIndex(int count, float spacing)
{
    WorldPartitionManifest manifest;
    for (int zone = 1; zone <= count; ++zone)
    {
        ZoneHeader header;
        header.Id = ZoneId{ static_cast<std::uint64_t>(zone) };
        manifest.Zones.push_back(header);
    }
    for (int zone = 1; zone < count; ++zone)
        AddFixtureDockPair(manifest, 0x100 + zone, ZoneId{ static_cast<std::uint64_t>(zone) },
                           ZoneId{ static_cast<std::uint64_t>(zone + 1) },
                           Vec3d{ spacing * static_cast<float>(zone - 1), 0, 0 });
    return WorldPartitionIndex::Build(manifest);
}

} // namespace

TEST(DockCrossing, OneSweepCrossesTwoDocksAndEndsInTheSecondZoneBeyond)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const DockTraversalResult result = AdvanceZoneTraversal(ZoneId{ 1 }, state, index, Vec3d{ 5, 0, 0 });

    ASSERT_EQ(result.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(result.Crossings, 2u);
    EXPECT_EQ(result.From, ZoneId{ 2 }) << "From is the zone last left";
    EXPECT_EQ(result.To, ZoneId{ 3 });
    EXPECT_EQ(result.Dock, DockId{ 0x102 });
    EXPECT_FALSE(result.CapReached);
    EXPECT_EQ(state.Suppressed, DockId{ 0x102 });
    EXPECT_EQ(state.From, (Vec3d{ 5, 0, 0 }));
}

TEST(DockCrossing, ASweepPastTheCapStopsInTheLastZoneItReachedAndSaysSo)
{
    const WorldPartitionIndex index = LineIndex(7, 1.0f);
    ZoneTraversalState state{ .From = Vec3d{ -0.5f, 0, 0 } };

    const DockTraversalResult result = AdvanceZoneTraversal(ZoneId{ 1 }, state, index, Vec3d{ 5.5f, 0, 0 });

    ASSERT_EQ(result.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(result.Crossings, kMaxDockCrossingsPerSweep);
    EXPECT_TRUE(result.CapReached);
    EXPECT_EQ(ZoneReached(ZoneId{ 1 }, result), ZoneId{ 1 + kMaxDockCrossingsPerSweep });
}

TEST(DockCrossing, AnUnreadySecondZoneHoldsTheSweepInTheFirstZoneItEntered)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    const ZoneId resident[] = { ZoneId{ 2 } };
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const DockTraversalResult result = AdvanceZoneTraversal(
        ZoneId{ 1 }, state, index, Vec3d{ 5, 0, 0 },
        { .ResidentPhysicsZones = resident, .RequireResidentDestination = true });

    ASSERT_EQ(result.Status, DockTraversalStatus::BlockedDestinationNotReady);
    EXPECT_EQ(result.Crossings, 1u);
    EXPECT_EQ(ZoneReached(ZoneId{ 1 }, result), ZoneId{ 2 });
    EXPECT_EQ(result.To, ZoneId{ 3 });
    EXPECT_LT(result.SafeSourcePosition.X, 4.0f);
    EXPECT_GT(result.SafeSourcePosition.X, 0.0f);
    EXPECT_EQ(state.From, result.SafeSourcePosition);
}

TEST(DockCrossing, OneCrossingAllowedStopsAtTheFirstDock)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const DockTraversalResult result =
        AdvanceZoneTraversal(ZoneId{ 1 }, state, index, Vec3d{ 5, 0, 0 }, { .MaxCrossings = 1 });

    EXPECT_EQ(result.Crossings, 1u);
    EXPECT_EQ(result.To, ZoneId{ 2 });
    EXPECT_EQ(result.Dock, DockId{ 0x101 });
    EXPECT_LT(result.SafeSourcePosition.X, 0.0f);
}

TEST(DockCrossing, PlaneTestsCountTheDocksOfEveryZoneSwept)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    ZoneTraversalState still{ .From = Vec3d{ -1, 0, 0 } };
    EXPECT_EQ(AdvanceZoneTraversal(ZoneId{ 1 }, still, index, Vec3d{ -0.5f, 0, 0 }).PlaneTests, 1u);

    ZoneTraversalState through{ .From = Vec3d{ -1, 0, 0 } };
    EXPECT_EQ(AdvanceZoneTraversal(ZoneId{ 1 }, through, index, Vec3d{ 5, 0, 0 }).PlaneTests, 1u + 2u + 1u);
}

namespace
{

struct StubAdmission
{
    DockId Refuses{};
    // The zone past each dock is stored in once crossed, unless it is the one named here.
    ZoneId StaysStoredIn{};
};

CrossingAdmission Admit(const void* context, const DockEndpoint& dock)
{
    const StubAdmission& stub = *static_cast<const StubAdmission*>(context);
    if (dock.Id == stub.Refuses)
        return CrossingAdmission{ .Refusal = CrossingRefusal::DestinationNoLogic };
    return CrossingAdmission{ .Transfer = dock.OtherZone == stub.StaysStoredIn ? std::nullopt
                                                                              : std::optional(dock.OtherZone) };
}

} // namespace

TEST(DockCrossing, ASweepNamesTheTransferOfTheLastDockItCrossed)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    const StubAdmission stub{};
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const DockTraversalResult result = AdvanceZoneTraversal(
        ZoneId{ 1 }, state, index, Vec3d{ 5, 0, 0 }, { .Admit = &Admit, .AdmitContext = &stub });

    ASSERT_EQ(result.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(result.Transfer, std::optional(ZoneId{ 3 }));
}

TEST(DockCrossing, ASweepRefusedAtASecondDockStillNamesTheTransferToTheZoneItReached)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    const StubAdmission stub{ .Refuses = DockId{ 0x102 } };
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const DockTraversalResult result = AdvanceZoneTraversal(
        ZoneId{ 1 }, state, index, Vec3d{ 5, 0, 0 }, { .Admit = &Admit, .AdmitContext = &stub });

    EXPECT_EQ(result.Refusal, CrossingRefusal::DestinationNoLogic);
    EXPECT_EQ(ZoneReached(ZoneId{ 1 }, result), ZoneId{ 2 });
    EXPECT_EQ(result.Transfer, std::optional(ZoneId{ 2 }));
}

TEST(DockCrossing, ASweepThatEndsWhereTheAdmissionKeepsItStoredNamesNoTransfer)
{
    const WorldPartitionIndex index = LineIndex(3, 4.0f);
    const StubAdmission stub{ .StaysStoredIn = ZoneId{ 3 } };
    ZoneTraversalState state{ .From = Vec3d{ -1, 0, 0 } };

    const DockTraversalResult result = AdvanceZoneTraversal(
        ZoneId{ 1 }, state, index, Vec3d{ 5, 0, 0 }, { .Admit = &Admit, .AdmitContext = &stub });

    ASSERT_EQ(result.Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(ZoneReached(ZoneId{ 1 }, result), ZoneId{ 3 });
    EXPECT_FALSE(result.Transfer.has_value());
}

// What it is held back by reaches as far along the dock's normal as the capsule does the way it stands.
TEST(DockCrossing, ACapsuleHeldBackStandsClearOfTheDockAlongItsOwnUp)
{
    const WorldPartitionIndex index = CrossingIndex();
    const auto clearedBy = [&](const Vec3d& up) {
        ZoneId zone = ZoneA;
        ZoneTraversalState state{ .From = Vec3d{ -2, 0, 0 } };
        const DockTraversalResult held =
            Sweep(zone, state, index, Vec3d{ 2, 0, 0 },
                  DockCrossingOptions{ .CapsuleRadius = 0.3f, .CapsuleHalfHeight = 0.6f, .CapsuleUp = up,
                                       .RequireResidentDestination = true });
        EXPECT_EQ(held.Status, DockTraversalStatus::BlockedDestinationNotReady);
        return -held.SafeSourcePosition.X;
    };
    const float upright = clearedBy(Vec3d::Up());
    EXPECT_NEAR(clearedBy(Vec3d{ 1, 0, 0 }) - upright, 0.6f, 1.0e-5f) << "standing on the wall beside the dock";
    EXPECT_FLOAT_EQ(clearedBy(Vec3d{ 0, 0, -1 }), upright) << "standing on a wall square to it";
}
