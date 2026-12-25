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
#include "document/FaceTilt.h"
#include "document/LinkAuthoring.h"
#include "document/WorldDocument.h"

#include <core/logging/LoggingProvider.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Plane.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <string>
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
    const ApertureFit fit = FitApertureToFace({ .Frame = face, .Width = 1.0f, .Height = 3.0f }, { 0.5f, 1.1f });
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

    const std::optional<LinkFace> east = LinkFaceOf(scene, wall, FaceLooking(scene, wall, { 1, 0, 0 }), {});
    ASSERT_TRUE(east.has_value());
    EXPECT_NEAR((east->Frame.Position - Vec3d{ 5, 0, 2 }).Magnitude(), 0.0f, kNear);
    EXPECT_NEAR(east->Frame.Rotation.RotateVector(Vec3d{ 0, 0, 1 }).X, -1.0f, kNear)
        << "+Z points into a solid brush, away from the air its face is seen from";
    EXPECT_NEAR(east->Frame.Up().Y, 1.0f, kNear) << "+Y is world up";
    EXPECT_NEAR(east->Width, 1.0f, kNear);
    EXPECT_NEAR(east->Height, 3.0f, kNear);

    Transform3f turned = *scene.TryGetWorldTransform(wall);
    turned.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 0.5f * std::numbers::pi_v<float>);
    scene.SetWorldTransform(wall, turned);
    scene.RefreshDerivedTransforms();
    const Vec3d south{ 0, 0, 1 };
    const std::optional<LinkFace> turnedFace = LinkFaceOf(scene, wall, FaceLooking(scene, wall, south), {});
    ASSERT_TRUE(turnedFace.has_value());
    EXPECT_NEAR(turnedFace->Frame.Rotation.RotateVector(Vec3d{ 0, 0, 1 }).Dot(south), -1.0f, kNear)
        << "the normal is taken in the world";
    const ApertureFit fit = FitApertureToFace(*turnedFace, { 0.5f, 1.5f });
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
        const std::optional<LinkFace> east = LinkFaceOf(scene, brush, FaceLooking(scene, brush, { 1, 0, 0 }), {});
        EXPECT_TRUE(east.has_value());
        return east ? FitApertureToFace(*east, { 0.5f, 1.0f }).Frame.Forward() : Vec3d{};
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

TEST(LinkAuthoring, AFaceThatIsNotThereCarriesNoLinkEnd)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId box = scene.CreateBrush({ 0, 1, 0 }, { 1, 1, 1 });
    scene.RefreshDerivedTransforms();
    EXPECT_FALSE(LinkFaceOf(scene, box, 99, {}).has_value());
    EXPECT_FALSE(LinkFaceOf(scene, EntityId{}, 0, {}).has_value());
}

