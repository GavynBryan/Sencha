#include <spatial/acoustic/AcousticMaterialsData.h>

#include <algorithm>
#include <format>

static_assert(DataTypeDefinition<AcousticMaterialsDeclaration>::TypeName == kAcousticMaterialsType);

std::string AcousticMaterialsDeclaration::Finish(AcousticMaterialsDeclaration& declaration)
{
    const std::vector<AcousticMaterialRow>& rows = declaration.Surfaces;
    if (rows.empty())
        return "it says nothing of any surface";
    for (auto row = rows.begin(); row != rows.end(); ++row)
        if (std::ranges::find(rows.begin(), row, row->Surface, &AcousticMaterialRow::Surface) != row)
            return row->Surface.empty() ? "two rows are for every other surface"
                                        : std::format("'{}' is there twice", row->Surface);
    const auto everyOther = std::ranges::find(rows, std::string(), &AcousticMaterialRow::Surface);
    if (everyOther != rows.end() && everyOther + 1 != rows.end())
        return "a row without a surface answers to all of them, so it comes last";
    return {};
}
