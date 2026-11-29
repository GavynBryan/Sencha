#pragma once

#include "curves/KeyedCurve.h"
#include "presenters/CurveLanes.h"

#include <particles/ParticleLifetimeTable.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class DataDocument;
class ParticleEffectWorkbench;

enum class ParticleLifeCurve : std::uint8_t
{
    Size,
    Opacity,
    Color,
};

// One over-life curve of the selected emitter as its lane shows it. The table
// is the one the runtime bakes from the same keys (BakeParticleLifetimeTable),
// so what the lane draws is what the particles do.
struct ParticleLifeLane
{
    ParticleLifeCurve Curve = ParticleLifeCurve::Size;
    CurveFrame Frame;
    // The keys the emitter states; none when the curve is left at its default.
    std::vector<CurveKey> Keys;
    std::vector<ColorStop> Stops;
    ParticleLifetimeTable<float> Values;
    ParticleLifetimeTable<Vec3d> Colors;
};

struct ParticleLifeKey
{
    ParticleLifeCurve Curve = ParticleLifeCurve::Size;
    std::size_t Index = 0;

    friend bool operator==(const ParticleLifeKey&, const ParticleLifeKey&) = default;
};

// The selected emitter's curves over life, those it is offered
// (IsParticleEmitterFieldOffered), as lanes edited by their keys: a drag
// is one live edit, a step on release, nothing when cancelled; adding and
// removing a key are steps (docs/editor/particle-workspace.md, "Curves").
class ParticleLifeCurves
{
public:
    // Columns a lane is drawn in.
    static constexpr std::size_t kColumns = 64;
    static constexpr float kPickRadius = 8.0f;

    explicit ParticleLifeCurves(ParticleEffectWorkbench& bench)
        : Bench(bench)
    {
    }

    // Where the lanes are laid out, in window pixels.
    void Place(const Rect2d& area) { Area = area; }
    [[nodiscard]] const std::vector<ParticleLifeLane>& Lanes();
    [[nodiscard]] std::vector<CurveLaneView> Views();
    [[nodiscard]] bool Contains(Vec2d point);

    // Picks the key under `point` and begins dragging it; true when the point is on a lane.
    bool Press(Vec2d point);
    void Drag(Vec2d point);
    void Release();
    void Cancel();
    [[nodiscard]] bool IsDragging()
    {
        Refresh();
        return Dragged.has_value();
    }
    // A key where `point` is, as one step. A curve left at its default states
    // that default at both ends first.
    bool Insert(Vec2d point);
    // The key under `point` taken away, as one step; never a curve's last.
    bool Remove(Vec2d point);

    void Deselect()
    {
        Cancel();
        Picked.reset();
    }
    [[nodiscard]] std::optional<ParticleLifeKey> Selected();
    // "$.data.emitters[i].color_over_life[k]"; empty when no key is selected.
    [[nodiscard]] std::string SelectedKeyPath();

private:
    struct KeyDrag
    {
        ParticleLifeKey Key;
        CurveFrame Frame;
        std::vector<CurveKey> Keys;
        std::vector<ColorStop> Stops;
        bool Moved = false;
    };

    void Refresh();
    // Null when the selected emitter is not offered that curve.
    [[nodiscard]] const ParticleLifeLane* LaneOf(ParticleLifeCurve curve);
    [[nodiscard]] const ParticleLifeLane* LaneAt(Vec2d point);
    [[nodiscard]] std::optional<std::size_t> KeyAt(const ParticleLifeLane& lane, Vec2d point) const;

    ParticleEffectWorkbench& Bench;
    Rect2d Area{};
    std::vector<ParticleLifeLane> Laid;
    const DataDocument* LaidFor = nullptr;
    std::uint64_t LaidRevision = 0;
    std::string LaidEmitter;
    Rect2d LaidArea{};
    std::optional<ParticleLifeKey> Picked;
    std::string PickedEmitter;
    std::optional<KeyDrag> Dragged;
};
