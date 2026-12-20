#include "CharacterFactEditorAdapters.h"

#include "properties/SettingProperties.h"

#include <components/StrideCycle.h>
#include <movement/components/CharacterFacts.h>

#include <string>
#include <utility>
#include <vector>

namespace
{
    struct FactNote
    {
        std::string Key;
        std::string Label;
        std::string Text;
    };

    class CharacterFactEditorAdapter final : public IEditorComponentAdapter
    {
    public:
        CharacterFactEditorAdapter(ComponentTypeId type, FactNote note) : Component(type), Note(std::move(note)) {}

        ComponentTypeId Type() const override { return Component; }
        bool AuthorsInspectorRows() const override { return true; }

        std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext&) const override
        {
            return { NoteProperty(Note.Key, Note.Label, Note.Text) };
        }

    private:
        ComponentTypeId Component;
        FactNote Note;
    };
}

std::unique_ptr<IEditorComponentAdapter> MakeStrideCycleEditorAdapter()
{
    return std::make_unique<CharacterFactEditorAdapter>(
        ResolveComponentTypeId<StrideCycle>(),
        FactNote{ "strides", "Strides",
                  "Counted as the character walks, for its animation and a camera's bob. Nothing to set." });
}

std::unique_ptr<IEditorComponentAdapter> MakeImmersionEditorAdapter()
{
    return std::make_unique<CharacterFactEditorAdapter>(
        ResolveComponentTypeId<Immersion>(),
        FactNote{ "immersion", "Immersion",
                  "Lets the character wade and swim: how much of it is under is found each tick. Nothing to set." });
}
