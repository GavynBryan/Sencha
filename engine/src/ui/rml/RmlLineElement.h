#pragma once

#include "RmlShapeElement.h"

// `<line>`: a line through `points` of the element's box, stroked, with an arrow head where one is asked for.
class RmlLineElement final : public RmlShapeElement
{
public:
    using RmlShapeElement::RmlShapeElement;

protected:
    void Draw(Rml::Vector2f size, const RmlShapePaint& paint, Rml::Mesh& out) override;
};
