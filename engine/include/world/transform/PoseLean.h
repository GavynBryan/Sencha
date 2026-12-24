#pragma once

#include <math/geometry/3d/Transform3d.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// How a drawn pose stands off the upright pose it settles to.
struct PoseLean
{
    // World metres from the upright position.
    Vec3d Offset = Vec3d::Zero();
    // In the pose's own axes: the leaned rotation is upright * Turn. So it is the same turn whether the upright
    // rotation is given in the world or in a gravity frame.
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
    // Whether what is drawn on the body comes upright (NeedsRighting, math/geometry/3d/RigidMapping.h). No default, so
    // that leaving it out is a compile warning, which the presets make an error.
    bool NeedsRighting;
    // How far standing up moved the body compared with the mapping alone.
    Vec3d BodyShift = Vec3d::Zero();
};

// The lean of a pose carried through the mapping along with its body, off the pose standing where it
// is placed on the body. `before` is the lean the pose already had on entering the mapping.
[[nodiscard]] PoseLean LeanAfterCrossing(const BodyCrossing& crossing, const Transform3f& poseOnBody,
                                         const PoseLean& before);

// How much of a lean has eased off after `elapsed` of the `duration` it takes: none at the crossing,
// all of it at the end, on a smoothstep.
[[nodiscard]] float ShareEasedOff(double elapsed, double duration);

// What is left of `lean` after `elapsed` of `duration`: the turn by the shortest way and the
// offset in a straight line, both by ShareEasedOff.
[[nodiscard]] PoseLean EaseLean(const PoseLean& lean, double elapsed, double duration);

// `pose` moved and turned by `lean`.
[[nodiscard]] Transform3f LeanedPose(const Transform3f& pose, const PoseLean& lean);

struct TimedCrossing
{
    BodyCrossing Crossing;
    // When it happened, in seconds on the clock the lean is eased by.
    double Time = 0.0;
    // The body's RelocationSerial from which it is drawn past the crossing.
    std::uint32_t Serial = 0;
};

struct EasedLean
{
    PoseLean Lean;
    // What it is eased from, and the share of that left.
    PoseLean AtCrossing;
    float Left = 0.0f;
};

// The lean of one drawn pose, eased upright from each crossing of its body in turn. A crossing waits
// until the body is drawn past it. `duration` is the seconds a lean takes to ease off.
class LeanFollower
{
public:
    // The one eased and those waiting. Only crossings the body is not drawn past yet wait.
    static constexpr std::size_t kMostCrossings = 4;

    // Forgets the lean and every crossing waiting.
    void Drop();
    [[nodiscard]] bool IsLeaning() const;

    // Never with an older serial than the one before. `poseOnBody` is where the pose was last drawn on the body
    // before the crossing, and `drawnSerial` what the body is drawn after this frame. A caller that draws the lean
    // its own way gives the turn it last drew, carried in place of the one eased here; it is ignored when a crossing
    // already waits or this one leans nothing. False, with everything dropped, past kMostCrossings.
    [[nodiscard]] bool QueueCrossing(const TimedCrossing& crossed, const Transform3f& poseOnBody, double duration,
                                     std::uint32_t drawnSerial, const std::optional<Quatf>& turnDrawn = std::nullopt);

    // The lean of the pose drawn at `now` on a body drawn after `drawnSerial`: once a frame, after the frame's
    // crossings are queued. `placedTurn` is what turned the pose's place on the body since the frame before; the
    // first pose drawn past a crossing is still the one carried through.
    [[nodiscard]] EasedLean Ease(double now, double duration, std::uint32_t drawnSerial, const Quatf& placedTurn);

private:
    struct Easing
    {
        PoseLean AtCrossing;
        double StartTime = 0.0;
        std::uint32_t Serial = 0;
    };

    [[nodiscard]] static Easing MappedThrough(const Easing& easing, const TimedCrossing& crossed);
    [[nodiscard]] std::span<const Easing> InWaiting() const { return std::span(Waiting).first(WaitingCount); }
    [[nodiscard]] bool Wait(const Easing& easing, std::uint32_t drawnSerial);
    void EaseFromTheLastCrossingPassed(std::uint32_t drawnSerial, const Quatf& placedTurn);

    // Settled when there is none.
    Easing EasedFrom;
    // In crossing order.
    std::array<Easing, kMostCrossings> Waiting;
    std::size_t WaitingCount = 0;
};
