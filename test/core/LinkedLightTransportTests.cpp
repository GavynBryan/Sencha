#include <gtest/gtest.h>

#ifdef SENCHA_ENABLE_COOK

#include <math/spatial/TriangleBvh.h>
#include <assets/cook/DirectLightBake.h>
#include <assets/cook/LinkedLightTransport.h>
#include <assets/cook/ProbeBake.h>
#include <jobs/JobSystem.h>
#include <math/Quat.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/spatial/GridTransform3d.h>
#include <math/geometry/3d/EvenDirections.h>

#include <cmath>
#include <cstring>
#include <numbers>
#include <span>
#include <vector>

namespace
{
    constexpr float kPi = std::numbers::pi_v<float>;

    // Source aperture at the origin's room facing -Z; destination aperture 50 m
    // along +X facing +Z. The mapping is a pure translation by +50 X, so a
    // source point (x, y, z) has its image at (x + 50, y, z).
    ApertureFrame SourceAperture()
    {
        return MakeApertureFrame(Transform3f{ Vec3d(0.0f, 2.0f, 0.0f), Quatf::Identity(), Vec3d::One() },
                                 Vec2d{ 1.0f, 1.0f });
    }

    ApertureFrame DestinationAperture()
    {
        return MakeApertureFrame(Transform3f{ Vec3d(50.0f, 2.0f, 0.0f), Quatf::FromAxisAngle(Vec3d::Up(), kPi),
                                              Vec3d::One() },
                                 Vec2d{ 1.0f, 1.0f });
    }

    BakeDirectLight PointLight(const Vec3d& position, float range = 20.0f)
    {
        BakeDirectLight light;
        light.Kind = BakeLightKind::Point;
        light.Position = position;
        light.Intensity = 10.0f;
        light.Range = range;
        return light;
    }

    // A square facing +Z or -Z at depth z, centred on (x, y).
    void AddQuadZ(std::vector<Triangle3d>& out, float x, float y, float z, float half, bool facesPlusZ)
    {
        const Vec3d a(x - half, y - half, z);
        const Vec3d b(x + half, y - half, z);
        const Vec3d c(x + half, y + half, z);
        const Vec3d d(x - half, y + half, z);
        if (facesPlusZ)
        {
            out.push_back({ a, b, c });
            out.push_back({ a, c, d });
        }
        else
        {
            out.push_back({ a, c, b });
            out.push_back({ a, d, c });
        }
    }

    struct LinkFixture
    {
        LinkedBakeHalo Halo;
        std::vector<LinkedBakeDomain> Domains;
        TriangleBvh Destination;

        explicit LinkFixture(std::vector<Triangle3d> sourceTriangles = {},
                             std::vector<BakeDirectLight> lights = { PointLight(Vec3d(0.0f, 2.0f, -3.0f)) },
                             std::vector<Triangle3d> destinationTriangles = {})
        {
            Halo = BuildLinkedBakeHalo(LinkId{ 7 }, 1u, SourceAperture(), DestinationAperture(), sourceTriangles,
                                       lights, lights, 100.0f);
            const LinkedBakeHalo* halos[] = { &Halo };
            Domains = BuildLinkedBakeDomains(halos);
            Destination.Build(std::move(destinationTriangles));
        }

        Vec3d Transmitted(const Vec3d& position, const Vec3d& normal, LinkedTransportCounters* counters = nullptr) const
        {
            LinkedTransportCounters discarded;
            return EvaluateTransmittedRadiance(position, normal, Domains, LinkedLightSet::Direct, Destination,
                                               DirectLightBakeParams{}, counters != nullptr ? *counters : discarded);
        }
    };

    const Vec3d kFacingAperture(0.0f, 0.0f, -1.0f);
}

