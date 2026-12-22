#pragma once

#include "LinkedViewTestScene.h"

#include <render/LightImageSelection.h>
#include <render/PointLightComponent.h>

// Two rooms a link joins, and the lights the light image tests carry between them.
namespace LightImageTestScene
{
using LinkedViewTestScene::Aperture;

inline constexpr StoragePartitionId kRoom{ 3 };
inline constexpr StoragePartitionId kHall{ 4 };
inline constexpr StoragePartitionId kCellar{ 5 };

// In the room facing +Z, and in the hall facing -Z: light three metres in front of the
// first has its image three metres behind the second.
inline const ApertureFrame kRoomEnd = Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f);
inline const ApertureFrame kHallEnd = Aperture(Vec3d{ 40.0f, 1.5f, 0.0f }, 0.0f);
inline const Vec3d kInFrontOfRoomEnd{ 0.0f, 1.5f, 3.0f };
inline const Vec3d kInFrontOfHallEnd{ 40.0f, 1.5f, -3.0f };

inline LightImageWay Way(const ApertureFrame& near, const ApertureFrame& far, bool authored = false)
{
    return LightImageWay{ .Link = LinkId{ 1 },
                          .Near = near,
                          .Far = far,
                          .Mapping = ApertureMapping(near, far),
                          .SourcePartition = kRoom,
                          .FarPartition = kHall,
                          .Authored = authored };
}

inline PointLightComponent PointOf(float range = 10.0f, float intensity = 1.0f)
{
    PointLightComponent light{};
    light.Range = range;
    light.Intensity = intensity;
    return light;
}
} // namespace LightImageTestScene
