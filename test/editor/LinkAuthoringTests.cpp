// The kernels link authoring shares: where an aperture stands on a brush
// face, how two ends follow an edge edit, how a link turns end for end, and
// what state a link and an aperture read as.

#include <gtest/gtest.h>

#include "brush/BrushMesh.h"
#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/LinkAuthoring.h"
#include "document/WorldDocument.h"

#include <core/logging/LoggingProvider.h>
#include <math/geometry/3d/ApertureFrame.h>

#include <cmath>
#include <numbers>

#include <vector>

namespace
{
constexpr float kNear = 1.0e-4f;

Transform3f Facing(Vec3d at, float yawRadians)
{
    Transform3f frame = Transform3f::Identity();
    frame.Position = at;
    frame.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), yawRadians);
    return frame;
}

// The face of `entity`'s brush whose world normal is nearest `direction`.
std::uint32_t FaceLooking(const EditorScene& scene, EntityId entity, Vec3d direction)
{
    const BrushMesh& mesh = *scene.TryGetBrushMesh(entity);
    const Transform3f& world = *scene.TryGetWorldTransform(entity);
    std::uint32_t best = 0;
    float bestDot = -2.0f;
    for (std::uint32_t f = 0; f < mesh.Faces.size(); ++f)
    {
        const Vec3d normal = world.Rotation.RotateVector(BrushComputeFaceNormal(mesh, mesh.Faces[f]));
        if (const float dot = normal.Dot(direction); dot > bestDot)
        {
            best = f;
            bestDot = dot;
        }
    }
    return best;
}

ContentRiskRecord Record(LinkId link, ContentRiskSeverity severity, std::string rule)
{
    return { .Severity = severity, .Kind = ContentRiskSourceKind::Link, .SourceId = link.Value, .RuleId = std::move(rule), .Message = {} };
}
} // namespace

TEST(LinkAuthoring, AnApertureStandsOnTheFaceWithItsFrontDownTheFramesZ)
{
    Transform3f face = Facing({ 4, 1, 2 }, 0.5f);
    face.Scale = Vec3d(2.0f, 2.0f, 2.0f);
    const ApertureFit fit = FitApertureToFace(face, { 0.5f, 1.1f });
    EXPECT_NEAR((fit.Frame.Position - (face.Position + face.Up() * 1.1f)).Magnitude(), 0.0f, kNear);
    EXPECT_NEAR(fit.Frame.Forward().Dot(face.Rotation.RotateVector(Vec3d{ 0, 0, -1 })), 1.0f, kNear)
        << "the face frame's +Z points away from the air, and the aperture's front is its own -Z";
    EXPECT_EQ(fit.Frame.Scale, Vec3d(1.0f, 1.0f, 1.0f)) << "an aperture has unit scale";
    EXPECT_EQ(CheckApertureFrame(fit.Frame, fit.HalfExtents), ApertureFrameFault::None);
}

TEST(LinkAuthoring, AFaceFrameStandsOnTheMiddleOfItsBottomEdge)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId wall = scene.CreateBrush({ 4, 1.5f, 2 }, { 1, 1.5f, 0.5f });
    scene.RefreshDerivedTransforms();

    const LinkFaceResult east = LinkFaceOf(scene, wall, FaceLooking(scene, wall, { 1, 0, 0 }));
    ASSERT_EQ(east.Status, LinkFaceStatus::Ok);
    ASSERT_TRUE(east.Face.has_value());
    EXPECT_NEAR((east.Face->Frame.Position - Vec3d{ 5, 0, 2 }).Magnitude(), 0.0f, kNear);
    EXPECT_NEAR(east.Face->Frame.Rotation.RotateVector(Vec3d{ 0, 0, 1 }).X, -1.0f, kNear)
        << "+Z points into a solid brush, away from the air its face is seen from";
    EXPECT_NEAR(east.Face->Frame.Up().Y, 1.0f, kNear) << "+Y is world up";
    EXPECT_NEAR(east.Face->Width, 1.0f, kNear);
    EXPECT_NEAR(east.Face->Height, 3.0f, kNear);

    Transform3f turned = *scene.TryGetWorldTransform(wall);
    turned.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f * std::numbers::pi_v<float>);
    scene.SetWorldTransform(wall, turned);
    scene.RefreshDerivedTransforms();
    const Vec3d south{ 0, 0, 1 };
    const LinkFaceResult turnedFace = LinkFaceOf(scene, wall, FaceLooking(scene, wall, south));
    ASSERT_TRUE(turnedFace.Face.has_value());
    EXPECT_NEAR(turnedFace.Face->Frame.Rotation.RotateVector(Vec3d{ 0, 0, 1 }).Dot(south), -1.0f, kNear)
        << "the normal is taken in the world";
    const ApertureFit fit = FitApertureToFace(turnedFace.Face->Frame, { 0.5f, 1.5f });
    EXPECT_EQ(CheckApertureFrame(fit.Frame, fit.HalfExtents), ApertureFrameFault::None);
}

