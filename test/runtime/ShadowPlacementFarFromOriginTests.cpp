#include "LinkedViewTestScene.h"

#include <render/LightGpuTypes.h>
#include <render/LightImageShadow.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// Where the shadow maps put a surface kilometres from the origin, against where it is:
// docs/renderer/shadows.md, "Far from the origin".
namespace
{
using LinkedViewTestScene::Aperture;
using LinkedViewTestScene::Pose;

Mat4d WidenToDouble(const Mat4& matrix)
{
    Mat4d result;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            result[row][column] = matrix[row][column];
    return result;
}

// A light's map as the renderer builds it where the light stands (`Placed`), and as it would build it for the
// same light at the origin (`AtLight`). AtLight * (x - Light) sums nothing large, so it is the reference.
struct ShadowMap
{
    Mat4 Placed;
    Mat4 AtLight;
    Vec3d Light;
    // A texel's width a metre from the light, and how far a receiver is moved along its normal.
    double TexelPerMetre = 0.0;
    double NormalOffset = 0.0;
    // A point light's receivers are placed by their way from the light, not through a matrix.
    bool PlacesReceiversByDirection = false;
};

// How far a point lands from where it is, along the ray from the light in metres and across it in texels.
struct PlacementError
{
    double AlongRay = 0.0;
    double AcrossTexels = 0.0;

    void Widen(const PlacementError& other)
    {
        AlongRay = std::max(AlongRay, other.AlongRay);
        AcrossTexels = std::max(AcrossTexels, other.AcrossTexels);
    }
};

PlacementError PlacementErrorBetween(const ShadowMap& map, const Vec3dd& placed, const Vec3dd& exact)
{
    const double distance = exact.Magnitude();
    const Vec3dd ray = exact / distance;
    const Vec3dd error = placed - exact;
    const double along = error.Dot(ray);
    return PlacementError{ std::abs(along), (error - ray * along).Magnitude() / (map.TexelPerMetre * distance) };
}

// The point AtLight projects to `clip`, measured from the light.
Vec3dd UnprojectFromLight(const ShadowMap& map, const Vec4& clip)
{
    const Vec4d ndc(static_cast<double>(clip.X) / clip.W, static_cast<double>(clip.Y) / clip.W,
                    static_cast<double>(clip.Z) / clip.W, 1.0);
    const Vec4d point = WidenToDouble(map.AtLight).Inverse() * ndc;
    return Vec3dd(point.X / point.W, point.Y / point.W, point.Z / point.W);
}

bool InMap(const ShadowMap& map, const Vec3dd& fromLight)
{
    const Vec4d clip = WidenToDouble(map.AtLight) * Vec4d(fromLight.X, fromLight.Y, fromLight.Z, 1.0);
    if (!(clip.W > 0.0))
        return false;
    const double x = clip.X / clip.W, y = clip.Y / clip.W, z = clip.Z / clip.W;
    return std::abs(x) <= 1.0 && std::abs(y) <= 1.0 && z >= 0.0 && z <= 1.0;
}

// A surface point as the forward pass places it in the map: shadow_sampling.glsli, PlaceInSpotShadow and
// PlaceInPointShadow. The point is what the fragment's 32-bit world position holds.
std::optional<PlacementError> ReceiverError(const ShadowMap& map, const Vec3d& surface, const Vec3d& normal)
{
    const Vec3d receiver = surface + normal * static_cast<float>(map.NormalOffset);
    const Vec3dd exact = surface.As<double>() + normal.As<double>() * map.NormalOffset - map.Light.As<double>();
    if (!InMap(map, exact))
        return std::nullopt;
    if (map.PlacesReceiversByDirection)
        return PlacementErrorBetween(map, (receiver - map.Light).As<double>(), exact);
    const Vec4 clip = map.Placed * Vec4(receiver.X, receiver.Y, receiver.Z, 1.0f);
    return PlacementErrorBetween(map, UnprojectFromLight(map, clip), exact);
}

// A mesh vertex as the shadow depth pass places it: shadow_depth.vert.glsl, ViewProjection * world * position,
// whichever way a compiler pairs the products.
std::optional<PlacementError> CasterError(const ShadowMap& map, const Transform3f& world, const Vec3d& vertex)
{
    const Mat4 worldMatrix = world.ToMat4();
    const Vec4d exactWorld = WidenToDouble(worldMatrix) * Vec4d(vertex.X, vertex.Y, vertex.Z, 1.0);
    const Vec3dd exact = Vec3dd(exactWorld.X, exactWorld.Y, exactWorld.Z) - map.Light.As<double>();
    if (!InMap(map, exact))
        return std::nullopt;
    const Vec4 local(vertex.X, vertex.Y, vertex.Z, 1.0f);
    const Vec4 matricesFirst = (map.Placed * worldMatrix) * local;
    const Vec4 worldFirst = map.Placed * (worldMatrix * local);
    PlacementError error = PlacementErrorBetween(map, UnprojectFromLight(map, matricesFirst), exact);
    error.Widen(PlacementErrorBetween(map, UnprojectFromLight(map, worldFirst), exact));
    return error;
}

// A floor of metre tiles a tenth of a metre thick, its top at height 0, and a turned post standing on it.
struct Figure
{
    std::vector<Transform3f> Boxes;
    std::vector<Vec3d> FloorPoints;
};

Figure TiledFloorWithPostAt(const Vec3d& origin)
{
    Figure figure;
    for (int x = -6; x <= 6; ++x)
        for (int z = -6; z <= 6; ++z)
        {
            const Vec3d tile = origin + Vec3d(static_cast<float>(x), -0.05f, static_cast<float>(z));
            figure.Boxes.push_back(Transform3f(tile, Quatf::Identity(), Vec3d(1.0f, 0.1f, 1.0f)));
            for (const float inside : { -0.37f, 0.0f, 0.29f })
                figure.FloorPoints.push_back(origin + Vec3d(x + inside, 0.0f, z - inside * 0.5f));
        }
    figure.Boxes.push_back(Transform3f(origin + Vec3d(0.6f, 1.0f, -1.7f), Quatf::FromAxisAngle(Vec3d::Up(), 0.4f),
                                       Vec3d(0.3f, 2.0f, 0.3f)));
    return figure;
}

constexpr std::array kUnitCubeCorners{ Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, -0.5f, -0.5f), Vec3d(-0.5f, 0.5f, -0.5f),
                                       Vec3d(0.5f, 0.5f, -0.5f),   Vec3d(-0.5f, -0.5f, 0.5f), Vec3d(0.5f, -0.5f, 0.5f),
                                       Vec3d(-0.5f, 0.5f, 0.5f),   Vec3d(0.5f, 0.5f, 0.5f) };

