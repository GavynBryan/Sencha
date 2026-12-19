#pragma once

#include "WorkspaceFixture.h"

#include "document/placement/PlacementSession.h"
#include "input/InputRouter.h"
#include "input/ViewportToolDispatcher.h"
#include "tools/ToolRegistry.h"
#include "viewport/EditorViewport.h"
#include "viewport/ViewportProjection.h"

#include <SDL3/SDL_keycode.h>

#include <memory>
#include <string>

// A workspace with one orthographic view, whose pointer and keys go through the dispatcher as a
// person's do.
class ViewGestureTest : public WorkspaceTest
{
protected:
    explicit ViewGestureTest(ViewportOrientation orientation = ViewportOrientation::Top)
        : Orientation(orientation)
    {
    }

    void SetUp() override
    {
        WorkspaceTest::SetUp();
        for (const std::unique_ptr<EditorViewport>& viewport : Workspace.Layout.All())
            viewport->RegionMin = viewport->RegionMax = Vec2d{};
        EditorViewport& view = *Workspace.Layout.All()[0];
        view.ApplyOrientation(Orientation);
        view.RegionMin = Vec2d(0.0f, 0.0f);
        view.RegionMax = Vec2d(400.0f, 400.0f);
        View = view.Id;
        Router.AddHandler([this](const InputEvent& e, PointerCapture& capture) {
            return Workspace.Interaction.Dispatcher->OnInput(e, capture);
        });
    }

    void Hold(const std::string& prefab) { Workspace.Resources.SetActive(AssetRef{ AssetType::Scene, prefab }); }

    [[nodiscard]] Vec2d PixelOf(Vec3d world) const
    {
        return ViewportProjection(*Workspace.Layout.Find(View)).WorldToPixel(world)->Pixel;
    }

    void Move(Vec2d pixel, ViewportId view)
    {
        (void)Router.Route(PointerMoveEvent{ .Position = pixel, .Delta = {}, .Modifiers = {}, .Viewport = view });
    }
    void Move(Vec3d world) { Move(PixelOf(world), View); }
    void Press(Vec2d pixel)
    {
        (void)Router.Route(
            PointerDownEvent{ .Position = pixel, .Button = MouseButton::Left, .Modifiers = {}, .Viewport = View });
    }
    void Press(Vec3d world) { Press(PixelOf(world)); }
    void Release(Vec2d pixel, ViewportId view)
    {
        (void)Router.Route(
            PointerUpEvent{ .Position = pixel, .Button = MouseButton::Left, .Modifiers = {}, .Viewport = view });
    }
    void Release(Vec3d world) { Release(PixelOf(world), View); }
    void Escape() { (void)Router.Route(KeyDownEvent{ .Key = SDLK_ESCAPE, .Modifiers = {} }); }

    [[nodiscard]] PlacementSession& Session() { return Workspace.Interaction.Placement; }

    InputRouter Router;
    ViewportId View{}; // the one view

private:
    ViewportOrientation Orientation;
};