// What every upright and slightly leaning face's frame was when only walls carried a link end, bit for bit.
TEST(LinkAuthoring, AWallsFrameIsWhatItWasBeforeOtherFacesHadOne)
{
    struct Wall
    {
        Vec3d At;
        Vec3d HalfExtents;
        Quatf Turn;
        bool Volume;
        std::uint32_t Face;
        Vec3d Position;
        Quatf Rotation;
        float Width;
        float Height;
    };
    constexpr Quatf kYawed{ 0.0f, 0.29552022f, 0.0f, 0.9553365f };
    constexpr Quatf kYawedAndLeaning{ 0.012888f, 0.2952386f, 0.0416643f, 0.9544263f };
    const Wall walls[] = {
        { { 4, 1.5f, 2 }, { 1, 1.5f, 0.5f }, Quatf::Identity(), false, 1, { 0x1p+2f, 0.0f, 0x1.4p+1f },
          { 0.0f, 1.0f, 0.0f, 0.0f }, 2.0f, 3.0f },
        { { 4, 1.5f, 2 }, { 1, 1.5f, 0.5f }, Quatf::Identity(), false, 5, { 0x1.4p+2f, 0.0f, 0x1p+1f },
          { 0.0f, -0x1.6a09e8p-1f, 0.0f, 0x1.6a09e8p-1f }, 1.0f, 3.0f },
        { { -7.3f, 1.1f, 12.7f }, { 0.2f, 1.1f, 0.9f }, kYawed, false, 0,
          { -0x1.f3b934p+2f, 0x1p-23f, 0x1.7ea16p+3f }, { 0.0f, 0x1.2e9c9cp-2f, 0.0f, 0x1.e921e8p-1f },
          0x1.99998p-2f, 0x1.199998p+1f },
        { { -7.3f, 1.1f, 12.7f }, { 0.2f, 1.1f, 0.9f }, kYawed, true, 4,
          { -0x1.ddc3aap+2f, 0x1p-23f, 0x1.9a0384p+3f }, { 0.0f, -0x1.ddc20ap-2f, 0.0f, 0x1.c4dbc8p-1f },
          0x1.cccccp+0f, 0x1.199998p+1f },
        { { 3.7f, 2.2f, -5.1f }, { 0.3f, 1.6f, 0.8f }, kYawedAndLeaning, false, 0,
          { 0x1.9fc7d8p+1f, 0x1.28ee6p-1f, -0x1.70a83ep+2f }, { 0.0f, 0x1.2e9cep-2f, 0.0f, 0x1.e921dcp-1f },
          0x1.c0cdcp-1f, 0x1.9ebbfcp+1f },
        { { 3.7f, 2.2f, -5.1f }, { 0.3f, 1.6f, 0.8f }, kYawedAndLeaning, false, 5,
          { 0x1.f92c1cp+1f, 0x1.43b378p-1f, -0x1.513328p+2f }, { 0.0f, -0x1.ddc214p-2f, 0.0f, 0x1.c4dbc6p-1f },
          0x1.9999b4p+0f, 0x1.980abep+1f },
    };
    RegisterDocumentSerializers();
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    for (const Wall& wall : walls)
    {
        SCOPED_TRACE("wall " + std::to_string(&wall - walls));
        const EntityId brush = scene.CreateBrush(wall.At, wall.HalfExtents);
        scene.SetWorldTransform(brush, Transform3f{ wall.At, wall.Turn, Vec3d::One() });
        if (wall.Volume)
            scene.GetRegistry().Components.AddComponent(brush, BrushVolume{});
        scene.RefreshDerivedTransforms();
        const std::optional<LinkFace> face = LinkFaceOf(scene, brush, wall.Face, Vec3d{ 1, 0, 0 });
        ASSERT_TRUE(face.has_value());
        EXPECT_EQ(face->Frame, (Transform3f{ wall.Position, wall.Rotation, Vec3d::One() }));
        EXPECT_EQ(face->Width, wall.Width);
        EXPECT_EQ(face->Height, wall.Height);
        EXPECT_FALSE(face->FloorOrCeiling);
    }
}

// On a floor, a ceiling and a ramp, of a solid brush and of an inner room: the
// aperture lies flat in the face and looks into the air the face borders.
TEST(LinkAuthoring, AnApertureLiesInAFaceAtAnyTilt)
{
    const Vec3d ramp = Vec3d{ 1, 1, 0 }.Normalized();
    struct Case
    {
        const char* Name;
        Vec3d Looks;
        bool Inner;
        bool FloorOrCeiling;
    };
    const Case cases[] = {
        { "floor", { 0, 1, 0 }, false, true },     { "a room's floor", { 0, 1, 0 }, true, true },
        { "ceiling", { 0, -1, 0 }, false, true },  { "a room's ceiling", { 0, -1, 0 }, true, true },
        { "ramp", ramp, false, false },            { "a room's ramp", ramp, true, false },
        { "overhang", -ramp, false, false },       { "a room's overhang", -ramp, true, false },
    };
    for (const Case& tilt : cases)
    {
        SCOPED_TRACE(tilt.Name);
        LoggingProvider logging;
        EditorDocument document(logging);
        EditorScene& scene = document.GetScene();
        const Vec3d centre{ 3, 5, -2 };
        const Vec3d halfExtents{ 2, 2, 3 };
        const EntityId brush = scene.CreateBrush(centre, halfExtents);
        if (tilt.Inner)
            scene.SetBrushMesh(brush, BrushOps::FlipAllFaces(*scene.TryGetBrushMesh(brush)));
        const Quatf turn =
            tilt.FloorOrCeiling ? Quatf::Identity() : Quatf::FromAxisAngle({ 0, 0, 1 }, 0.25f * std::numbers::pi_v<float>);
        scene.SetWorldTransform(brush, Transform3f{ centre, turn, Vec3d::One() });
        scene.RefreshDerivedTransforms();

        const std::optional<LinkFace> face = LinkFaceOf(scene, brush, FaceLooking(scene, brush, tilt.Looks), {});
        ASSERT_TRUE(face.has_value());
        EXPECT_EQ(face->FloorOrCeiling, tilt.FloorOrCeiling);
        const ApertureFit fit = FitApertureToFace(*face, { 0.5f, 1.0f });
        EXPECT_EQ(CheckApertureFrame(fit.Frame, fit.HalfExtents), ApertureFrameFault::None);
        EXPECT_NEAR(fit.Frame.Forward().Dot(tilt.Looks), 1.0f, kNear) << "into the air a solid or inner face is seen from";
        const Vec3d middle = centre + tilt.Looks * (tilt.Inner ? -2.0f : 2.0f);
        EXPECT_NEAR((fit.Frame.Position - middle).Dot(tilt.Looks), 0.0f, kNear) << "flat in the face";

        if (tilt.FloorOrCeiling)
        {
            EXPECT_NEAR((fit.Frame.Position - middle).Magnitude(), 0.0f, kNear) << "a floor or ceiling has no bottom edge";
            EXPECT_NEAR(std::abs(fit.Frame.Up().Z), 1.0f, kNear) << "along the longest edge";
            continue;
        }
        const Vec3d uphill = ProjectOntoPlane(Vec3d::Up(), tilt.Looks).Normalized();
        EXPECT_NEAR(fit.Frame.Up().Dot(uphill), 1.0f, kNear);
        EXPECT_NEAR((fit.Frame.Position - (middle - uphill * 1.0f)).Magnitude(), 0.0f, kNear)
            << "one metre up from the bottom edge of a face four metres tall";
    }
}

