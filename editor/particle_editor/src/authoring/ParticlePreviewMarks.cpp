#include "authoring/ParticlePreviewMarks.h"

#include "render/LineShapes.h"

#include <debug/DebugLines.h>
#include <particles/ParticleRuntime.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace
{
const Vec4 kGround(0.12f, 0.14f, 0.18f, 1.0f);
const Vec4 kShape(0.25f, 0.55f, 0.9f, 1.0f);
const Vec4 kShapeDim(0.12f, 0.24f, 0.4f, 1.0f);
const Vec4 kBounds(0.85f, 0.6f, 0.2f, 1.0f);
const Vec4 kAxisX(0.85f, 0.2f, 0.2f, 1.0f);
const Vec4 kAxisY(0.3f, 0.8f, 0.3f, 1.0f);
const Vec4 kAxisZ(0.25f, 0.4f, 0.95f, 1.0f);

constexpr float kGroundHalfSize = 5.0f;
constexpr float kGroundSpacing = 0.5f;
constexpr float kAxisLength = 0.3f;

[[nodiscard]] bool Emits(const ParticleEmitterDefinition& emitter)
{
    return emitter.Rate > 0.0f || emitter.PerMetre > 0.0f || !emitter.Bursts.empty();
}

// How far its fastest particle goes in its first quarter second: a cone drawn
// that long reads as where the emitter sends them.
[[nodiscard]] float ReachOf(const ParticleEmitterDefinition& emitter)
{
    return std::clamp(emitter.Speed.Max * 0.25f, 0.25f, 2.0f);
}

void AppendShape(DebugLineList& lines, const ParticleEmitterDefinition& emitter, const ParticleEmitterFrame& frame,
                 const Vec4& color)
{
    switch (emitter.Shape)
    {
    case ParticleSpawnShape::Point:
        AppendMarker(lines, frame.Origin, 0.15f, color);
        AppendCone(lines, frame.Origin, frame.Axis, std::numbers::pi_v<float>, ReachOf(emitter), color);
        break;
    case ParticleSpawnShape::Sphere:
        AppendCone(lines, frame.Origin, frame.Axis, std::numbers::pi_v<float>, std::max(emitter.Radius, 0.05f), color);
        break;
    case ParticleSpawnShape::Cone:
        AppendCone(lines, frame.Origin, frame.Axis, std::acos(std::clamp(emitter.ConeCosine, -1.0f, 1.0f)),
                   ReachOf(emitter), color);
        break;
    }
}
} // namespace

std::vector<EditorLineSegment> ParticlePreviewMarks(const ParticleEffect& effect, const ParticleEmitterFrame& frame,
                                                    const Aabb3d& bounds, const ParticlePreviewMarkSettings& settings)
{
    std::vector<EditorLineSegment> segments;
    if (settings.Ground)
        AppendFloorGrid(segments, Vec3d::Zero(), kGroundHalfSize, kGroundSpacing, kGround, settings.WidthPx);
    if (settings.Shapes)
    {
        DebugLineList lines;
        for (std::size_t index = 0; index < effect.Emitters.size(); ++index)
            if (Emits(effect.Emitters[index]))
                AppendShape(lines, effect.Emitters[index], frame,
                            !settings.Emitter || settings.Emitter == index ? kShape : kShapeDim);
        AppendDebugLines(segments, lines.Tested(), settings.WidthPx);
        AppendDebugLines(segments, lines.OnTop(), settings.WidthPx);
        const Quatf& turn = frame.Rotation;
        segments.push_back({ frame.Origin, frame.Origin + turn.RotateVector(Vec3d(kAxisLength, 0.0f, 0.0f)), kAxisX,
                             settings.WidthPx * 2.0f });
        segments.push_back({ frame.Origin, frame.Origin + turn.RotateVector(Vec3d(0.0f, kAxisLength, 0.0f)), kAxisY,
                             settings.WidthPx * 2.0f });
        segments.push_back({ frame.Origin, frame.Origin + turn.RotateVector(Vec3d(0.0f, 0.0f, kAxisLength)), kAxisZ,
                             settings.WidthPx * 2.0f });
    }
    if (settings.Bounds && bounds.IsValid())
        AppendBoxEdges(segments, bounds, kBounds, settings.WidthPx);
    return segments;
}
