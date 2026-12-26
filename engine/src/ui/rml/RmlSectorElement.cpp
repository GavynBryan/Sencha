#include "RmlSectorElement.h"

#include "../SectorMesh.h"

#include <math/Angle.h>

#include <algorithm>

void RmlSectorElement::Draw(Rml::Vector2f size, const RmlShapePaint& paint, Rml::Mesh& out)
{
    const float outer = std::min(size.x, size.y) * 0.5f;
    SectorShape shape{
        .Center = { size.x * 0.5f, size.y * 0.5f },
        .Outer = outer,
        .Inner = std::clamp(GetAttribute<float>("inner", 0.0f), 0.0f, 1.0f) * outer,
        .Start = ToRadians(GetAttribute<float>("start", 0.0f)),
        .Sweep = ToRadians(std::clamp(GetAttribute<float>("sweep", 360.0f), 0.0f, 360.0f)),
    };
    if (paint.StrokeWidth > 0.0f && paint.Stroke.alpha > 0)
    {
        CoverageMesh edge;
        AppendSectorMesh(shape, kFeather, edge);
        AppendPainted(edge, paint.Stroke, paint.Opacity, out);
        shape.Inset = paint.StrokeWidth;
    }
    if (paint.Fill.alpha > 0)
    {
        CoverageMesh body;
        AppendSectorMesh(shape, kFeather, body);
        AppendPainted(body, paint.Fill, paint.Opacity, out);
    }
}
