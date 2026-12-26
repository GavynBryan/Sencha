#pragma once

#include "../CoverageMesh.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/Geometry.h>
#include <RmlUi/Core/Mesh.h>

// What a shape is painted with: the properties documents give it, as they are now.
struct RmlShapePaint
{
    Rml::Colourb Fill;
    Rml::Colourb Stroke;
    float StrokeWidth = 0.0f;
    float Opacity = 1.0f;
};

// An element that draws a shape in its box, made again only when its size, its attributes or its paint
// change (docs/ui/architecture.md §7).
class RmlShapeElement : public Rml::Element
{
public:
    explicit RmlShapeElement(const Rml::String& name)
        : Rml::Element(name)
    {
    }

    // Adds the paint's properties and every shape there is. Once per initialisation of the document engine,
    // after it.
    static void RegisterAll();

protected:
    // One pixel of antialiasing across every edge.
    static constexpr float kFeather = 1.0f;

    virtual void Draw(Rml::Vector2f size, const RmlShapePaint& paint, Rml::Mesh& out) = 0;
    static void AppendPainted(const CoverageMesh& shape, Rml::Colourb colour, float opacity, Rml::Mesh& out);

    void OnRender() final;
    void OnAttributeChange(const Rml::ElementAttributes& changed) override;
    void OnPropertyChange(const Rml::PropertyIdSet& changed) override;

private:
    [[nodiscard]] RmlShapePaint PaintNow();

    Rml::Geometry Shape;
    Rml::Vector2f DrawnSize{ -1.0f, -1.0f };
    bool Dirty = true;
};
