#include <movement/MovementRegistration.h>

#include <abilities/AbilityDefinition.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityRegistry.h>
#include <movement/DilatedCharacterStepSystem.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/CharacterMoverSuspended.h>
#include <time/TimeComponentRegistration.h>
#include <app/EngineSchedule.h>
#include <attributes/AttributeRegistry.h>
#include <ecs/World.h>
#include <effects/AttributeResolveSystem.h>
#include <effects/EffectDefinition.h>
#include <effects/EffectLifetimeSystem.h>
#include <effects/EffectRegistry.h>
#include <gameplay_tags/GameplayTagQuery.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/CharacterMovementSerializer.h>
#include <movement/CrouchStep.h>
#include <movement/ImmersionSampling.h>
#include <movement/LocomotionSystem.h>
#include <movement/JumpExecutionSystem.h>
#include <anim/AnimContentSystem.h>
#include <movement/RootMotionSource.h>
#include <movement/LocomotionMode.h>
#include <movement/MotionComposition.h>
#include <movement/HeldMotionStep.h>
#include <movement/MovementDefs.h>
#include <movement/MovementModeSystems.h>
#include <movement/MovementTags.h>
#include <movement/MovementTuningResolutionSystem.h>
#include <movement/FootfallSystem.h>
#include <movement/StrideCycleSystem.h>
#include <movement/SwimLocomotion.h>
#include <movement/MovementTuningSourceSerializer.h>
#include <world/ComponentRegistrar.h>

namespace
{
    constexpr float kDefaultMoveSpeed = 6.0f;

    MovementTags EnsureMovementTags(World& world)
    {
        GameplayTagRegistry& tagReg = world.GetResource<GameplayTagRegistry>();
        const MovementTags tags = RegisterMovementTags(tagReg);
        if (!world.HasResource<MovementTags>())
            world.AddResource<MovementTags>(tags);
        return world.GetResource<MovementTags>();
    }
}

void RegisterMovementComponents(ComponentRegistrar& registrar)
{
    // A character steps on its own clock.
    RegisterTimeComponents(registrar);
    RegisterAbilityKitComponents(registrar);
    registrar.AddSerializer(MakeCharacterMovementSerializer());
    registrar.AddAll<MovementComponents>();

    registrar.AddSerializer(MakeMovementTuningSourceSerializer());
}

void InstallMovementVocabulary(World& world)
{
    InstallAbilityKitVocabulary(world);
    (void)EnsureMovementTags(world);

    // Free is how a character moves by itself: one planar algorithm whose ground and
    // air behavior is a difference in resolved coefficients, not in archetype; swim
    // moves in every direction. A game adds its own modes through the same registry.
    GameplayTagRegistry& tagRegistry = world.GetResource<GameplayTagRegistry>();
    LocomotionModeRegistry& modes = world.HasResource<LocomotionModeRegistry>()
        ? world.GetResource<LocomotionModeRegistry>()
        : world.AddResource<LocomotionModeRegistry>(tagRegistry);
    if (!modes.FreeMode().IsValid())
        (void)modes.RegisterFree();
    if (!modes.SwimMode().IsValid())
        (void)modes.RegisterSwim();
    // Its seat moves it, so all it asks for is to go on as it goes.
    (void)modes.Register<CharacterMoverSuspended>(
        std::string(kSeatedMode), [](const World&, EntityId, const LocomotionStepInput& input) {
            return LocomotionOutput{ .Velocity = input.Motion.Velocity,
                                     .UpAxis = input.Fall.Up,
                                     .AllowGroundSnap = false };
        });
}

void RegisterMovementComponents(World& world)
{
    RegisterAbilityKit(world);

    ComponentRegistrar registrar(world);
    RegisterMovementComponents(registrar);

    InstallMovementVocabulary(world);
}

void RegisterDefaultMovementAbilities(World& world)
{
    RegisterMovementComponents(world);

    AttributeRegistry& attrReg = world.GetResource<AttributeRegistry>();
    (void)EnsureMovementTags(world);

    MovementDefs defs;
    defs.MoveSpeed = attrReg.RegisterAttribute("MoveSpeed", 0.0f, 100.0f, kDefaultMoveSpeed);

    if (!world.HasResource<MovementDefs>())
        world.AddResource<MovementDefs>(defs);
}