// Whichever brush a face belongs to, the aperture on it looks into the air a
// traveller walks up to it through, so the link carries them.
TEST(LinkAuthoring, AnApertureLooksIntoTheAirItsFaceBorders)
{
    RegisterDocumentSerializers();
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const auto front = [&](EntityId brush) {
        const LinkFaceResult east = LinkFaceOf(scene, brush, FaceLooking(scene, brush, { 1, 0, 0 }));
        EXPECT_TRUE(east.Face.has_value());
        return east.Face ? FitApertureToFace(east.Face->Frame, { 0.5f, 1.0f }).Frame.Forward() : Vec3d{};
    };

    const EntityId wall = scene.CreateBrush({ 0, 1, 0 }, { 0.25f, 1, 1 });
    const EntityId volume = scene.CreateBrush({ 5, 1, 0 }, { 1, 1, 1 });
    scene.GetRegistry().Components.AddComponent(volume, BrushVolume{});
    const EntityId room = scene.CreateBrush({ 10, 1, 0 }, { 2, 1, 2 });
    scene.SetBrushMesh(room, BrushOps::FlipAllFaces(*scene.TryGetBrushMesh(room)));
    scene.RefreshDerivedTransforms();

    EXPECT_NEAR(front(wall).X, 1.0f, kNear) << "a wall's face is walked up to from in front of it";
    EXPECT_NEAR(front(volume).X, -1.0f, kNear) << "a volume's air is inside it";
    // A room's faces look in: the one looking east is its west wall, seen from inside.
    EXPECT_NEAR(front(room).X, 1.0f, kNear) << "an inner room's air is the room";
}

TEST(LinkAuthoring, OnlyAnUprightFaceCarriesALinkEnd)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId box = scene.CreateBrush({ 0, 1, 0 }, { 1, 1, 1 });
    scene.RefreshDerivedTransforms();
    EXPECT_EQ(LinkFaceOf(scene, box, FaceLooking(scene, box, { 0, 1, 0 })).Status, LinkFaceStatus::NotUpright);
    EXPECT_EQ(LinkFaceOf(scene, box, 99).Status, LinkFaceStatus::NoFace);
    EXPECT_EQ(LinkFaceOf(scene, EntityId{}, 0).Status, LinkFaceStatus::NoFace);

    const float lean = std::asin(kLinkFaceLean) * 0.9f;
    Transform3f tipped = *scene.TryGetWorldTransform(box);
    tipped.Rotation = Quatf::FromAxisAngle(Vec3d{ 0, 0, 1 }, lean);
    scene.SetWorldTransform(box, tipped);
    scene.RefreshDerivedTransforms();
    const LinkFaceResult leaning = LinkFaceOf(scene, box, FaceLooking(scene, box, { 1, 0, 0 }));
    ASSERT_EQ(leaning.Status, LinkFaceStatus::Ok) << "a face leaning a little still carries one";
    EXPECT_NEAR(leaning.Face->Frame.Up().Y, 1.0f, kNear) << "stood upright, so the link's mapping keeps up up";
}

