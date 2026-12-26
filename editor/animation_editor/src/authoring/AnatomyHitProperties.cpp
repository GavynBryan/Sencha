#include "authoring/AnatomyHitProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnimationPreviewWorkspace.h"

#include "properties/SettingProperties.h"

#include <algorithm>
#include <optional>
#include <utility>

const std::string& AnatomyHitProperties::Region(std::size_t part) const
{
    return Body.Reading().Body.Parts[part].Shapes[Body.PickedShape()].Region;
}

std::vector<RegionChoice> AnatomyHitProperties::Regions(std::size_t part) const
{
    return RegionChoices(Body.Subject.KnownRegions(), Body.Workspace.Tags.Names(), Region(part));
}

std::vector<PropertyNode> AnatomyHitProperties::Nodes() const
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!part || Body.Reading().Body.Parts[*part].Shapes.empty())
        return {};
    const std::vector<RegionChoice> regions = Regions(*part);
    std::vector<std::string_view> texts;
    for (const RegionChoice& region : regions)
        texts.push_back(region.Text);
    const auto current = std::ranges::find(regions, Region(*part), &RegionChoice::Tag);
    return { ChoiceProperty("region", "A hit counts as", texts, static_cast<std::size_t>(current - regions.begin()),
                            "What the game is told was hit, on this shape. A plain hit lands like any other: it has no "
                            "name of its own.") };
}

PropertyEditResult AnatomyHitProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!part || key != "region")
        return PropertyEditResult::Gone;
    const AnatomyData& body = Body.Reading().Body;
    if (body.Parts[*part].Shapes.empty())
        return PropertyEditResult::Refused;
    const std::vector<RegionChoice> regions = Regions(*part);
    const auto chosen = std::ranges::find(regions, value, &RegionChoice::Text);
    if (chosen == regions.end())
        return PropertyEditResult::Refused;
    return Body.Editing.Step(CountHitsAs(Body.Character(), body, *part, Body.PickedShape(), chosen->Tag, Body.Sides))
             ? PropertyEditResult::Applied
             : PropertyEditResult::Refused;
}
