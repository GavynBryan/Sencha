#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <render/ReflectedContent.h>
#include <render/extract/Camera.h>
#include <render/LightSelection.h>

#include <span>
#include <utility>
#include <vector>

class ShadowResidency;

// The lights that stand still, as the pictures of rooms are lit by them. They ask for no shadow: each is drawn
// with the one it holds for the view. docs/renderer/reflections.md, "What a picture shows".
class StillLights
{
public:
    // `still` are all that stand still, once the frame's shadow slots are given out.
    void Gather(std::span<const ForwardLightCandidate> still, const ShadowResidency& shadows);

    [[nodiscard]] std::span<const ReflectedLight> Gathered() const { return Lights; }

    // Lights a picture of `room` taken with `camera`. A light with no shadow, or an old one, counts from then on
    // as never having had one. With none it is left out if it stands outside the room, whose walls it would shine through.
    void Select(const CameraRenderData& camera, const Aabb3d& room, RenderLightSet& lights);

private:
    // An entity may be a point light and a spot light at once.
    using ShadowedLight = std::pair<RenderEntityKey, GpuLightType>;

    void Add(ForwardLightCandidate light, const ShadowResidency& shadows);

    std::vector<ReflectedLight> Lights;
    // Sorted: as of this gather, and as the one before left them.
    std::vector<ShadowedLight> HaveHadShadows;
    std::vector<ShadowedLight> HadShadowsLastGather;
    std::vector<ForwardLightCandidate> Candidates;
};
