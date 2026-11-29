#pragma once

#include "render/EditorLineSegment.h"

#include <math/geometry/3d/Aabb3d.h>

#include <cstddef>
#include <optional>
#include <vector>

struct ParticleEffect;
struct ParticleEmitterFrame;

struct ParticlePreviewMarkSettings
{
    bool Ground = true;
    bool Shapes = true;
    bool Bounds = true;
    // Drawn brighter than the others.
    std::optional<std::size_t> Emitter = {};
    float WidthPx = 1.5f;
};

// What the preview draws over its particles, in world space: the ground, where
// each emitting emitter spawns and which way it sends its particles, the
// emitter's axes, and what the particles cover.
[[nodiscard]] std::vector<EditorLineSegment> ParticlePreviewMarks(const ParticleEffect& effect,
                                                                  const ParticleEmitterFrame& frame,
                                                                  const Aabb3d& bounds,
                                                                  const ParticlePreviewMarkSettings& settings);