struct MapErrors
{
    PlacementError Receivers;
    PlacementError Casters;
    int ReceiversInMap = 0;
    int CasterVerticesInMap = 0;
    double NormalOffset = 0.0;
};

MapErrors WorstPlacementErrors(const std::vector<ShadowMap>& maps, const Figure& figure)
{
    MapErrors errors;
    for (const ShadowMap& map : maps)
    {
        errors.NormalOffset = map.NormalOffset;
        for (const Vec3d& point : figure.FloorPoints)
            if (const std::optional<PlacementError> error = ReceiverError(map, point, Vec3d::Up()))
            {
                errors.Receivers.Widen(*error);
                ++errors.ReceiversInMap;
            }
        for (const Transform3f& box : figure.Boxes)
            for (const Vec3d& corner : kUnitCubeCorners)
                if (const std::optional<PlacementError> error = CasterError(map, box, corner))
                {
                    errors.Casters.Widen(*error);
                    ++errors.CasterVerticesInMap;
                }
    }
    return errors;
}

// A distance from the origin, off every axis so that no coordinate is round.
Vec3d FarOriginOffset(float distance)
{
    return Vec3d(distance * 0.6f + 0.37f, 0.0f, -distance * 0.8f - 0.61f);
}

std::vector<ShadowMap> SpotMapsAt(const Vec3d& origin)
{
    SpotLightComponent light{};
    light.CastShadows = true;
    const Transform3f pose = Pose(origin + Vec3d(0.0f, 4.0f, 1.0f), 0.0f, -60.0f);
    const SpotShadowView placed = MakeSpotShadowView(pose, light, 1.0f);
    const Transform3f atOrigin(Vec3d::Zero(), pose.Rotation, Vec3d::One());
    const SpotShadowView atLight = MakeSpotShadowView(atOrigin, light, 1.0f);
    return { ShadowMap{ .Placed = placed.ViewProjection,
                        .AtLight = atLight.ViewProjection,
                        .Light = pose.Position,
                        .TexelPerMetre = placed.SamplingParams.X / light.Range,
                        .NormalOffset = placed.SamplingParams.X * placed.SamplingParams.Z } };
}

