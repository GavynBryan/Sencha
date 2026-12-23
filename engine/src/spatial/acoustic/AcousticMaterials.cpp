#include <spatial/acoustic/AcousticMaterials.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <gameplay_tags/TagRows.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

void AcousticMaterials::Declare(std::string_view path, const AcousticMaterialsDeclaration& declaration,
                                const GameplayTagRegistry& tags, std::vector<std::string>& errors)
{
    std::vector<Row> rows;
    for (const AcousticMaterialRow& row : declaration.Surfaces)
    {
        const std::optional<GameplayTagId> surface = FindTagOfRow(tags, row.Surface);
        if (!surface)
            errors.push_back(std::format("{}: no gameplay tag '{}'", path, row.Surface));
        else
            rows.push_back({ *surface,
                             { .Absorbs = row.Absorbs,
                               .AbsorbsHighs = std::max(row.Absorbs, row.AbsorbsHighs),
                               .DecibelsPerSolid = row.DecibelsPerSolid,
                               .DecibelsPerMetre = row.DecibelsPerMetre } });
    }
    ByPath.insert_or_assign(std::string(path), std::move(rows));

    ByTag.clear();
    for (std::uint32_t value = 0; value <= tags.Size(); ++value)
        ByTag.push_back(FirstThatAnswers(GameplayTagId{ value }, tags));
    ++Changes;
}

AcousticMaterial AcousticMaterials::FirstThatAnswers(GameplayTagId surface, const GameplayTagRegistry& tags) const
{
    for (const auto& [path, rows] : ByPath)
        for (const Row& row : rows)
            if (TagRowAnswers(tags, row.Surface, surface))
                return row.Material;
    return {};
}

const AcousticMaterial& AcousticMaterials::Of(GameplayTagId surface) const
{
    return ByTag[surface.Value < ByTag.size() ? surface.Value : 0];
}

const AcousticMaterials& AcousticMaterialsOf(const World& world)
{
    static const AcousticMaterials ordinary;
    const AcousticMaterials* declared = world.TryGetResource<AcousticMaterials>();
    return declared != nullptr ? *declared : ordinary;
}
