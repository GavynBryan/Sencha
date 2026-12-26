#pragma once

#include "RmlShapeElement.h"

// `<sector>`: an annular sector filling the element's box, stroked inside its edge.
class RmlSectorElement final : public RmlShapeElement
{
public:
    using RmlShapeElement::RmlShapeElement;

protected:
    void Draw(Rml::Vector2f size, const RmlShapePaint& paint, Rml::Mesh& out) override;
};
