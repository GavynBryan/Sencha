#include <app/EngineVocabulary.h>
#include <app/ShellVerbs.h>
#include <movement/LinkCrossedEvent.h>

#include <abilities/AbilityVerbs.h>
#include <anatomy/LimbGoalVerbs.h>
#include <anim/AnimRequestVerbs.h>
#include <attach/AttachmentVerbs.h>
#include <attributes/AttributeQueries.h>
#include <audio/AudioVerbs.h>
#include <beam/BeamVerbs.h>
#include <camera/CameraFovScaleVerbs.h>
#include <camera/CameraShakeVerbs.h>
#include <controller/AimQueries.h>
#include <carry/CarryEndedEvent.h>
#include <carry/CarryVerbs.h>
#include <authored/AuthoredApi.h>
#include <authored/WorldVocabulary.h>
#include <effects/EffectVerbs.h>
#include <logic/ClaimVocabulary.h>
#include <equipment/EquipmentKit.h>
#include <equipment/EquipmentVocabulary.h>
#include <gameplay_tags/GameplayTagVerbs.h>
#include <inventory/InventoryVocabulary.h>
#include <logic/CounterVocabulary.h>
#include <runtime/spawn/SceneSpawnEvents.h>
#include <runtime/spawn/SceneSpawnVerbs.h>
#include <save/SavedGameVocabulary.h>
#include <logic/InteractUse.h>
#include <logic/PhysicsAuthoredQueries.h>
#include <logic/ResponseVerbs.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementVerbs.h>
#include <logic/decision/DecisionAllyVocabulary.h>
#include <logic/decision/DecisionVocabulary.h>
#include <navigation/NavAgentRegistration.h>
#include <navigation/NavigationEvents.h>
#include <navigation/NavigationVerbs.h>
#include <particles/ParticleVerbs.h>
#include <fluid/FluidSolidSystem.h>
#include <line/ContactLineSystem.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnVerbs.h>
#include <perception/PerceptionVocabulary.h>
#include <physics/JointBrokenEvent.h>
#include <physics/JointVerbs.h>
#include <physics/SensorQueries.h>
#include <physics/VehicleVerbs.h>
#include <projectile/ProjectileHit.h>
#include <projectile/ProjectileVerbs.h>
#include <render/decal_marks/DecalMarkVerbs.h>
#include <seat/SeatVerbs.h>
#include <spline/SplineArrivedEvent.h>
#include <spline/SplineFollowVerbs.h>
#include <strike/StrikeVerbs.h>
#include <time/ActorTimeVerbs.h>
#include <logic/AttributeCrossed.h>
#include <render/MeshSweepVerbs.h>
#include <render/MeshTintVerbs.h>
#include <world/EntityDestruction.h>
#include <world/GravityQueries.h>
#include <world/GravityVerbs.h>