std::vector<ShadowMap> PointMapsAt(const Vec3d& origin)
{
    PointLightComponent light{};
    light.CastShadows = true;
    const Vec3d position = origin + Vec3d(0.3f, 3.0f, -0.4f);
    const float nearPlane = LightShadowNearPlane(light.Range);
    const double texelAtFar = 2.0 * light.Range / kPointShadowFaceExtent;
    std::vector<ShadowMap> maps;
    for (std::uint32_t face = 0; face < kPointShadowFaceCount; ++face)
        maps.push_back(ShadowMap{ .Placed = MakePointShadowFaceViewProjection(position, face, nearPlane, light.Range),
                                  .AtLight =
                                      MakePointShadowFaceViewProjection(Vec3d::Zero(), face, nearPlane, light.Range),
                                  .Light = position,
                                  .TexelPerMetre = 2.0 / kPointShadowFaceExtent,
                                  .NormalOffset = texelAtFar * light.ShadowBiasScale,
                                  .PlacesReceiversByDirection = true });
    return maps;
}

// A point light carried 2 m behind a link's far end, which stands upright over the floor facing -Z.
std::vector<ShadowMap> LightImageMapsAt(const Vec3d& origin)
{
    PointLightComponent light{};
    light.CastShadows = true;
    const ApertureFrame far = Aperture(origin + Vec3d(0.0f, 1.3f, 2.0f), 0.0f, Vec2d(1.5f, 1.2f));
    const GpuLightImage image = *WithoutSteepLight(
        *MakeGpuLightImage(MakePointGpuLight(origin + Vec3d(0.4f, 2.6f, 4.0f), light), far));
    GpuLightImage atOrigin = image;
    atOrigin.Light.PositionRange = Vec4(0.0f, 0.0f, 0.0f, image.Range());
    const LightShadowSettings settings = *LightShadowSettingsOf(light, 1.0f);
    const SpotShadowView placed = MakeLightImageShadowView(image, settings);
    return { ShadowMap{ .Placed = placed.ViewProjection,
                        .AtLight = MakeLightImageShadowView(atOrigin, settings).ViewProjection,
                        .Light = image.Position(),
                        .TexelPerMetre = placed.SamplingParams.X / image.Range(),
                        .NormalOffset = placed.SamplingParams.X * placed.SamplingParams.Z } };
}

// The most a surface may be misplaced at a distance from the origin: along the ray, as a share of the offset
// along its normal that keeps it from shadowing itself (receiver and caster together, since each errs on its
// own), and across it in texels.
struct Bound
{
    float Distance;
    double ShareOfNormalOffset;
    double Texels;
};

// One and a half to three times the worst of the three lights at each distance, and a third more at 50 km:
// docs/renderer/shadows.md, "Far from the origin".
constexpr std::array kBounds{ Bound{ 0.0f, 0.001, 0.01 }, Bound{ 2000.0f, 0.02, 0.03 }, Bound{ 10000.0f, 0.1, 0.2 },
                              Bound{ 50000.0f, 0.4, 0.6 } };

void ExpectPlacedWithinBounds(std::vector<ShadowMap> (*mapsAt)(const Vec3d&))
{
    for (const Bound& bound : kBounds)
    {
        const Vec3d origin = FarOriginOffset(bound.Distance);
        const MapErrors errors = WorstPlacementErrors(mapsAt(origin), TiledFloorWithPostAt(origin));
        EXPECT_GT(errors.ReceiversInMap, 50) << bound.Distance << " m";
        EXPECT_GT(errors.CasterVerticesInMap, 20) << bound.Distance << " m";
        EXPECT_LT(errors.Receivers.AlongRay + errors.Casters.AlongRay, bound.ShareOfNormalOffset * errors.NormalOffset)
            << bound.Distance << " m";
        EXPECT_LT(errors.Receivers.AcrossTexels, bound.Texels) << bound.Distance << " m";
        EXPECT_LT(errors.Casters.AcrossTexels, bound.Texels) << bound.Distance << " m";
    }
}
} // namespace

TEST(ShadowPlacementFarFromOrigin, ASpotLightsMapPlacesASurfaceWhereItIs)
{
    ExpectPlacedWithinBounds(SpotMapsAt);
}

TEST(ShadowPlacementFarFromOrigin, APointLightsCubePlacesASurfaceWhereItIs)
{
    ExpectPlacedWithinBounds(PointMapsAt);
}

TEST(ShadowPlacementFarFromOrigin, ACarriedLightsMapPlacesASurfaceWhereItIs)
{
    ExpectPlacedWithinBounds(LightImageMapsAt);
}
