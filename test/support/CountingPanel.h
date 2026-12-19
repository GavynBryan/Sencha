#pragma once

#include <debug/IDebugPanel.h>
#include <math/Vec.h>
#include <math/geometry/2d/Rect2d.h>
#include <platform/WindowTypes.h>

#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <string>
#include <utility>

// A debug panel with one button, which counts what happens to it.
struct CountingPanel : IDebugPanel
{
    explicit CountingPanel(std::string id)
        : Id(id)
        , Title(std::move(id))
    {
    }

    DebugWindowDesc Describe() const override
    {
        return { .Id = Id, .Title = Title, .DefaultSize = Size, .OpenByDefault = OpenByDefault };
    }
    void DrawContents() override
    {
        ++Draws;
        if (ImGui::Button("Press", { 100.0f, 30.0f }))
            ++Presses;
        ButtonCentre = ImGui::GetItemRectMin();
        ButtonCentre.x += 50.0f;
        ButtonCentre.y += 15.0f;
    }
    void OnOverlayOpened() override { ++Openings; }

    std::string Id;
    std::string Title;
    Vec2d Size{ 200.0f, 150.0f };
    bool OpenByDefault = false;
    int Draws = 0;
    int Presses = 0;
    int Openings = 0;
    ImVec2 ButtonCentre{};
};

// Where ImGui has the window of the panel with this id.
inline Rect2d RectOf(const std::string& id)
{
    const ImGuiWindow* const window = ImGui::FindWindowByName(("###" + id).c_str());
    if (window == nullptr)
    {
        ADD_FAILURE() << "no window has the id " << id;
        return {};
    }
    return Rect2d(window->Pos.x, window->Pos.y, window->SizeFull.x, window->SizeFull.y);
}

inline bool IsOnScreen(const Rect2d& window, WindowExtent screen)
{
    return window.Min().X >= 0.0f && window.Min().Y >= 0.0f && window.Max().X <= static_cast<float>(screen.Width)
        && window.Max().Y <= static_cast<float>(screen.Height);
}
