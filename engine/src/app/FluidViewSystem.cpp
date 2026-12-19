#include <app/FluidViewSystem.h>

#include <app/GameContexts.h>
#include <camera/PresentedFrame.h>
#include <core/console/CVarRead.h>
#include <ecs/World.h>
#include <physics/FluidQuery.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/FluidVolume.h>
#include <render/post/PostEffectContributions.h>
#include <render/post/SubmergedEffect.h>

#include <optional>
#include <utility>

FluidViewSystem::FluidViewSystem(const PhysicsWorld& physics, const PostEffectCatalog& effects,
                                 const ConsoleRegistry& console)
    : Physics(&physics)
    , Console(&console)
    , Effect(effects.Find(kSubmergedEffectName))
{
}

void FluidViewSystem::PresentationUpdate(PresentationUpdateContext& ctx)
{
    World& world = ctx.Entities;
    if (!Writer.IsValid())
        Writer = RegisterPresentationWriter(world, kSubmergedEffectName);

    const Transform3f& eye = ctx.Frame.View.Pose;
    const std::optional<FluidSample> fluid =
        ctx.Frame.Valid ? QueryFluidAt(world, PhysicsQueries(*Physics), eye.Position) : std::nullopt;
    if (!fluid)
    {
        ClearPostEffectsOf(world, Writer);
        return;
    }
    const FluidVolume& volume = *std::as_const(world).TryGet<FluidVolume>(fluid->Volume);
    const SubmergedEffectParams look{
        .FogColor = volume.FogColor,
        .FogDensity = volume.FogDensity,
        .Up = eye.Rotation.Inverse().RotateVector(fluid->Surface.Normal),
        .Depth = fluid->Depth,
        .Ripple = ReadCVarBool(Console, "render.reduced_flashing", false) ? 0.0f : volume.Ripple,
    };
    PostEffectContribution contribution;
    contribution.Owner = PresentationOwner{ .Writer = Writer, .Holder = {} };
    contribution.Weight = 1.0f;
    contribution.Params = look.ToParams();
    // This system lets go of it, so no entity's end has to.
    contribution.Lifetime = PostEffectLifetime::Session;
    SetPostEffect(world, Effect, contribution);
}
