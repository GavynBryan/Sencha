#include "AcousticLines.h"

#include "EditorTheme.h"

#include <spatial/acoustic/AcousticZone.h>

#include <algorithm>
#include <cstddef>

namespace
{
constexpr float kNodeArmMetres = 0.25f;
constexpr float kNormalTickMetres = 0.5f;

void AppendNode(const Vec3d& centre, std::vector<EditorLineSegment>& lines)
{
    for (const Vec3d& arm : { Vec3d(kNodeArmMetres, 0.0f, 0.0f), Vec3d(0.0f, kNodeArmMetres, 0.0f),
                              Vec3d(0.0f, 0.0f, kNodeArmMetres) })
        lines.push_back({ centre - arm, centre + arm, EditorTheme::AcousticNode, EditorTheme::OverlayLinePixels * 2.0f });
}

Vec4 OpenColor(const AcousticOpening& opening)
{
    const float rectangle = 4.0f * opening.Frame.HalfExtents.X * opening.Frame.HalfExtents.Y;
    const float open = rectangle > 0.0f ? std::clamp(opening.Area / rectangle, 0.0f, 1.0f) : 0.0f;
    return Vec4::Lerp(EditorTheme::AcousticNearlyShut, EditorTheme::AcousticOpen, open);
}

void AppendOpening(const AcousticOpening& opening, std::vector<EditorLineSegment>& lines)
{
    const ApertureFrame& frame = opening.Frame;
    const Vec3d right = frame.Right * frame.HalfExtents.X;
    const Vec3d up = frame.Up * frame.HalfExtents.Y;
    const Vec3d corners[] = { frame.Origin - right - up, frame.Origin + right - up, frame.Origin + right + up,
                              frame.Origin - right + up };
    const Vec4 color = OpenColor(opening);
    const float width = EditorTheme::OverlayLinePixels * 2.0f;
    for (std::size_t i = 0; i < std::size(corners); ++i)
        lines.push_back({ corners[i], corners[(i + 1) % std::size(corners)], color, width });
    lines.push_back({ frame.Origin, frame.Origin + frame.Normal * kNormalTickMetres, color, width });
}
} // namespace

std::vector<EditorLineSegment> AcousticLines(const AcousticZone& zone)
{
    std::vector<EditorLineSegment> lines;
    for (const AcousticNode& node : zone.Nodes)
        AppendNode(node.Centre, lines);
    for (const AcousticOpening& opening : zone.Openings)
    {
        AppendOpening(opening, lines);
        for (const std::uint32_t node : { opening.NodeA, opening.NodeB })
            lines.push_back({ zone.Nodes[node].Centre, opening.Frame.Origin, EditorTheme::AcousticNode,
                              EditorTheme::OverlayLinePixels });
    }
    return lines;
}