TEST(LinkAuthoring, TheTopOfAFloorOrCeilingPointsAlongTheEdgeNearestToTheHint)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const float yaw = 0.3f;
    const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), yaw);
    const EntityId slab = scene.CreateBrush({ 0, 0, 0 }, { 1, 0.5f, 3 });
    scene.SetWorldTransform(slab, Transform3f{ Vec3d{ 0, 0, 0 }, turn, Vec3d::One() });
    scene.RefreshDerivedTransforms();
    for (const Vec3d looks : { Vec3d{ 0, 1, 0 }, Vec3d{ 0, -1, 0 } })
    {
        const std::uint32_t face = FaceLooking(scene, slab, looks);
        const auto top = [&](const std::optional<Vec3d>& hint) { return LinkFaceOf(scene, slab, face, hint)->Frame.Up(); };
        for (const Vec3d edge : { Vec3d{ 1, 0, 0 }, Vec3d{ -1, 0, 0 }, Vec3d{ 0, 0, 1 }, Vec3d{ 0, 0, -1 } })
        {
            const Vec3d along = turn.RotateVector(edge);
            EXPECT_NEAR(top(edge).Dot(along), 1.0f, kNear) << "snapped to the edge beside it";
            EXPECT_NEAR(top(edge + looks * -4.0f).Dot(along), 1.0f, kNear) << "a view looking steeply at the face";
        }
        const Vec3d longest = turn.RotateVector(Vec3d{ 0, 0, 1 });
        EXPECT_NEAR(std::abs(top(std::nullopt).Dot(longest)), 1.0f, kNear);
        EXPECT_NEAR(std::abs(top(looks).Dot(longest)), 1.0f, kNear) << "a hint straight through the face says nothing";
    }
}

TEST(LinkAuthoring, AWallLeaningALittleIsStoodUprightAndPastThatKeepsItsTilt)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId wall = scene.CreateBrush({ 0, 1, 0 }, { 0.25f, 1, 1 });
    const auto leanBy = [&](float radians) {
        const Quatf turn = Quatf::FromAxisAngle(Vec3d{ 0, 0, 1 }, radians);
        scene.SetWorldTransform(wall, Transform3f{ Vec3d{ 0, 1, 0 }, turn, Vec3d::One() });
        scene.RefreshDerivedTransforms();
        return *LinkFaceOf(scene, wall, FaceLooking(scene, wall, { 1, 0, 0 }), {});
    };
    const float boundary = std::asin(kLinkFaceLean);
    EXPECT_EQ(leanBy(0.9f * boundary).Frame.Up(), Vec3d::Up()) << "so the link's mapping keeps up up";
    const LinkFace leaning = leanBy(1.1f * boundary);
    EXPECT_NEAR(leaning.Frame.Up().Y, std::cos(1.1f * boundary), kNear);
    EXPECT_FALSE(leaning.FloorOrCeiling);
}

// A face within the lean a wall may have of horizontal is a floor or ceiling and keeps its true normal,
// so the opening lies in the face; past it the face is a slope.
TEST(LinkAuthoring, AFaceWithinTheWallsLeanOfHorizontalIsAFloorOrCeilingAndPastItASlope)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId slab = scene.CreateBrush({ 0, 0, 0 }, { 2, 0.5f, 3 });
    const float boundary = std::asin(kLinkFaceLean);
    for (const Vec3d looks : { Vec3d{ 0, 1, 0 }, Vec3d{ 0, -1, 0 } })
        for (const float side : { -1.0f, 1.0f })
        {
            const auto faceLeaningBy = [&](float radians) {
                const Quatf lean = Quatf::FromAxisAngle(Vec3d{ 0, 0, 1 }, side * radians);
                scene.SetWorldTransform(slab, Transform3f{ Vec3d{ 0, 0, 0 }, lean, Vec3d::One() });
                scene.RefreshDerivedTransforms();
                return *LinkFaceOf(scene, slab, FaceLooking(scene, slab, looks), Vec3d{ 1, 0, 0 });
            };
            const LinkFace inside = faceLeaningBy(0.95f * boundary);
            EXPECT_TRUE(inside.FloorOrCeiling);
            const Vec3d awayFromAir = inside.Frame.Rotation.RotateVector(Vec3d::Backward());
            EXPECT_NEAR(awayFromAir.Y, -looks.Y * std::cos(0.95f * boundary), kNear)
                << "a floor keeps its true normal";
            EXPECT_NEAR(inside.Frame.Up().Dot(awayFromAir), 0.0f, kNear) << "the top lies in the face";

            const LinkFace outside = faceLeaningBy(1.05f * boundary);
            EXPECT_FALSE(outside.FloorOrCeiling);
            EXPECT_NEAR(outside.Frame.Up().Y, std::sin(1.05f * boundary), kNear) << "uphill";
        }
}

