#pragma once

#include <camera/CameraEffectTiming.h>
#include <camera/CameraViewOffset.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <vector>

class World;
struct PresentationSample;

struct CameraRightingSettings
{
    // How long a view takes to come upright; zero rights it at once.
    float Seconds = 0.3f;
};

// How a view stands off the upright one it is settling to.
struct ViewLean
{
    // World metres from the upright eye.
    Vec3d Offset = Vec3d::Zero();
    // From the upright view, in the view's own space.
    Quatf Turn = Quatf::Identity();
};

// A rig's crossing of a link.
struct RigCrossing
{
    Quatf RigRotationBefore = Quatf::Identity();
    // The link's rotation, the rig's own, and what the rig was moved beyond the link.
    Quatf Rotation = Quatf::Identity();
    Quatf RigTurn = Quatf::Identity();
    Vec3d RigShift = Vec3d::Zero();
};

// The lean that draws a view carried whole through `crossing`, one already leaning by
// `before` included, off the view keeping its place in the rig's space.
[[nodiscard]] ViewLean LeanAfterCrossing(const RigCrossing& crossing, const Transform3f& viewInRig,
                                         const ViewLean& before);

// What is left of `lean` after `elapsed` of `seconds`: the turn by the shortest way and
// the offset in a straight line, both on one smoothstep.
[[nodiscard]] ViewLean EaseLean(const ViewLean& lean, double elapsed, double seconds);

// A World resource, local to this machine and never replicated: a view whose rig crossed
// a link that tilts world up, easing from where the link carried it to upright
// (docs/gameplay/camera.md, "Righting").
class CameraRightingState
{
public:
    CameraRightingSettings Settings;

    // Follows the RelocationSerial of the camera's rig, as it is drawn.
    void Update(const World& world, EntityId camera, const CameraEffectClock& now);
    void Clear();

    // This frame's offset for `camera`; identity for any other camera.
    [[nodiscard]] CameraViewOffset OffsetFor(EntityId camera) const;

private:
    struct Easing
    {
        ViewLean AtCrossing;
        double StartSeconds = 0.0;
        // The rig's serial from which it is drawn.
        std::uint32_t Serial = 0;
    };

    struct TimedCrossing
    {
        RigCrossing Crossing;
        double Seconds = 0.0;
    };

    void StartFollowing(const World& world, const PresentationSample& drawn, EntityId camera, double alpha);
    void FollowCrossings(const World& world, const CameraEffectClock& now);
    [[nodiscard]] std::optional<TimedCrossing> CrossingTo(const World& world, std::uint32_t serial,
                                                          const CameraEffectClock& now) const;
    void GoThrough(const TimedCrossing& crossed, std::uint32_t serial);
    void ShowWhatIsDrawnPast(std::uint32_t drawnSerial, const Quatf& viewInRig);
    void Drop();

    CameraViewOffset Presented;
    EntityId Camera;
    EntityId Rig;
    // The rig's serial up to which its crossings are followed.
    std::uint32_t Serial = 0;
    // As last drawn with every crossing followed behind it.
    Transform3f ViewInRig = Transform3f::Identity();
    Quatf RigRotation = Quatf::Identity();
    std::optional<Easing> Shown;
    // Crossed, but the rig is still drawn from before: off ViewInRig until it is not.
    std::vector<Easing> Undrawn;
    CameraEffectStep Step;
};
