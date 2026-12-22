#include <app/FluidViewSystem.h>

#include <app/GameContexts.h>
#include <audio/MixState.h>
#include <camera/PresentedFrame.h>
#include <core/console/CVarRead.h>
#include <ecs/World.h>
#include <math/Smoothing.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/FluidVolume.h>
#include <presentation/DataAssetHolds.h>
#include <render/post/FluidFilmEffect.h>
#include <render/post/PostEffectContributions.h>
#include <render/post/SubmergedEffect.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

namespace
{
// An eye that goes further than this in a frame was put there, and went through nothing.
constexpr float kCutMeters = 2.0f;
// The fluid thickens over the first moments under, from enough of it to never look dry.
constexpr float kThickenSeconds = 0.15f;
constexpr float kFirstThickness = 0.35f;
constexpr float kFilmSeconds = 0.45f;
constexpr float kFilmBend = 0.015f;
constexpr std::string_view kWriterName = "fluid_view";
} // namespace

FluidViewSystem::FluidViewSystem(const PhysicsWorld& physics, const PostEffectCatalog& effects,
                                 const ConsoleRegistry& console)
    : Physics(&physics)
    , Console(&console)
    , Submerged(effects.Find(kSubmergedEffectName))
    , Film(effects.Find(kFluidFilmEffectName))
{
}

void FluidViewSystem::PresentationUpdate(PresentationUpdateContext& ctx)
{
    World& world = ctx.Entities;
    if (!Writer.IsValid())
        Writer = RegisterPresentationWriter(world, kWriterName);
    // Each is held again below while there is any of it.
    ClearPostEffectsOf(world, Writer);
    if (!ctx.Frame.Valid)
    {
        // The mix state stays held: with no view, the listener stays where it was.
        LastEye.reset();
        return;
    }

    const Transform3f& eye = ctx.Frame.View.Pose;
    const double seconds = ctx.Presentation.SimulationSeconds;
    const std::optional<FluidSample> at = QueryFluidAt(world, PhysicsQueries(*Physics), eye.Position);
    const FluidVolume* fluid = at ? std::as_const(world).TryGet<FluidVolume>(at->Volume) : nullptr;
    Follow(eye.Position, fluid, seconds);
    ReleaseDataAssetsOf<MixState>(world, Writer);
    if (fluid != nullptr)
    {
        ShowSubmerged(world, eye, *at, *fluid, seconds);
        if (fluid->SubmergedMix.IsValid())
            HoldDataAsset<MixState>(world, fluid->SubmergedMix, { .Writer = Writer, .Holder = { .Entity = at->Volume } });
    }
    ShowFilm(world, seconds);
}

void FluidViewSystem::Follow(const Vec3d& eye, const FluidVolume* fluid, double seconds)
{
    const bool under = fluid != nullptr;
    const bool cut = !LastEye || (eye - *LastEye).Magnitude() > kCutMeters;
    if (cut)
        CrossedAt.reset();
    else if (under != WasUnder)
        CrossedAt = seconds;
    LastEye = eye;
    WasUnder = under;
    if (under)
        LastColor = fluid->FogColor;
}

float FluidViewSystem::SecondsSinceCrossing(double seconds) const
{
    return CrossedAt ? static_cast<float>(std::max(0.0, seconds - *CrossedAt)) : std::numeric_limits<float>::max();
}

void FluidViewSystem::ShowSubmerged(World& world, const Transform3f& eye, const FluidSample& at,
                                    const FluidVolume& fluid, double seconds)
{
    const SubmergedEffectParams look{
        .FogColor = fluid.FogColor,
        .FogDensity = fluid.FogDensity,
        .Up = eye.Rotation.Inverse().RotateVector(at.Surface.Normal),
        .Depth = at.Depth,
        .Ripple = MayBend() ? fluid.Ripple : 0.0f,
        .Seconds = static_cast<float>(seconds),
    };
    const float thickened = SmoothStep(SecondsSinceCrossing(seconds) / kThickenSeconds);
    Hold(world, Submerged, std::lerp(kFirstThickness, 1.0f, thickened), look.ToParams());
}

void FluidViewSystem::ShowFilm(World& world, double seconds)
{
    const float cleared = SecondsSinceCrossing(seconds) / kFilmSeconds;
    if (cleared >= 1.0f)
        return;
    const FluidFilmEffectParams look{ .Color = LastColor, .Bend = MayBend() ? kFilmBend : 0.0f, .Cleared = cleared };
    Hold(world, Film, 1.0f - cleared, look.ToParams());
}

void FluidViewSystem::Hold(World& world, PostEffectId effect, float weight,
                           const std::array<float, kPostEffectParamCount>& params)
{
    PostEffectContribution contribution;
    contribution.Owner = PresentationOwner{ .Writer = Writer, .Holder = {} };
    contribution.Weight = weight;
    contribution.Params = params;
    // This system lets go of it, so no entity's end has to.
    contribution.Lifetime = PostEffectLifetime::Session;
    SetPostEffect(world, effect, contribution);
}

bool FluidViewSystem::MayBend() const
{
    return !ReadCVarBool(Console, "render.reduced_flashing", false);
}
