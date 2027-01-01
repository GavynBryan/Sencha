#pragma once

#include "map/BoxMapCanvas.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class MapSurface;
class UiService;
struct PlatformEventContext;
struct WorkspaceWindow;

// A workspace's content as one box map: the canvas, the picture of it, and the ground it lies on.
// docs/editor/boxes-and-arrows.md, "Using it".
class BoxMapPane
{
public:
    // What is shown, by numbers of the owner's own.
    struct Subject
    {
        // Another is seen whole from the start, with nothing held.
        std::uint64_t Place = 0;
        // Each moves on whenever what it counts does: the map, and what is marked on it.
        std::uint64_t Map = 0;
        std::uint64_t Marks = 0;

        bool operator==(const Subject&) const = default;
    };

    // Without `ui`, or before it is ready, there is no picture and nothing is asked for.
    explicit BoxMapPane(UiService* ui);
    ~BoxMapPane();

    BoxMapPane(const BoxMapPane&) = delete;
    BoxMapPane& operator=(const BoxMapPane&) = delete;

    void MoveTo(const WorkspaceWindow& window);
    void SetContentRect(const Rect2d& content) { Ground.All = content; }
    void SetClearRect(const Rect2d& clear) { Ground.Clear = clear; }

    // Every frame it is seen. `map` is asked for only when what is shown is not `subject` as it stands;
    // `emptyNote` is what to do while there is nothing on the map.
    void Show(const Subject& subject, const std::function<BoxMap()>& map, const std::function<std::string()>& emptyNote);
    void Hide();
    // The next time it is shown, by the least move of the view.
    void BringIntoView(std::string key) { Revealing = std::move(key); }
    void FrameAll() { Canvas.FrameAll(); }
    // Whatever is held let go of, with nothing asked for.
    void Cancel() { Canvas.Cancel(); }
    [[nodiscard]] bool IsHeld() const { return Canvas.IsHeld(); }

    // What a gesture that has just finished asks for.
    [[nodiscard]] MapAsk OnPlatformEvent(PlatformEventContext& ctx);

private:
    struct Shown
    {
        Subject Of;
        MapGround Ground;
        float Scale = 0.0f;
        bool IsEmpty = true;
    };

    BoxMapCanvas Canvas;
    std::unique_ptr<MapSurface> Surface;
    MapGround Ground{};
    std::optional<Shown> Last;
    std::string Revealing;
};
