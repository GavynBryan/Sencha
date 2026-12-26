#pragma once

#include "input/InputEvent.h"
#include "input/InputRouter.h"
#include "viewport/PixelProjection.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

struct AnatomyAuthoring;
struct AnimationStageMarks;
struct PosedCharacter;

// The end of the picked part's line, dragged onto another part to hang it from that. Nothing changes until it is let
// go on one that can hold it.
class AnatomyHangDrag
{
public:
    explicit AnatomyHangDrag(AnatomyAuthoring& body) : Body(body) {}

    // Once a frame: also what ends a drag whose part has gone.
    void Show(const PosedCharacter& posed, const PixelProjection& view, AnimationStageMarks& marks);
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture);
    void PointerLeft();
    bool Cancel();

    [[nodiscard]] bool IsHeld() const { return Now == Phase::Held; }
    // The part it would hang from if let go now.
    [[nodiscard]] std::optional<std::size_t> Onto() const { return IsHeld() ? Over : std::nullopt; }

private:
    enum class Phase : std::uint8_t
    {
        Resting,
        Held,
    };

    [[nodiscard]] std::optional<Vec3d> EndAtRest(const PosedCharacter& posed, const PixelProjection& view,
                                                 std::size_t part, const Vec3d& from) const;
    void ShowHeld(const PosedCharacter& posed, const PixelProjection& view, std::size_t part, const Vec3d& from,
                  Vec2d pointer, AnimationStageMarks& marks);
    InputConsumed OnInputHeld(const InputEvent& event);
    void Rest();
    void Drop();
    [[nodiscard]] bool CanHold(std::size_t part, std::size_t onto) const;

    AnatomyAuthoring& Body;
    Phase Now = Phase::Resting;
    // Always there while the end is held.
    std::optional<Vec2d> Pointer;
    // Where the end was last drawn; none while nothing can be dragged.
    std::optional<Vec2d> Knob;
    std::optional<std::size_t> Over;
    std::optional<PointerCapture> Captured;
};
