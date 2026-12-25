#include "RmlShapeElement.h"

#include "RmlLineElement.h"
#include "RmlSectorElement.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Core/PropertyDefinition.h>
#include <RmlUi/Core/RenderManager.h>
#include <RmlUi/Core/StyleSheetSpecification.h>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace
{
Rml::PropertyId FillColor = Rml::PropertyId::Invalid;
Rml::PropertyId StrokeColor = Rml::PropertyId::Invalid;
Rml::PropertyId StrokeWidth = Rml::PropertyId::Invalid;

Rml::PropertyId RegisterProperty(const char* name, const char* initial, const char* parser)
{
    return Rml::StyleSheetSpecification::RegisterProperty(name, initial, false).AddParser(parser).GetId();
}

template <typename Shape>
void RegisterShape(const char* tag)
{
    static Rml::ElementInstancerGeneric<Shape> instancer;
    Rml::Factory::RegisterElementInstancer(tag, &instancer);
}
} // namespace

void RmlShapeElement::RegisterAll()
{
    FillColor = RegisterProperty("fill-color", "transparent", "color");
    StrokeColor = RegisterProperty("stroke-color", "transparent", "color");
    StrokeWidth = RegisterProperty("stroke-width", "0px", "length");
    RegisterShape<RmlSectorElement>("sector");
    RegisterShape<RmlLineElement>("line");
}

void RmlShapeElement::AppendPainted(const CoverageMesh& shape, Rml::Colourb colour, float opacity, Rml::Mesh& out)
{
    const auto base = static_cast<int>(out.vertices.size());
    for (std::size_t i = 0; i < shape.Positions.size(); ++i)
    {
        Rml::Vertex vertex;
        vertex.position = { shape.Positions[i].X, shape.Positions[i].Y };
        vertex.colour = colour.ToPremultiplied(opacity * shape.Coverage[i]);
        out.vertices.push_back(vertex);
    }
    for (const std::uint32_t index : shape.Indices)
        out.indices.push_back(base + static_cast<int>(index));
}

void RmlShapeElement::OnRender()
{
    const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Border);
    if (Rml::RenderManager* render = GetRenderManager(); render != nullptr && (Dirty || size != DrawnSize))
    {
        Dirty = false;
        DrawnSize = size;
        Rml::Mesh mesh;
        Draw(size, PaintNow(), mesh);
        Shape = render->MakeGeometry(std::move(mesh));
    }
    Shape.Render(GetAbsoluteOffset(Rml::BoxArea::Border));
}

void RmlShapeElement::OnAttributeChange(const Rml::ElementAttributes& changed)
{
    Rml::Element::OnAttributeChange(changed);
    Dirty = true;
}

void RmlShapeElement::OnPropertyChange(const Rml::PropertyIdSet& changed)
{
    Rml::Element::OnPropertyChange(changed);
    if (changed.Contains(FillColor) || changed.Contains(StrokeColor) || changed.Contains(StrokeWidth)
        || changed.Contains(Rml::PropertyId::Opacity))
        Dirty = true;
}

RmlShapePaint RmlShapeElement::PaintNow()
{
    const auto colour = [this](Rml::PropertyId property) {
        const Rml::Property* painted = GetProperty(property);
        return painted != nullptr ? painted->Get<Rml::Colourb>() : Rml::Colourb(0, 0, 0, 0);
    };
    const Rml::Property* width = GetProperty(StrokeWidth);
    return { .Fill = colour(FillColor),
             .Stroke = colour(StrokeColor),
             .StrokeWidth = width != nullptr ? std::max(0.0f, ResolveLength(width->GetNumericValue())) : 0.0f,
             .Opacity = GetComputedValues().opacity() };
}
