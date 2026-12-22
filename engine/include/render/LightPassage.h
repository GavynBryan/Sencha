#pragma once

#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>

// The way a light carried through a link takes: out of the light's room by one opening and into the lit room by
// the other. docs/renderer/linked-lights.md, "What blocks an image".
struct LightPassage
{
    Transform3f LightsRoomToLitRoom{};
    // In front of the opening the light enters by, in the light's room, and in front of the one it leaves by, in
    // the lit room. Each stands off its opening by the half thickness of the slab a wall there is cut at
    // (OpeningCut), so such a wall never shadows its own opening.
    Plane EntryFrontInLightsRoom{};
    Plane ExitFrontInLitRoom{};
};

[[nodiscard]] LightPassage MakeLightPassage(const ApertureFrame& entryOpening, const ApertureFrame& exitOpening,
                                            const Transform3f& lightsRoomToLitRoom);

// Folds in what makes the shadow of a light carried this way differ from the same light carried another: where
// the link stands and faces, so a link that moves draws its images again whatever their update policy.
void HashLightPassage(std::uint64_t& hash, const LightPassage& passage);
