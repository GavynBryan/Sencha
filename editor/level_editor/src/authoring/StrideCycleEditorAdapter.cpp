#include "StrideCycleEditorAdapter.h"

#include "properties/SettingProperties.h"

#include <components/StrideCycle.h>

#include <vector>

namespace
{
    class StrideCycleEditorAdapter final : public IEditorComponentAdapter
    {
    public:
        ComponentTypeId Type() const override { return ResolveComponentTypeId<StrideCycle>(); }
        bool AuthorsInspectorRows() const override { return true; }

        std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext&) const override
        {
            return { NoteProperty("strides", "Strides",
                                  "Counted as the character walks, for its animation and a camera's bob. "
                                  "Nothing to set.") };
        }
    };
}

std::unique_ptr<IEditorComponentAdapter> MakeStrideCycleEditorAdapter()
{
    return std::make_unique<StrideCycleEditorAdapter>();
}