void RegisterMovement(World& world)
{
    RegisterDefaultMovementAbilities(world);
}

void RegisterMovementSystems(EngineSchedule& schedule, DataAssetCache& dataAssets,
                             LoggingProvider* logging)
{
    schedule.Register<ImmersionSystem>(schedule.Get<PhysicsStepSystem>());
    schedule.Register<SwimModeRequestSystem>();
    schedule.Register<ImmersionTagProjectionSystem>();
    schedule.Register<SupportTagProjectionSystem>();
    schedule.Register<ModeRequestCollectionSystem>();
    schedule.Register<LocomotionModeTransitionSystem>();
    schedule.Register<ModeTagProjectionSystem>();
    schedule.Register<MovementTuningResolutionSystem>(dataAssets, logging);
    schedule.Register<CharacterCrouchSystem>(schedule.Get<PhysicsStepSystem>());
    schedule.Register<LocomotionSystem>(schedule.Get<PhysicsStepSystem>());
    schedule.Register<JumpExecutionSystem>();
    schedule.Register<RootMotionSystem>();
    schedule.Register<HeldMotionSystem>();
    schedule.Register<MotionCompositionSystem>();
    schedule.Register<DilatedCharacterStepSystem>(schedule.Get<PhysicsStepSystem>());
    // After the motor, so a stride counts the ground the tick actually covered.
    schedule.Register<StrideCycleSystem>();
    schedule.Register<FootfallSystem>();
    schedule.After<FootfallSystem, StrideCycleSystem>();

    // Where each character stands in fluid comes first; its tags and the swim mode follow from it.
    schedule.After<ImmersionTagProjectionSystem, ImmersionSystem>();
    schedule.After<AbilitySystem, ImmersionTagProjectionSystem>();
    schedule.After<SwimModeRequestSystem, ImmersionSystem>();
    schedule.After<LocomotionModeTransitionSystem, SwimModeRequestSystem>();

    // The tick reads as one sentence: project last step's physical facts onto
    // tags, collect and apply mode transitions, resolve this tick's
    // coefficients from the profile, run locomotion, let actions contribute,
    // then compose the single motor request.
    schedule.After<ModeRequestCollectionSystem, SupportTagProjectionSystem>();
    schedule.After<AbilitySystem, SupportTagProjectionSystem>();
    schedule.After<ModeRequestCollectionSystem, AbilitySystem>();
    schedule.After<LocomotionModeTransitionSystem, ModeRequestCollectionSystem>();
    schedule.After<ModeTagProjectionSystem, LocomotionModeTransitionSystem>();

    // Tuning resolution reads the mode chosen this tick and the attributes
    // effects have already resolved, so it follows both.
    schedule.After<AttributeResolveSystem, AbilitySystem>();
    schedule.After<MovementTuningResolutionSystem, ModeTagProjectionSystem>();
    schedule.After<MovementTuningResolutionSystem, AttributeResolveSystem>();

    schedule.After<CharacterCrouchSystem, MovementTuningResolutionSystem>();
    schedule.After<LocomotionSystem, CharacterCrouchSystem>();

    // Jump contributes over locomotion's base output, before composition folds
    // the channels together.
    schedule.After<JumpExecutionSystem, LocomotionSystem>();
    // A source carrying the character replaces what locomotion and actions
    // asked for across the ground, so it writes after them.
    schedule.After<RootMotionSystem, JumpExecutionSystem>();
    // What an ability holds the character to replaces all of that.
    schedule.After<HeldMotionSystem, RootMotionSystem>();
    schedule.After<MotionCompositionSystem, HeldMotionSystem>();
    // A dilated character is stepped whole, after the bulk systems it is excluded from.
    schedule.After<DilatedCharacterStepSystem, MotionCompositionSystem>();
    // Root motion reads what animation resolved this tick. Declared by whichever of
    // the two registers second, so neither has to come first.
    if (schedule.Get<AnimContentSystem>() != nullptr)
        schedule.After<RootMotionSystem, AnimContentSystem>();

    schedule.After<EffectLifetimeSystem, MotionCompositionSystem>();
}
