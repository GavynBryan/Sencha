#pragma once

#include <particles/ParticleEffect.h>
#include <render/extract/ParticleExtraction.h>

#include <array>
#include <vector>

// A ribbon's records as the draw reads them from the extracted stream.
namespace ribbon_stream
{
inline Vec3d PositionOf(const ParticleRenderInstance& instance)
{
    return Vec3d(instance.Position[0], instance.Position[1], instance.Position[2]);
}

inline bool IsJoint(const ParticleRenderInstance& instance)
{
    return (instance.Appearance >> 28 & 3u) == static_cast<std::uint32_t>(ParticleQuadShape::Ribbon);
}

inline bool EndsStrip(const ParticleRenderInstance& instance)
{
    return (instance.Appearance & kParticleRibbonEnds) != 0;
}

// The segments particle_billboard.vert.glsl draws from the stream: one from
// each ribbon joint that does not end its strip to the record after it.
inline std::vector<std::array<Vec3d, 2>> Segments(const ParticleRenderFrame& frame)
{
    std::vector<std::array<Vec3d, 2>> segments;
    for (std::size_t k = 0; k + 1 < frame.Instances.size(); ++k)
        if (IsJoint(frame.Instances[k]) && !EndsStrip(frame.Instances[k]))
            segments.push_back({ PositionOf(frame.Instances[k]), PositionOf(frame.Instances[k + 1]) });
    return segments;
}
} // namespace ribbon_stream
