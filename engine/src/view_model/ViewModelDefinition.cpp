#include <view_model/ViewModelDefinition.h>

#include <algorithm>
#include <format>

std::string ViewModelDefinition::Finish(ViewModelDefinition& definition)
{
    const std::vector<ViewModelPlacement>& placements = definition.Placements;
    if (placements.empty())
        return "a view model is held at least one way: give it a placement";
    for (auto placement = placements.begin(); placement != placements.end(); ++placement)
    {
        if (placement->Name.empty())
            return "a placement is named";
        if (std::any_of(placements.begin(), placement,
                        [&](const auto& earlier) { return earlier.Name == placement->Name; }))
            return std::format("two placements are named '{}'", placement->Name);
    }
    return {};
}

const ViewModelPlacement& ViewModelDefinition::PlacementNamed(std::string_view name) const
{
    const auto named = std::find_if(Placements.begin(), Placements.end(),
                                    [&](const ViewModelPlacement& placement) { return placement.Name == name; });
    return named != Placements.end() ? *named : Placements.front();
}
