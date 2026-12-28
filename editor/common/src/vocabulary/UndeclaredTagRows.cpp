#include "vocabulary/UndeclaredTagRows.h"

#include "properties/SettingProperties.h"
#include "text/PathLeaf.h"
#include "vocabulary/TagDeclarations.h"

#include <span>
#include <utility>

namespace
{
constexpr std::string_view kDeclare = "declare";
constexpr const char* kProblem = "No file declares it, so the game does not know it.";
} // namespace

UndeclaredTagRows::UndeclaredTagRows(TagDeclarations& declarations, std::function<std::vector<std::string>()> names,
                                     std::function<void(std::string)> refused)
    : Declarations(declarations)
    , Names(std::move(names))
    , Refused(std::move(refused))
{
}

std::vector<PropertyNode> UndeclaredTagRows::Nodes() const
{
    const std::vector<std::string> names = Names();
    if (names.empty())
        return {};
    PropertyVerb declare{ .Id = std::string(kDeclare), .Label = "Declare in" };
    for (const std::string& file : Declarations.Files())
    {
        declare.Choices.emplace_back(PathLeaf(file));
        declare.ChoiceNotes.push_back(file);
        declare.ChoiceKeys.push_back(file);
    }
    std::vector<PropertyNode> rows;
    for (const std::string& name : names)
    {
        PropertyNode& row = rows.emplace_back(NoteProperty(name, name, kProblem));
        if (!declare.Choices.empty())
            row.Descriptor.Verbs.push_back(declare);
    }
    return rows;
}

PropertyEditResult UndeclaredTagRows::Act(std::string_view key, std::string_view verb, std::string_view choice)
{
    if (verb != kDeclare)
        return PropertyEditResult::Gone;
    const std::string tag(key);
    std::string refusal = Declarations.Declare(std::span(&tag, 1), choice);
    const bool declared = refusal.empty();
    Refused(std::move(refusal));
    return declared ? PropertyEditResult::Applied : PropertyEditResult::Refused;
}
