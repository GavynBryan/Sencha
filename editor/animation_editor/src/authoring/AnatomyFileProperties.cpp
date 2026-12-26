#include "authoring/AnatomyFileProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnimationPreviewWorkspace.h"

#include "data/DataDocument.h"
#include "properties/SettingProperties.h"
#include "text/PathLeaf.h"

#include <format>
#include <utility>

std::vector<PropertyNode> AnatomyFileProperties::Nodes() const
{
    const DataDocument* anatomy = Body.Subject.Document();
    if (anatomy == nullptr)
        return {};
    const bool rigToo = Body.Subject.UnsavedRig() != nullptr;
    std::string text = std::format("{}, which {} {}uses.", PathLeaf(anatomy->VirtualPath()),
                                   PathLeaf(Body.Workspace.Rig.Path), rigToo ? "now " : "");
    if (rigToo)
        text += " Save writes both.";
    else if (anatomy->IsDirty())
        text += std::format(" Save writes {}.", PathLeaf(anatomy->VirtualPath()));
    PropertyNode file = NoteProperty("file", "File", std::move(text));
    if (rigToo || anatomy->IsDirty())
        file.Descriptor.Actions = { "file.save" };
    return { std::move(file) };
}
