#include <movement/MovementRegistration.h>

#include <movement/LocomotionMode.h>
#include <movement/components/HeldMotion.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationRules.h>

#include <algorithm>
#include <utility>

namespace
{
    void TurnKinematicState(KinematicState& state, const RelocationFrame& frame)
    {
        state.Velocity = frame.MapVector(state.Velocity);
    }

    // Turned with the body, in the frame the wish is measured in.
    void TurnWishDir(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        MovementIntent& intent = *world.TryGet<MovementIntent>(entity);
        const Quatf bodyTurn = TurnInFrame(GravityFrameOf(world, entity), frame.PoseMapping.Rotation);
        intent.WishDir = bodyTurn.RotateVector(intent.WishDir);
    }

    void TurnBursts(MotionBursts& bursts, const RelocationFrame& frame)
    {
        for (MotionBurst& burst : bursts.Slots)
            burst.Velocity = frame.MapVector(burst.Velocity);
    }

    void TurnImpulse(MotionImpulse& impulse, const RelocationFrame& frame)
    {
        impulse.DeltaVelocity = frame.MapVector(impulse.DeltaVelocity);
    }

    void TurnAxisOverride(MotionAxisOverride& overrides, const RelocationFrame& frame)
    {
        overrides.PlanarVelocity = frame.MapVector(overrides.PlanarVelocity);
    }

    void TurnLocomotionOutput(LocomotionOutput& output, const RelocationFrame& frame)
    {
        output.Velocity = frame.MapVector(output.Velocity);
        output.UpAxis = frame.MapPoseVector(output.UpAxis);
    }

    void TurnMotionRequest(MotionRequest& request, const RelocationFrame& frame)
    {
        request.Velocity = frame.MapVector(request.Velocity);
        request.UpAxis = frame.MapPoseVector(request.UpAxis);
    }

    void ForgetSupport(SupportState& support, const RelocationFrame&) { support = SupportState{}; }
    void ForgetImmersion(Immersion& immersion, const RelocationFrame&) { immersion = Immersion{}; }
    // A move from elsewhere ends a crossing; link traversal sets its own state after relocating.
    void EndCrossing(LinkCrossing& crossing, const RelocationFrame&) { crossing = LinkCrossing{}; }

    void CarryTetherPoint(TetherSession& tether, const RelocationFrame& frame)
    {
        if (tether.Active.Owner.IsSet() && !tether.Active.Anchor.IsValid())
            tether.Active.Point = frame.MapPoint(tether.Active.Point);
        // A leash whose holder stayed behind would haul the character back there.
        for (Tether& leash : tether.Leashes)
        {
            if (std::ranges::find(frame.Group, leash.Owner.Entity) == frame.Group.end())
                leash = {};
            else if (!leash.Anchor.IsValid())
                leash.Point = frame.MapPoint(leash.Point);
        }
    }

    void CarryOrLeaveCling(void*, World& world, EntityId entity, const RelocationFrame& frame)
    {
        ClingSession* cling = world.TryGet<ClingSession>(entity);
        if (cling == nullptr)
            return;
        if (std::ranges::find(frame.Group, cling->Surface) != frame.Group.end())
        {
            cling->Anchor = frame.MapPosePoint(cling->Anchor);
            cling->SurfaceNormal = frame.MapPoseVector(cling->SurfaceNormal);
            return;
        }
        if (const LocomotionModeRegistry* modes = std::as_const(world).TryGetResource<LocomotionModeRegistry>())
            (void)RequestLocomotionMode(world, entity, modes->FreeMode(), ModeRequestClass::Forced);
    }
}

void RegisterMovementRelocation(World& world)
{
    SetRelocationRule<KinematicState>(world, RelocationRuleKind::Maps,
                                      &RelocateValue<KinematicState, &TurnKinematicState>);
    SetRelocationRule<MovementIntent>(world, RelocationRuleKind::Maps, &TurnWishDir);
    SetRelocationRule<MotionBursts>(world, RelocationRuleKind::Maps, &RelocateValue<MotionBursts, &TurnBursts>);
    SetRelocationRule<MotionImpulse>(world, RelocationRuleKind::Maps, &RelocateValue<MotionImpulse, &TurnImpulse>);
    SetRelocationRule<MotionAxisOverride>(world, RelocationRuleKind::Maps,
                                          &RelocateValue<MotionAxisOverride, &TurnAxisOverride>);
    SetRelocationRule<LocomotionOutput>(world, RelocationRuleKind::Maps,
                                        &RelocateValue<LocomotionOutput, &TurnLocomotionOutput>);
    SetRelocationRule<MotionRequest>(world, RelocationRuleKind::Maps,
                                     &RelocateValue<MotionRequest, &TurnMotionRequest>);
    SetRelocationRule<SupportState>(world, RelocationRuleKind::Maps, &RelocateValue<SupportState, &ForgetSupport>);
    SetRelocationRule<Immersion>(world, RelocationRuleKind::Maps, &RelocateValue<Immersion, &ForgetImmersion>);
    SetRelocationRule<LinkCrossing>(world, RelocationRuleKind::Maps, &RelocateValue<LinkCrossing, &EndCrossing>);
    SetRelocationRule<TetherSession>(world, RelocationRuleKind::Maps,
                                     &RelocateValue<TetherSession, &CarryTetherPoint>);
    SetRelocationRule<ClingSession>(world, RelocationRuleKind::Maps, &CarryOrLeaveCling);
}
