#include "RmlLineElement.h"

#include "../LineMesh.h"

#include <core/text/ValueText.h>

#include <algorithm>
#include <optional>
#include <string_view>
#include <vector>

namespace
{
// "x,y x,y", each times `unit`. What is not a point is passed over.
std::vector<Vec2d> PointsIn(std::string_view text, Vec2d unit)
{
    std::vector<Vec2d> points;
    while (!text.empty())
    {
        const std::size_t space = std::min(text.find(' '), text.size());
        if (const std::optional<std::vector<double>> point = ParseVector(text.substr(0, space), 2))
            points.push_back({ static_cast<float>((*point)[0]) * unit.X, static_cast<float>((*point)[1]) * unit.Y });
        text.remove_prefix(std::min(space + 1, text.size()));
    }
    return points;
}
} // namespace

void RmlLineElement::Draw(Rml::Vector2f size, const RmlShapePaint& paint, Rml::Mesh& out)
{
    if (paint.StrokeWidth <= 0.0f || paint.Stroke.alpha == 0)
        return;
    const bool ofBox = GetAttribute<Rml::String>("unit", "px") == "box";
    const std::vector<Vec2d> points =
        PointsIn(GetAttribute<Rml::String>("points", ""), ofBox ? Vec2d{ size.x, size.y } : Vec2d{ 1.0f, 1.0f });
    CoverageMesh line;
    AppendLineMesh({ .Points = points, .Width = paint.StrokeWidth, .Head = GetAttribute<float>("head", 0.0f) * paint.StrokeWidth },
                   kFeather, line);
    AppendPainted(line, paint.Stroke, paint.Opacity, out);
}