TEST(LinkedLightTransport, ACarriedLightLightsTheFarSideWithTheFalloffOfTheWholePath)
{
    const LinkFixture link;
    ASSERT_EQ(link.Halo.DirectLights.size(), 1u);
    for (const float depth : { 1.0f, 3.0f, 6.0f })
    {
        const Vec3d receiver(50.0f, 2.0f, depth);
        // The image of the light sits behind the destination at (50, 2, -3).
        const Vec3d expected = EvaluateUnoccludedDirect(receiver, kFacingAperture,
                                                        PointLight(Vec3d(50.0f, 2.0f, -3.0f)),
                                                        DirectLightBakeParams{});
        const Vec3d got = link.Transmitted(receiver, kFacingAperture);
        EXPECT_GT(got.X, 0.0f);
        EXPECT_FLOAT_EQ(got.X, expected.X) << "depth " << depth;
    }
    EXPECT_GT(link.Transmitted(Vec3d(50.0f, 2.0f, 1.0f), kFacingAperture).X,
              link.Transmitted(Vec3d(50.0f, 2.0f, 6.0f), kFacingAperture).X);
}

TEST(LinkedLightTransport, NoDomainCarriesNoLight)
{
    TriangleBvh destination;
    LinkedTransportCounters counters;
    const Vec3d got = EvaluateTransmittedRadiance(Vec3d(50.0f, 2.0f, 3.0f), kFacingAperture, {},
                                                  LinkedLightSet::Direct, destination, DirectLightBakeParams{},
                                                  counters);
    EXPECT_EQ(got.X, 0.0f);
    EXPECT_EQ(counters, LinkedTransportCounters{});
}

TEST(LinkedLightTransport, OnlyPathsThroughTheRectangleAreLit)
{
    const LinkFixture link;
    // On the wall plane beside the aperture, and in front of the wall but off
    // the rectangle's line of sight to the image.
    EXPECT_EQ(link.Transmitted(Vec3d(53.0f, 2.0f, 0.0f), Vec3d(0.0f, 0.0f, 1.0f)).X, 0.0f);
    EXPECT_EQ(link.Transmitted(Vec3d(56.0f, 2.0f, 3.0f), Vec3d(0.0f, 0.0f, 1.0f)).X, 0.0f);
    EXPECT_EQ(link.Transmitted(Vec3d(50.0f, 7.0f, 3.0f), Vec3d(0.0f, -1.0f, 0.0f)).X, 0.0f);
    EXPECT_GT(link.Transmitted(Vec3d(50.5f, 2.5f, 3.0f), kFacingAperture).X, 0.0f);
}

TEST(LinkedLightTransport, APathThroughTheRimBandIsNotCarried)
{
    const LinkFixture link;
    // The receiver, the rectangle's right edge and the image line up so the
    // path crosses half a millimetre inside the edge, inside the inset.
    const float edge = 1.0f - 0.5f * ApertureTolerance::TransmissionInset;
    const Vec3d image(50.0f, 2.0f, -3.0f);
    const Vec3d crossing(50.0f + edge, 2.0f, 0.0f);
    const Vec3d receiver = crossing + (crossing - image);
    EXPECT_EQ(link.Transmitted(receiver, kFacingAperture).X, 0.0f);

    const Vec3d inside(50.0f + 0.9f, 2.0f, 0.0f);
    EXPECT_GT(link.Transmitted(inside + (inside - image), kFacingAperture).X, 0.0f);
}

