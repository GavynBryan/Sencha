#include <spatial/acoustic/AcousticMaterialsData.h>

#include <gameplay_tags/TagRows.h>

#include <format>

static_assert(DataTypeDefinition<AcousticMaterialsDeclaration>::TypeName == kAcousticMaterialsType);

std::string AcousticMaterialsDeclaration::Finish(AcousticMaterialsDeclaration& declaration)
{
    if (declaration.Surfaces.empty())
        return "it says nothing of any surface";
    std::vector<std::string_view> above;
    for (const AcousticMaterialRow& row : declaration.Surfaces)
    {
        if (const std::string why = WhyTagRowNeverCounts(above, row.Surface); !why.empty())
            return std::format("surfaces[{}] {}", above.size(), why);
        above.push_back(row.Surface);
    }
    return {};
}
