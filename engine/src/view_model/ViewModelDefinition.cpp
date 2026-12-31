#include <view_model/ViewModelDefinition.h>

#include <algorithm>
#include <format>

namespace
{
    std::string FinishModes(const ViewModelDefinition& definition)
    {
        const std::vector<ViewModelMode>& modes = definition.Modes;
        for (auto mode = modes.begin(); mode != modes.end(); ++mode)
        {
            if (mode->Mode.empty())
                return "a mode's materials name the mode";
            if (std::any_of(modes.begin(), mode, [&](const auto& earlier) { return earlier.Mode == mode->Mode; }))
                return std::format("mode '{}' is given materials twice", mode->Mode);
            if (mode->Materials.size() != definition.Materials.size())
                return std::format("mode '{}' gives {} materials, and the model is drawn with {}", mode->Mode,
                                   mode->Materials.size(), definition.Materials.size());
        }
        return {};
    }
}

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
    return FinishModes(definition);
}

const ViewModelPlacement& ViewModelDefinition::PlacementNamed(std::string_view name) const
{
    const auto named = std::find_if(Placements.begin(), Placements.end(),
                                    [&](const ViewModelPlacement& placement) { return placement.Name == name; });
    return named != Placements.end() ? *named : Placements.front();
}

const std::vector<std::string>& ViewModelDefinition::MaterialsIn(std::string_view mode) const
{
    const auto named = std::find_if(Modes.begin(), Modes.end(), [&](const ViewModelMode& in) { return in.Mode == mode; });
    return named != Modes.end() ? named->Materials : Materials;
}