TEST(LinkedLightTransport, EitherSidesOccludersBlock)
{
    std::vector<Triangle3d> sourceBlocker;
    AddQuadZ(sourceBlocker, 0.0f, 2.0f, -1.5f, 2.0f, true);
    std::vector<Triangle3d> destinationBlocker;
    AddQuadZ(destinationBlocker, 50.0f, 2.0f, 1.5f, 2.0f, true);
    std::vector<Triangle3d> offPath;
    AddQuadZ(offPath, 20.0f, 2.0f, -1.5f, 2.0f, true);

    const BakeDirectLight light = PointLight(Vec3d(0.0f, 2.0f, -3.0f));
    const Vec3d receiver(50.0f, 2.0f, 3.0f);
    EXPECT_GT(LinkFixture(offPath, { light }).Transmitted(receiver, kFacingAperture).X, 0.0f);
    EXPECT_EQ(LinkFixture(sourceBlocker, { light }).Transmitted(receiver, kFacingAperture).X, 0.0f);
    EXPECT_EQ(LinkFixture({}, { light }, destinationBlocker).Transmitted(receiver, kFacingAperture).X, 0.0f);
    EXPECT_EQ(LinkFixture(sourceBlocker, { light }, destinationBlocker).Transmitted(receiver, kFacingAperture).X,
              0.0f);
    // Source triangles are their own domain: the source blocker carried into
    // destination space would sit at (50, 2, -1.5), behind the aperture, and is
    // no destination occluder for a path that never crosses.
    EXPECT_FALSE(LinkFixture(sourceBlocker, { light }).Destination.SegmentOccluded(
        Vec3d(50.0f, 2.0f, 3.0f), Vec3d(50.0f, 2.0f, -3.0f)));
}

TEST(LinkedLightTransport, AWallLeftAcrossEitherApertureBlocks)
{
    std::vector<Triangle3d> sourceWall;
    AddQuadZ(sourceWall, 0.0f, 2.0f, 0.0f, 4.0f, false);
    std::vector<Triangle3d> destinationWall;
    AddQuadZ(destinationWall, 50.0f, 2.0f, 0.0f, 4.0f, true);
    const BakeDirectLight light = PointLight(Vec3d(0.0f, 2.0f, -3.0f));
    const Vec3d receiver(50.3f, 2.2f, 3.0f);
    EXPECT_EQ(LinkFixture(sourceWall, { light }).Transmitted(receiver, kFacingAperture).X, 0.0f);
    EXPECT_EQ(LinkFixture({}, { light }, destinationWall).Transmitted(receiver, kFacingAperture).X, 0.0f);
}

TEST(LinkedLightTransport, ALightBehindTheSourceOrAReceiverBehindTheDestinationGetsNothing)
{
    const BakeDirectLight behind = PointLight(Vec3d(0.0f, 2.0f, 3.0f));
    EXPECT_FALSE(LightReachesAperture(behind, SourceAperture()));
    const LinkFixture culled({}, { behind });
    EXPECT_TRUE(culled.Halo.DirectLights.empty());
    EXPECT_EQ(culled.Transmitted(Vec3d(50.0f, 2.0f, 3.0f), kFacingAperture).X, 0.0f);

    // Carried by hand past the cull, the evaluator still refuses it.
    LinkFixture forced;
    forced.Halo.DirectLights = { behind };
    const LinkedBakeHalo* halos[] = { &forced.Halo };
    forced.Domains = BuildLinkedBakeDomains(halos);
    EXPECT_EQ(forced.Transmitted(Vec3d(50.0f, 2.0f, 3.0f), kFacingAperture).X, 0.0f);

    const LinkFixture link;
    EXPECT_EQ(link.Transmitted(Vec3d(50.0f, 2.0f, -1.0f), Vec3d(0.0f, 0.0f, 1.0f)).X, 0.0f);
}

TEST(LinkedLightTransport, ARangeEndingAtTheApertureCarriesNothing)
{
    const BakeDirectLight shortRange = PointLight(Vec3d(0.0f, 2.0f, -3.0f), 3.0f);
    EXPECT_FALSE(LightReachesAperture(shortRange, SourceAperture()));
    EXPECT_TRUE(LinkFixture({}, { shortRange }).Halo.DirectLights.empty());

    // Just past the plane it is kept, and still lights nothing beyond its range.
    const BakeDirectLight justPast = PointLight(Vec3d(0.0f, 2.0f, -3.0f), 3.05f);
    const LinkFixture kept({}, { justPast });
    ASSERT_EQ(kept.Halo.DirectLights.size(), 1u);
    EXPECT_EQ(kept.Transmitted(Vec3d(50.0f, 2.0f, 0.5f), kFacingAperture).X, 0.0f);
}

