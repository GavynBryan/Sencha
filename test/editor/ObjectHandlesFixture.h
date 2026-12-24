#pragma once

#include "ViewGestureFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "handles/HandleMarks.h"
#include "workspace/PropertyHandles.h"

#include <vector>

// One view over the selected object's handles, which take the pointer before the tools do.
class ObjectHandlesTest : public ViewGestureTest
{
protected:
    using ViewGestureTest::ViewGestureTest;

    void SetUp() override
    {
        Router.AddHandler([this](const InputEvent& e, PointerCapture& capture) { return Handles.OnInput(e, capture); });
        ViewGestureTest::SetUp();
    }

    [[nodiscard]] HandleMarks Shown()
    {
        Handles.Publish();
        const std::vector<HandleMarks>& marks = Workspace.Interaction.Overlay.Handles;
        return marks.empty() ? HandleMarks{} : marks.front();
    }

    void See(ViewportOrientation orientation) { Workspace.Layout.Find(View)->ApplyOrientation(orientation); }

    void DragTo(Vec3d from, Vec3d to)
    {
        Press(from);
        Move(to);
    }
    void Drag(Vec3d from, Vec3d to)
    {
        DragTo(from, to);
        Release(to);
    }

    ComponentPropertySource Inspector{ Workspace.World, Workspace.Selection, Commands,
                                       Workspace.Affordances->Registry() };
    PropertyHandles Handles{ Workspace, Inspector };
};
