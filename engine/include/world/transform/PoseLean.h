#pragma once

#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <vector>

// How a drawn pose stands off the upright pose it settles to.
struct PoseLean
{
    // World metres from the upright position.
    Vec3d Offset = Vec3d::Zero();
    // From the upright rotation, in the pose's own space.
    Quatf Turn = Quatf::Identity();

    [[nodiscard]] bool IsSettled() const { return Offset == Vec3d::Zero() && Turn == Quatf::Identity(); }
};

// A body carried through a rigid mapping, as far as a pose drawn on it is concerned.
struct BodyCrossing
{
    // The body's rotation in the space it left.
    Quatf BodyRotationBefore = Quatf::Identity();
    // The mapping's rotation, from the space the body left to the space it entered.
    Quatf MappingRotation = Quatf::Identity();
    // What turned the body's rotation in crossing: the mapping's, unless the body was kept standing.
    Quatf BodyTurn = Quatf::Identity();
    // How far standing up moved the body compared with the mapping alone.
    Vec3d BodyShift = Vec3d::Zero();
};

// The lean of a pose carried through the mapping along with its body, off the pose standing where it
// is placed on the body. `before` is the lean the pose already had on entering the mapping.
[[nodiscard]] PoseLean LeanAfterCrossing(const BodyCrossing& crossing, const Transform3f& poseOnBody,
                                         const PoseLean& before);

// How much of a lean has eased off after `elapsed` of `seconds`: none at the crossing, all of it
// at the end, on a smoothstep.
[[nodiscard]] float ShareEasedOff(double elapsed, double seconds);

// What is left of `lean` after `elapsed` of `seconds`: the turn by the shortest way and the
// offset in a straight line, both by ShareEasedOff.
[[nodiscard]] PoseLean EaseLean(const PoseLean& lean, double elapsed, double seconds);

// `pose` moved and turned by `lean`.
[[nodiscard]] Transform3f LeanedPose(const Transform3f& pose, const PoseLean& lean);

struct TimedCrossing
{
    BodyCrossing Crossing;
    double Seconds = 0.0;
    // The body's RelocationSerial from which it is drawn past the crossing.
    std::uint32_t Serial = 0;
};

// The lean of one drawn pose, eased upright from each crossing of its body in turn. A crossing waits
// until the body is drawn past it. `duration` is the seconds a lean takes to ease off.
class LeanFollower
{
public:
    // Drops the lean and every crossing waiting.
    void Settle();
    // Whether a lean is being drawn or a crossing waits.
    [[nodiscard]] bool IsLeaning() const;

    // `poseOnBody` is where the pose was last drawn on the body before the crossing. A caller that draws
    // the lean its own way gives the turn it last drew, which is carried instead of the one eased here.
    void QueueCrossing(const TimedCrossing& crossed, const Transform3f& poseOnBody, double duration,
                       const std::optional<Quatf>& turnDrawn = std::nullopt);
    // Starts drawing the last crossing the body is drawn past at `drawnSerial`. `placedTurn` is what turned
    // the pose's place on the body since it was queued; the first pose drawn is still the one carried through.
    void DrawCrossingsUpTo(std::uint32_t drawnSerial, const Quatf& placedTurn);
    [[nodiscard]] PoseLean EaseTo(double seconds, double duration);

    // The lean at the crossing that the last EaseTo eased from, and the share of it left.
    [[nodiscard]] const PoseLean& LeanAtCrossing() const { return Drawn.AtCrossing; }
    [[nodiscard]] float ShareLeft() const { return DrawnShareLeft; }

private:
    struct Easing
    {
        PoseLean AtCrossing;
        double StartSeconds = 0.0;
        std::uint32_t Serial = 0;
    };

    // Settled when there is none.
    Easing Drawn;
    float DrawnShareLeft = 0.0f;
    // In crossing order.
    std::vector<Easing> Waiting;
};