TEST(LinkedLightTransport, ASpotConeTangentToTheApertureCarriesNothing)
{
    // The spot sits 3 m in front of the source aperture. Turned about Y so its
    // cone's edge meets the rectangle's right edge, the cone stops short of it.
    const float outer = 20.0f * kPi / 180.0f;
    const float toEdge = std::atan(1.0f / 3.0f);
    const auto spot = [&](float turn)
    {
        BakeDirectLight light = PointLight(Vec3d(0.0f, 2.0f, -3.0f));
        light.Kind = BakeLightKind::Spot;
        light.Direction = Quatf::FromAxisAngle(Vec3d::Up(), turn).RotateVector(Vec3d(0.0f, 0.0f, 1.0f));
        const float cosOuter = std::cos(outer);
        const float cosInner = std::cos(outer * 0.5f);
        light.ConeScale = 1.0f / (cosInner - cosOuter);
        light.ConeOffset = -cosOuter * light.ConeScale;
        return light;
    };
    // Turning about +Y carries +Z towards +X, the rectangle's right edge.
    const BakeDirectLight tangent = spot(outer + toEdge + 0.01f);
    const BakeDirectLight inside = spot(outer + toEdge - 0.1f);

    std::vector<Vec3d> receivers;
    for (float x = 47.0f; x <= 53.0f; x += 0.25f)
        for (float y = 0.5f; y <= 3.5f; y += 0.25f)
            receivers.push_back(Vec3d(x, y, 2.0f));

    const LinkFixture tangentLink({}, { tangent });
    const LinkFixture insideLink({}, { inside });
    float tangentTotal = 0.0f;
    float insideTotal = 0.0f;
    for (const Vec3d& receiver : receivers)
    {
        tangentTotal += tangentLink.Transmitted(receiver, kFacingAperture).X;
        insideTotal += insideLink.Transmitted(receiver, kFacingAperture).X;
    }
    EXPECT_EQ(tangentTotal, 0.0f);
    EXPECT_GT(insideTotal, 0.0f);

    BakeDirectLight away = spot(kPi);
    EXPECT_FALSE(LightReachesAperture(away, SourceAperture()));
}

TEST(LinkedLightTransport, PathWorkFollowsTheReceiversThatSeeTheAperture)
{
    const LinkFixture link;
    LinkedTransportCounters counters;
    std::uint64_t facing = 0;
    for (int i = 0; i < 10; ++i)
    {
        // Ten receivers in front with the aperture in view, ten behind the wall.
        (void)link.Transmitted(Vec3d(50.0f, 2.0f, 1.0f + static_cast<float>(i)), kFacingAperture, &counters);
        ++facing;
        (void)link.Transmitted(Vec3d(50.0f, 2.0f, -1.0f - static_cast<float>(i)), kFacingAperture, &counters);
    }
    EXPECT_EQ(counters.PathCandidates, 20u);
    EXPECT_EQ(counters.PathsEvaluated, facing);
    EXPECT_EQ(counters.PathsLit, facing);
}

TEST(LinkedLightTransport, HaloKeepsOnlyWhatCanReachTheSourceAperture)
{
    std::vector<Triangle3d> triangles;
    AddQuadZ(triangles, 0.0f, 2.0f, -1.5f, 1.0f, true);   // near
    AddQuadZ(triangles, 900.0f, 2.0f, 0.0f, 1.0f, true);  // far beyond any reach
    const std::vector<BakeDirectLight> lights = {
        PointLight(Vec3d(0.0f, 2.0f, -3.0f)),
        PointLight(Vec3d(0.0f, 2.0f, 3.0f)),           // behind
        PointLight(Vec3d(0.0f, 2.0f, -30.0f), 5.0f),   // out of range of the rectangle
    };
    const LinkedBakeHalo halo = BuildLinkedBakeHalo(LinkId{ 3 }, 2u, SourceAperture(), DestinationAperture(),
                                                    triangles, lights, lights, 10.0f);
    EXPECT_EQ(halo.Link, LinkId{ 3 });
    EXPECT_EQ(halo.Direction, 2u);
    EXPECT_EQ(halo.DirectLights.size(), 1u);
    // Bounce lights reach the probe region in front of and around the
    // aperture; the far one lies beyond it.
    EXPECT_EQ(halo.BounceLights.size(), 2u);
    EXPECT_EQ(halo.Triangles.size(), 2u);
    EXPECT_TRUE(halo.FurtherApertures.empty());

    const LinkedBakeHalo again = BuildLinkedBakeHalo(LinkId{ 3 }, 2u, SourceAperture(), DestinationAperture(),
                                                     triangles, lights, lights, 10.0f);
    EXPECT_EQ(halo.LightmapTriangleHash, again.LightmapTriangleHash);
    EXPECT_EQ(halo.ProbeTriangleHash, again.ProbeTriangleHash);
}

