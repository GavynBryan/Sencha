#include <render/ReflectedContent.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace
{
// A room with a lamp that casts a shadow, a spot lamp, a second zone, and the picture's own place.
struct Room
{
    Aabb3d Box = Aabb3d::FromCenterHalfExtent(Vec3d::Zero(), Vec3d(4.0f, 2.0f, 4.0f));
    Vec3d CapturePoint = Vec3d::Zero();
    PointLightComponent Lamp{ .Range = 8.0f, .CastShadows = true };
    SpotLightComponent Spot{ .Range = 8.0f, .CastShadows = true };
    Vec3d LampAt = Vec3d(1.0f, 1.5f, 0.0f);
    bool LampHasItsShadow = true;
    std::uint32_t LampShadowSlot = 0;
    std::vector<ReflectedZone> Zones{ { ZoneId{ 7 }, Aabb3d(Vec3d(-10, 0, -10), Vec3d(10, 4, 10)) } };
    RenderLightSet Settings;
    bool SpotFirst = false;

    [[nodiscard]] std::uint64_t Hash() const
    {
        const RenderEntityKey key{ .Entity = EntityId{ .Index = 1, .Generation = 1 } };
        ReflectedLight lamp{ MakePointLightCandidate(key, LampAt, Lamp, Settings.ShadowSoftness), LampHasItsShadow };
        lamp.Light.Light.ShadowIndex = LampShadowSlot;
        const ReflectedLight spot{ MakeSpotLightCandidate(key, Transform3f(Vec3d(0, 1, 0), Quatf::Identity(), Vec3d::One()),
                                                          Spot, Settings.ShadowSoftness),
                                   true };
        std::vector<ReflectedLight> lights{ lamp, spot };
        if (SpotFirst)
            std::ranges::reverse(lights);
        return HashReflectedContent(Box, CapturePoint, { lights, Zones, Settings });
    }
};

struct Change
{
    std::string Name;
    std::function<void(Room&)> Make;
};

const ReflectedZone kNextDoor{ ZoneId{ 8 }, Aabb3d(Vec3d(10, 0, -10), Vec3d(30, 4, 10)) };
const ReflectedZone kAcrossTheMap{ ZoneId{ 9 }, Aabb3d(Vec3d(500, 0, 0), Vec3d(510, 4, 10)) };
} // namespace

TEST(ReflectedContent, ChangesWithAnythingThePictureShows)
{
    const std::vector<Change> changes{
        { "box", [](Room& room) { room.Box.Max.X += 0.1f; } },
        { "capture point", [](Room& room) { room.CapturePoint.Y += 0.1f; } },
        { "light moved", [](Room& room) { room.LampAt.X += 0.1f; } },
        { "light colour", [](Room& room) { room.Lamp.Color.X *= 0.5f; } },
        { "light intensity", [](Room& room) { room.Lamp.Intensity *= 2.0f; } },
        { "light baked", [](Room& room) { room.Lamp.BakeContribution = LightBakeContribution::Direct; } },
        { "spot cone", [](Room& room) { room.Spot.OuterAngleDegrees += 5.0f; } },
        { "point shadow softness", [](Room& room) { room.Lamp.ShadowSoftness += 1.0f; } },
        { "spot shadow size", [](Room& room) { room.Spot.ShadowResolution = ShadowResolutionTier::High; } },
        { "shadow arrived", [](Room& room) { room.LampHasItsShadow = false; } },
        { "sky", [](Room& room) { room.Settings.AmbientSky.X += 0.1f; } },
        { "ground", [](Room& room) { room.Settings.AmbientGround.X += 0.1f; } },
        { "diffuse wrap", [](Room& room) { room.Settings.DiffuseWrap += 0.1f; } },
        { "least ambient", [](Room& room) { room.Settings.MinAmbient += 0.1f; } },
        { "shadow darkness", [](Room& room) { room.Settings.ShadowDarkness *= 0.5f; } },
        { "shadow bias", [](Room& room) { room.Settings.ShadowBiasConstant += 1.0f; } },
        { "shadow slope bias", [](Room& room) { room.Settings.ShadowBiasSlope += 1.0f; } },
        { "baked light off", [](Room& room) { room.Settings.BakedDirectEnabled = false; } },
        { "baked occlusion off", [](Room& room) { room.Settings.BakedAoEnabled = false; } },
        { "sky off", [](Room& room) { room.Settings.SkyEnabled = false; } },
        { "probes arrived", [](Room& room) { room.Settings.AddProbeVolume(GpuProbeVolume{}); } },
        { "zone arrived", [](Room& room) { room.Zones.push_back(kNextDoor); } },
        { "zone grew", [](Room& room) { room.Zones.front().Bounds.Max.Y += 1.0f; } },
        { "zone left", [](Room& room) { room.Zones.clear(); } },
    };
    const std::uint64_t before = Room{}.Hash();
    for (const Change& change : changes)
    {
        Room room;
        change.Make(room);
        EXPECT_NE(room.Hash(), before) << change.Name;
    }
}

TEST(ReflectedContent, StaysAsItIsWhenThePictureWould)
{
    const std::vector<Change> changes{
        { "nothing", [](Room&) {} },
        { "lights listed the other way", [](Room& room) { room.SpotFirst = true; } },
        { "shadow in another slot", [](Room& room) { room.LampShadowSlot = 3; } },
        { "zone out of sight", [](Room& room) { room.Zones.push_back(kAcrossTheMap); } },
    };
    const std::uint64_t before = Room{}.Hash();
    for (const Change& change : changes)
    {
        Room room;
        change.Make(room);
        EXPECT_EQ(room.Hash(), before) << change.Name;
    }
}

TEST(ReflectedContent, ChangesWithTheShadowSoftnessOfEveryLight)
{
    const Room room;
    RenderLightSet softer;
    softer.ShadowSoftness += 1.0f;
    EXPECT_NE(HashReflectedContent(room.Box, room.CapturePoint, { {}, {}, softer }),
              HashReflectedContent(room.Box, room.CapturePoint, { {}, {}, room.Settings }));
}

TEST(ReflectedContent, DoesNotDependOnTheOrderZonesAreListedIn)
{
    Room room;
    room.Zones.push_back(kNextDoor);
    const std::uint64_t before = room.Hash();
    std::ranges::reverse(room.Zones);
    EXPECT_EQ(room.Hash(), before);
}

TEST(ReflectedContent, LeavesOutALightThatDoesNotReachTheRoom)
{
    Room room;
    room.LampAt = Vec3d(50.0f, 0.0f, 0.0f);
    const std::uint64_t before = room.Hash();
    room.Lamp.Intensity *= 2.0f;
    EXPECT_EQ(room.Hash(), before);
}
