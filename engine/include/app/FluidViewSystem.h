#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/FluidQuery.h>
#include <presentation/PresentationOwner.h>
#include <render/post/PostEffectCatalog.h>
#include <render/post/PostEffectFrame.h>

#include <array>
#include <optional>

class ConsoleRegistry;
class PhysicsWorld;
class World;
struct FluidVolume;
struct PresentationUpdateContext;

// Shows the fluid the presented eye is in as "sencha.submerged", and one it has just gone into or
// come out of as a "sencha.fluid_film" running off the view. Holds the
// mix state named by the fluid the eye is in. docs/physics/fluid-volumes.md.
class FluidViewSystem
{
public:
    FluidViewSystem(const PhysicsWorld& physics, const PostEffectCatalog& effects, const ConsoleRegistry& console);

    void PresentationUpdate(PresentationUpdateContext& ctx);

private:
    // Notes when the eye last went through a surface, and of which fluid. `fluid` is what holds it, if any does.
    void Follow(const Vec3d& eye, const FluidVolume* fluid, double seconds);
    [[nodiscard]] float SecondsSinceCrossing(double seconds) const;

    void ShowSubmerged(World& world, const Transform3f& eye, const FluidSample& at, const FluidVolume& fluid,
                       double seconds);
    void ShowFilm(World& world, double seconds);
    void Hold(World& world, PostEffectId effect, float weight, const std::array<float, kPostEffectParamCount>& params);
    [[nodiscard]] bool MayBend() const;

    const PhysicsWorld* Physics;
    const ConsoleRegistry* Console;
    PostEffectId Submerged;
    PostEffectId Film;
    PresentationWriterId Writer;

    std::optional<Vec3d> LastEye;
    bool WasUnder = false;
    std::optional<double> CrossedAt;
    // Of the fluid it is or was last in.
    Vec3d LastColor = Vec3d::Zero();
};