TEST(LinkedLightTransport, NarrowingToTheLightmapKeepsOnlyWhatItsPathsMeet)
{
    std::vector<Triangle3d> triangles;
    AddQuadZ(triangles, 0.0f, 2.0f, -1.5f, 0.5f, true);   // between the aperture and the light
    AddQuadZ(triangles, 6.0f, 2.0f, -6.0f, 0.5f, true);   // in probe reach, off every lightmap path
    const std::vector<BakeDirectLight> lights = { PointLight(Vec3d(0.0f, 2.0f, -3.0f)) };
    LinkedBakeHalo halo = BuildLinkedBakeHalo(LinkId{ 3 }, 1u, SourceAperture(), DestinationAperture(), triangles,
                                              lights, lights, 10.0f);
    AddFurtherAperture(halo, MakeApertureFrame(
        Transform3f{ Vec3d(0.0f, 2.0f, -4.0f), Quatf::Identity(), Vec3d::One() }, Vec2d{ 1.0f, 1.0f }));
    ASSERT_EQ(halo.Triangles.size(), 4u);
    ASSERT_EQ(halo.FurtherApertures.size(), 1u);
    const std::uint64_t lightmapHash = halo.LightmapTriangleHash;

    NarrowLinkedBakeHalo(halo, true, false);
    EXPECT_FALSE(halo.FeedsProbes);
    EXPECT_TRUE(halo.BounceLights.empty());
    EXPECT_TRUE(halo.FurtherApertures.empty());
    EXPECT_EQ(halo.Triangles.size(), 2u);
    EXPECT_EQ(halo.LightmapTriangleHash, lightmapHash);
    EXPECT_EQ(halo.DirectLights.size(), 1u);

    NarrowLinkedBakeHalo(halo, false, false);
    EXPECT_TRUE(halo.DirectLights.empty());
    EXPECT_TRUE(halo.Triangles.empty());
}

TEST(LinkedLightTransport, AFarHaloReachesNoReceiverProbeOrFurtherAperture)
{
    const std::vector<BakeDirectLight> lights = { PointLight(Vec3d(0.0f, 2.0f, -3.0f), 12.0f) };
    LinkedBakeHalo halo = BuildLinkedBakeHalo(LinkId{ 3 }, 1u, SourceAperture(), DestinationAperture(), {},
                                              lights, lights, 10.0f);
    const auto box = [](float x) { return Aabb3d::FromCenterHalfExtent(Vec3d(x, 2.0f, 3.0f), Vec3d(1.0f, 1.0f, 1.0f)); };
    EXPECT_TRUE(LinkedLightReaches(halo, box(50.0f)));
    EXPECT_FALSE(LinkedLightReaches(halo, box(80.0f)));
    EXPECT_TRUE(LinkedHaloReachesProbes(halo, box(70.0f), 10.0f));
    EXPECT_FALSE(LinkedHaloReachesProbes(halo, box(80.0f), 10.0f));

    AddFurtherAperture(halo, MakeApertureFrame(
        Transform3f{ Vec3d(0.0f, 2.0f, -40.0f), Quatf::Identity(), Vec3d::One() }, Vec2d{ 1.0f, 1.0f }));
    EXPECT_TRUE(halo.FurtherApertures.empty());
}

