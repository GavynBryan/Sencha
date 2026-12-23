#pragma once

#include <gameplay_tags/GameplayTagId.h>
#include <spatial/acoustic/AcousticMaterialsData.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

class GameplayTagRegistry;
class World;

// A resource of the World: what content says each surface does to sound.
class AcousticMaterials
{
public:
    // Replaces what `path` declared before. A tag not in `tags` is reported and its row left out. Of several
    // assets that answer to one surface, the first by path counts. Every tag has to be in `tags` by now.
    void Declare(std::string_view path, const AcousticMaterialsDeclaration& declaration, const GameplayTagRegistry& tags,
                 std::vector<std::string>& errors);

    // An ordinary wall's when content says nothing of the surface, or it has none.
    [[nodiscard]] const AcousticMaterial& Of(GameplayTagId surface) const;
    // Another number after every change.
    [[nodiscard]] std::uint64_t Version() const { return Changes; }

private:
    struct Row
    {
        GameplayTagId Surface; // none answers to every surface
        AcousticMaterial Material;
    };

    [[nodiscard]] AcousticMaterial FirstThatAnswers(GameplayTagId surface, const GameplayTagRegistry& tags) const;

    std::map<std::string, std::vector<Row>, std::less<>> ByPath;
    std::vector<AcousticMaterial> ByTag{ AcousticMaterial{} }; // by the id's value; first, that of a surface without a name
    std::uint64_t Changes = 0;
};

// Those of the World, or ordinary walls everywhere when it has none.
[[nodiscard]] const AcousticMaterials& AcousticMaterialsOf(const World& world);
