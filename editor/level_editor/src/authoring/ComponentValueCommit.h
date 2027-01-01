#pragma once

#include "EditorComponentAdapter.h"
#include "commands/CommandStack.h"
#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/commands/ValueCommand.h"

// For a small trivially copyable component holding no handles.
template <typename Component>
PropertyEditResult CommitComponentValue(EditorComponentInspectorContext& context, Component before,
                                        const Component& after)
{
    context.Scene.SetComponent(context.Entity, after);
    context.Commands.Execute(MakeSetComponentCommand(context.Entity, before, after, context.Document));
    return PropertyEditResult::Applied;
}