namespace
{
    // A probe 3 m in front of the destination aperture, with no destination
    // geometry and a black sky, so only what comes through the aperture shows.
    // The source domain holds a wall 4 m in front of the source aperture, lit
    // by a light between them.
    struct ProbeFixture
    {
        LinkedBakeHalo Halo;
        std::vector<LinkedBakeDomain> Domains;
        TriangleBvh Destination;
        std::vector<Vec3d> Table = EvenDirections(256);
        ProbeBakeParams Params;
        GridTransform3d Grid;

        explicit ProbeFixture(std::vector<ApertureFrame> further = {})
        {
            std::vector<Triangle3d> wall;
            AddQuadZ(wall, 0.0f, 2.0f, -4.0f, 10.0f, true);
            const std::vector<BakeDirectLight> lights = { PointLight(Vec3d(0.0f, 2.0f, -2.0f)) };
            Halo = BuildLinkedBakeHalo(LinkId{ 7 }, 1u, SourceAperture(), DestinationAperture(), wall, lights,
                                       lights, 100.0f);
            Halo.FurtherApertures = std::move(further);
            const LinkedBakeHalo* halos[] = { &Halo };
            Domains = BuildLinkedBakeDomains(halos);
            Destination.Build({});
            Params.SkyColor = Vec3d(0.0f, 0.0f, 0.0f);
            Params.GroundColor = Vec3d(0.0f, 0.0f, 0.0f);
            Grid.Origin = Vec3d(50.0f, 2.0f, 3.0f);
            Grid.CellSize = 1.0f;
            Grid.DimsX = 1;
            Grid.DimsY = 1;
            Grid.DimsZ = 1;
        }

        ProbeVolumeBakeResult Bake(bool linked, JobSystem* jobs = nullptr) const
        {
            return BakeProbeVolume(Grid, Destination, {}, Table, Params, jobs,
                                   linked ? std::span<const LinkedBakeDomain>(Domains)
                                          : std::span<const LinkedBakeDomain>{});
        }
    };
}

TEST(LinkedLightTransport, ProbeRaysSeeTheLitSourceThroughTheAperture)
{
    const ProbeFixture fixture;
    const ProbeVolumeBakeResult sealed = fixture.Bake(false);
    const ProbeVolumeBakeResult linked = fixture.Bake(true);
    ASSERT_EQ(linked.Sh.size(), 1u);
    EXPECT_EQ(sealed.Sh[0].R.W, 0.0f);
    EXPECT_GT(linked.Sh[0].R.W, 0.0f);
    // The light arrives from -Z, where the aperture is.
    EXPECT_LT(linked.Sh[0].R.Z, 0.0f);
    EXPECT_LT(std::abs(linked.Sh[0].R.X), std::abs(linked.Sh[0].R.Z));
    EXPECT_LT(std::abs(linked.Sh[0].R.Y), std::abs(linked.Sh[0].R.Z));

    // Work follows the rays that reach the aperture: a 2 x 2 m opening 3 m away
    // takes a small share of the table.
    EXPECT_GT(linked.Linked.ProbeRaysCrossing, 0u);
    EXPECT_EQ(linked.Linked.ProbeRaysCrossing, linked.Linked.ProbeRaysReaching);
    EXPECT_LT(linked.Linked.ProbeRaysCrossing, fixture.Table.size() / 8);
    EXPECT_EQ(linked.Linked.ProbeRaysStopped, 0u);
    EXPECT_EQ(sealed.Linked, LinkedTransportCounters{});
}