bool InstallEngineVocabulary(World& world)
{
    VerbRegistry* verbs = FindVerbRegistry(world);
    AuthoredQueryRegistry* queries = FindAuthoredQueryRegistry(world);
    AuthoredEventRegistry* events = FindAuthoredEventRegistry(world);
    if (verbs == nullptr || queries == nullptr || events == nullptr)
        return false;
    VerbRegistrationScope scope(*verbs, "engine");
    AuthoredQueryRegistrationScope queryScope(*queries, "engine");
    AuthoredEventRegistrationScope eventScope(*events, "engine");

    DeclareAuthoredApi<RuntimeResumeOperation>(&scope, nullptr);
    DeclareAuthoredApi<ApplicationQuitOperation>(&scope, nullptr);

    DeclareAuthoredApi<AnimRequestOperations>(&scope, nullptr);
    DeclareAuthoredApi<LimbGoalOperations>(&scope, nullptr);
    DeclareAuthoredApi<EffectOperations>(&scope, nullptr);
    DeclareAuthoredApi<AbilityOperations>(&scope, nullptr);
    DeclareAuthoredApi<GameplayTagOperations>(&scope, nullptr);
    DeclareAuthoredApi<EntityDestroyOperations>(&scope, nullptr);
    DeclareAuthoredApi<ActorTimeOperations>(&scope, nullptr);
    DeclareAuthoredApi<MovementOperations>(&scope, nullptr);
    DeclareAuthoredApi<AudioOperations>(&scope, nullptr);
    DeclareAuthoredApi<AttachmentOperations>(&scope, nullptr);
    DeclareAuthoredApi<AttachedLightOperations>(&scope, nullptr);
    DeclareAuthoredApi<MeshTintOperations>(&scope, nullptr);
    DeclareAuthoredApi<MeshSweepOperations>(&scope, nullptr);
    DeclareAuthoredApi<CameraShakeOperations>(&scope, nullptr);
    DeclareAuthoredApi<CameraFovScaleOperations>(&scope, nullptr);
    DeclareAuthoredApi<ParticleOperations>(&scope, nullptr);
    DeclareAuthoredApi<BeamOperations>(&scope, nullptr);
    DeclareAuthoredApi<NavigationOperations>(&scope, nullptr);
    DeclareResponseVocabulary(scope, eventScope);
    DeclareAuthoredApi<ProjectileOperations>(&scope, nullptr);
    DeclareAuthoredEvent<ProjectileHit>(eventScope);
    DeclareAuthoredApi<StrikeOperations>(&scope, nullptr);
    DeclareAuthoredApi<ContactLineSystem>(&scope, &queryScope);
    DeclareAuthoredApi<FluidSolidSystem>(&scope, nullptr);
    DeclareAuthoredApi<InteractUseOperations>(&scope, nullptr);
    DeclareAuthoredEvent<InteractUse>(eventScope);
    DeclareAuthoredApi<SavedGameOperations>(&scope, nullptr);
    DeclareAuthoredApi<SceneSpawnOperations>(&scope, nullptr);
    DeclareAuthoredEvent<SceneSpawned>(eventScope);
    DeclareAuthoredEvent<SceneSpawnFailed>(eventScope);
    DeclareAuthoredEvent<LinkCrossed>(eventScope);
    DeclareAuthoredApi<JointOperations>(&scope, &queryScope);
    DeclareAuthoredEvent<JointBroken>(eventScope);
    DeclareAuthoredApi<SplineFollowOperations>(&scope, &queryScope);
    DeclareAuthoredEvent<SplineArrived>(eventScope);
    DeclareAuthoredApi<CarryOperations>(&scope, &queryScope);
    DeclareAuthoredEvent<CarryEnded>(eventScope);
    DeclareAuthoredApi<SeatOperations>(&scope, &queryScope);
    DeclareAuthoredApi<PhysicsQueryOperations>(nullptr, &queryScope);
    DeclareAuthoredApi<SensorQueries>(nullptr, &queryScope);
    DeclareAuthoredApi<NavigationOperations>(nullptr, &queryScope);
    DeclareAuthoredEvent<NavigationArrived>(eventScope);
    DeclareAuthoredEvent<NavigationFailed>(eventScope);
    DeclareAuthoredApi<CounterOperations>(&scope, &queryScope);
    DeclareAuthoredEvent<CounterChanged>(eventScope);
    DeclareAuthoredEvent<AttributeCrossed>(eventScope);
    DeclareInventoryVocabulary(scope, queryScope);
    DeclareEquipmentVocabulary(scope, queryScope);
    DeclareAuthoredApi<VehicleOperations>(&scope, &queryScope);
    DeclareAuthoredApi<DecisionQueries>(nullptr, &queryScope);
    DeclareAuthoredApi<DecisionAllyQueries>(nullptr, &queryScope);
    DeclareAuthoredApi<PawnOperations>(&scope, nullptr);
    DeclareAuthoredApi<GravityOperations>(&scope, nullptr);
    DeclareAuthoredApi<GravityQueries>(nullptr, &queryScope);
    DeclareAuthoredApi<AttributeQueries>(nullptr, &queryScope);
    DeclareAuthoredApi<AimQueries>(nullptr, &queryScope);
    DeclareAuthoredApi<DecalMarkOperations>(&scope, nullptr);

    const bool engineDeclared = CommitTogether(scope, queryScope, eventScope);
    const bool perceptionDeclared = InstallPerceptionVocabulary(world);
    const bool claimsDeclared = InstallClaimVocabulary(world);
    return engineDeclared && perceptionDeclared && claimsDeclared;
}

void InstallEveryKitVocabulary(World& world)
{
    InstallMovementVocabulary(world);
    InstallEquipmentVocabulary(world);
    InstallPawnVocabulary(world);
    InstallNavigationVocabulary(world);
}