TEST(LinkAuthoring, AFloorWithAVertexNudgedKeepsTheOpeningOfTheFlatOne)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId slab = scene.CreateBrush({ 0, 0, 0 }, { 0.5f, 0.25f, 0.5f });
    scene.RefreshDerivedTransforms();
    const std::uint32_t top = FaceLooking(scene, slab, { 0, 1, 0 });
    const std::vector<Vec3d> hints{ { 1, 0, 0 }, { 0.9f, 0.4f, 0.1f }, { 0, 0, -1 }, { -0.2f, 0, 1 } };
    const auto openings = [&] {
        std::vector<ApertureFit> fits;
        for (const Vec3d& hint : hints)
        {
            const LinkFace face = *LinkFaceOf(scene, slab, top, hint);
            EXPECT_TRUE(face.FloorOrCeiling);
            fits.push_back(FitApertureToFace(face, { 0.25f, 0.25f }));
        }
        return fits;
    };
    const std::vector<ApertureFit> flat = openings();

    constexpr float kNudge = 0.005f;
    BrushMesh nudged = *scene.TryGetBrushMesh(slab);
    for (const std::uint32_t index : nudged.Faces[top].Loop)
        if (nudged.Vertices[index].Position.X > 0.0f && nudged.Vertices[index].Position.Z > 0.0f)
            nudged.Vertices[index].Position.Y += kNudge;
    scene.SetBrushMesh(slab, nudged);
    scene.RefreshDerivedTransforms();

    const std::vector<ApertureFit> moved = openings();
    for (std::size_t i = 0; i < hints.size(); ++i)
    {
        SCOPED_TRACE("hint " + std::to_string(i));
        EXPECT_NEAR((moved[i].Frame.Position - flat[i].Frame.Position).Magnitude(), 0.0f, 2.0f * kNudge);
        EXPECT_NEAR(moved[i].Frame.Up().Dot(flat[i].Frame.Up()), 1.0f, 1.0e-3f);
    }
}

// A square face's edges tie, and so does a hint halfway between two of them: the answer, in the brush's
// own terms, must not depend on how the brush is turned.
TEST(LinkAuthoring, EdgesThatTieGiveOneSteadyTop)
{
    LoggingProvider logging;
    EditorDocument document(logging);
    EditorScene& scene = document.GetScene();
    const EntityId slab = scene.CreateBrush({ 0, 0, 0 }, { 1.5f, 0.25f, 1.5f });
    const auto topAt = [&](float yaw, float sign, const std::optional<Vec3d>& hintInBrush) {
        const Quatf turn = Quatf::FromAxisAngle(Vec3d::Up(), yaw);
        scene.SetWorldTransform(slab, Transform3f{ Vec3d{ 0, 0, 0 }, turn, Vec3d::One() });
        scene.RefreshDerivedTransforms();
        const std::optional<Vec3d> hint =
            hintInBrush ? std::optional(turn.RotateVector(*hintInBrush)) : std::nullopt;
        const Vec3d top = LinkFaceOf(scene, slab, FaceLooking(scene, slab, { 0, sign, 0 }), hint)->Frame.Up();
        return turn.Conjugate().RotateVector(top);
    };
    const std::optional<Vec3d> halfway = Vec3d{ 1, 0, 1 }.Normalized();
    for (const float sign : { 1.0f, -1.0f })
        for (const std::optional<Vec3d>& hint : { std::optional<Vec3d>(), halfway })
        {
            const Vec3d reference = topAt(0.0f, sign, hint);
            EXPECT_NEAR(std::abs(reference.X) + std::abs(reference.Z), 1.0f, kNear) << "along an edge";
            for (const float yaw : { 0.1f, 0.7f, 1.3f, 2.2f, 2.9f, -0.4f })
                EXPECT_NEAR((topAt(yaw, sign, hint) - reference).Magnitude(), 0.0f, kNear) << "yaw " << yaw;
        }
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