TEST(LinkedLightTransport, AProbeRayEndsAtASecondAperture)
{
    // A further aperture across the source room, facing the continued rays.
    const ApertureFrame further = MakeApertureFrame(
        Transform3f{ Vec3d(0.0f, 2.0f, -1.0f), Quatf::FromAxisAngle(Vec3d::Up(), kPi), Vec3d::One() },
        Vec2d{ 6.0f, 6.0f });
    const ProbeFixture fixture({ further });
    const ProbeVolumeBakeResult baked = fixture.Bake(true);
    EXPECT_GT(baked.Linked.ProbeRaysCrossing, 0u);
    EXPECT_EQ(baked.Linked.ProbeRaysStopped, baked.Linked.ProbeRaysCrossing);
    EXPECT_EQ(baked.Sh[0].R.W, 0.0f);
}

TEST(LinkedLightTransport, GeometryAtTheAperturePlaneWinsTheTie)
{
    ProbeFixture fixture;
    // An uncut wall flush with the destination aperture, facing the probe.
    std::vector<Triangle3d> wall;
    AddQuadZ(wall, 50.0f, 2.0f, 0.0f, 4.0f, true);
    fixture.Destination.Build(std::move(wall));
    const ProbeVolumeBakeResult baked = fixture.Bake(true);
    EXPECT_GT(baked.Linked.ProbeRaysReaching, 0u);
    EXPECT_EQ(baked.Linked.ProbeRaysCrossing, 0u);
}

TEST(LinkedLightTransport, TheLowerLinkIdWinsAnApertureTie)
{
    // Two halos whose destination apertures coincide, listed high id first.
    LinkedBakeHalo high = BuildLinkedBakeHalo(LinkId{ 9 }, 1u, SourceAperture(), DestinationAperture(), {}, {}, {},
                                              10.0f);
    LinkedBakeHalo low = high;
    low.Link = LinkId{ 4 };
    const LinkedBakeHalo* halos[] = { &high, &low };
    const std::vector<LinkedBakeDomain> domains = BuildLinkedBakeDomains(halos);
    const std::optional<LinkedRayCrossing> crossing =
        FindLinkedRayCrossing(domains, Vec3d(50.0f, 2.0f, 3.0f), Vec3d(0.0f, 0.0f, -1.0f), 100.0f);
    ASSERT_TRUE(crossing.has_value());
    EXPECT_EQ(crossing->Domain->Halo->Link, LinkId{ 4 });
    EXPECT_NEAR(crossing->Distance, 3.0f, 1.0e-4f);
    EXPECT_NEAR(crossing->Origin.X, 0.0f, 1.0e-4f);
    EXPECT_NEAR(crossing->Direction.Z, -1.0f, 1.0e-5f);
}

TEST(LinkedLightTransport, SerialAndWorkerProbeBakesAreBitIdentical)
{
    ProbeFixture fixture;
    fixture.Grid.Origin = Vec3d(48.0f, 1.0f, 1.0f);
    fixture.Grid.DimsX = 5;
    fixture.Grid.DimsY = 3;
    fixture.Grid.DimsZ = 4;
    // Destination geometry too, so bounce at destination hits adds light
    // carried through the aperture.
    std::vector<Triangle3d> floor;
    floor.push_back({ Vec3d(40.0f, 0.0f, 10.0f), Vec3d(60.0f, 0.0f, 10.0f), Vec3d(60.0f, 0.0f, -10.0f) });
    floor.push_back({ Vec3d(40.0f, 0.0f, 10.0f), Vec3d(60.0f, 0.0f, -10.0f), Vec3d(40.0f, 0.0f, -10.0f) });
    fixture.Destination.Build(std::move(floor));

    const ProbeVolumeBakeResult serial = fixture.Bake(true, nullptr);
    JobSystem workers(4);
    const ProbeVolumeBakeResult threaded = fixture.Bake(true, &workers);
    ASSERT_EQ(serial.Sh.size(), threaded.Sh.size());
    EXPECT_EQ(0, std::memcmp(serial.Sh.data(), threaded.Sh.data(), serial.Sh.size() * sizeof(ProbeShL1)));
    EXPECT_EQ(serial.Linked, threaded.Linked);
    EXPECT_GT(serial.Linked.ProbeRaysCrossing, 0u);
    EXPECT_GT(serial.Linked.PathsLit, 0u);
}

#endif
