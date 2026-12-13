#include "authoring/BrushModifierRows.h"

ModifierKindText ModifierText(const SubtractModifier&)
{
    return { .Label = "Subtract", .Description = "Cuts this brush's shape out of the solid brushes it overlaps" };
}

std::string ModifierSummary(const SubtractModifier&)
{
    return {};
}

std::vector<PropertyNode> ModifierFields(const std::string&, const SubtractModifier&)
{
    return {};
}

bool SetModifierField(SubtractModifier&, std::string_view, std::string_view)
{
    return false;
}