TEST(LinkAuthoring, BothEndsTakeTheSmallerFace)
{
    const std::array<ApertureFit, 2> fits =
        FitLinkToFaces({ Facing({ 0, 0, 0 }, 0.0f), 1.0f, 2.4f }, { Facing({ 9, 3, 0 }, 1.0f), 1.6f, 2.0f });
    EXPECT_EQ(fits[0].HalfExtents, (Vec2d{ 0.5f, 1.0f }));
    EXPECT_EQ(fits[1].HalfExtents, (Vec2d{ 0.5f, 1.0f }));
    EXPECT_NEAR(fits[0].Frame.Position.Y, 1.0f, kNear);
    EXPECT_NEAR(fits[1].Frame.Position.Y, 4.0f, kNear);
}

TEST(LinkAuthoring, AnEdgeEditMovesThePartnerSoTheMappingHolds)
{
    Transform3f a = Facing({ -5, 1, 0 }, 0.3f);
    Transform3f b = Facing({ 7, 2, 4 }, 2.1f);
    const Transform3f before = ApertureMapping(MakeApertureFrame(a, { 1, 1 }), MakeApertureFrame(b, { 1, 1 }));
    ShiftLinkedApertures(a, b, { 0.4f, -0.25f });
    const Transform3f after = ApertureMapping(MakeApertureFrame(a, { 1.4f, 0.75f }), MakeApertureFrame(b, { 1.4f, 0.75f }));
    for (const Vec3d point : { Vec3d{ -5, 1, 0 }, Vec3d{ -4, 0, 1 }, Vec3d{ 3, 8, -2 } })
        EXPECT_NEAR((before.TransformPoint(point) - after.TransformPoint(point)).Magnitude(), 0.0f, 1.0e-3f);
}

TEST(LinkAuthoring, SwappingEndsTurnsReferencesZonesAndDirections)
{
    WorldLink link;
    link.ZoneA = ZoneId{ 1 };
    link.ZoneB = ZoneId{ 2 };
    link.EndpointA.Target = PersistentEntityId{ 10 };
    link.EndpointB.Target = PersistentEntityId{ 20 };
    link.Directions = DockDirectionAToB;
    SwapWorldLinkEnds(link);
    EXPECT_EQ(link.ZoneA, ZoneId{ 2 });
    EXPECT_EQ(link.ZoneB, ZoneId{ 1 });
    EXPECT_EQ(link.EndpointA.Target, PersistentEntityId{ 20 });
    EXPECT_EQ(link.EndpointB.Target, PersistentEntityId{ 10 });
    EXPECT_EQ(link.Directions, DockDirectionBToA);
    link.Directions = DockDirectionBoth;
    SwapWorldLinkEnds(link);
    EXPECT_EQ(link.Directions, DockDirectionBoth);
}

TEST(LinkAuthoring, StatesReadFromTheValidationRecords)
{
    WorldLink link;
    link.Id = LinkId{ 7 };
    EXPECT_EQ(StateOfLink(link, {}), AuthoredLinkState::DemandOnly);
    link.EndpointA.Target = PersistentEntityId{ 10 };
    link.EndpointB.Target = PersistentEntityId{ 20 };
    EXPECT_EQ(StateOfLink(link, {}), AuthoredLinkState::Linked);
    const std::vector<ContentRiskRecord> warned{ Record(link.Id, ContentRiskSeverity::Warning, "other") };
    EXPECT_EQ(StateOfLink(link, warned), AuthoredLinkState::Linked);
    const std::vector<ContentRiskRecord> broken{ Record(link.Id, ContentRiskSeverity::Error, "partition.link.extents_differ"),
                                                 Record(LinkId{ 8 }, ContentRiskSeverity::Warning, "other") };
    EXPECT_EQ(StateOfLink(link, broken), AuthoredLinkState::Invalid);

    EXPECT_EQ(StateOfAperture({}, {}), ApertureState::Unlinked);
    const std::vector<ApertureClaim> one{ { .Link = PersistentEntityId{ 1 }, .Value = link, .IsEndB = false } };
    EXPECT_EQ(StateOfAperture(one, warned), ApertureState::Linked);
    const std::vector<ApertureClaim> two{ one.front(), one.front() };
    EXPECT_EQ(StateOfAperture(two, {}), ApertureState::Invalid) << "two links naming one aperture";
}
