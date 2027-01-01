#pragma once

#include <authored/AuthoredApi.h>
#include <authored/AuthoredBindingToken.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>

#include <memory>
#include <vector>

class AbilityOperations;
class GameplayTagOperations;
class ActorTimeOperations;
class AnimRequestOperations;
class LimbGoalOperations;
class AttachedLightOperations;
class AttachmentOperations;
class BeamOperations;
class AuthoredEventDispatcher;
class AimQueries;
class AttributeQueries;
class AudioOperations;
class CameraFovScaleOperations;
class CameraShakeOperations;
class BodyCarrySystem;
class CarryOperations;
class CharacterMoverPool;
class SeatOperations;
class SensorQueries;
class SplineFollowOperations;
class ContactLineSystem;
class FluidSolidSystem;
class CounterOperations;
class DataAssetCache;
class DecalMarkOperations;
class DecalMarks;
class DecisionAllyQueries;
class DecisionQueries;
class EffectOperations;
class EntityDestroyOperations;
class EquipmentOperations;
class FixedSimulationLoop;
class GravityOperations;
class GravityQueries;
class HeldSceneSpawns;
class InteractUseOperations;
class InventoryOperations;
class JointBinding;
class JointOperations;
class LocalCollisionSets;
class Logger;
class MaterialCache;
class MeshSweepOperations;
class MeshTintOperations;
class MovementOperations;
class NavigationOperations;
class ParticleOperations;
class PerceptionOperations;
class PhysicsQueryOperations;
class ClaimOperations;
class ProjectileOperations;
class StrikeOperations;
class PhysicsWorld;
class ProjectileSystem;
class ResponseOperations;
class RuntimeWorld;
class SavedGameOperations;
class SavedGames;
class SceneSpawnOperations;
class SceneSpawnService;
class VehicleBinding;
class VehicleOperations;
class World;

//=============================================================================
// EngineVocabularyBindings
//
// The engine's own operations bound into one World's dispatchers: animation
// requests, effects, actor time, abilities, movement, navigation orders, triggers,
// audio, camera effects and particles, counters, inventory, equipment, the perception and navigation queries, and the physics queries once a physics world answers them. The runtime and an editor preview both run a World
// this way, so both run the same behaviour behind the same names. The bindings
// are released before the operations they call.
//=============================================================================
class EngineVocabularyBindings
{
public:
    EngineVocabularyBindings(World& entities, const FixedSimulationLoop& clock, VerbDispatcher& verbs);
    ~EngineVocabularyBindings();

    EngineVocabularyBindings(const EngineVocabularyBindings&) = delete;
    EngineVocabularyBindings& operator=(const EngineVocabularyBindings&) = delete;

    // The perception.* queries, answered from this World's PerceptionFrame, the
    // claims.* queries, from its ClaimBoard, and the decision.* queries, from its
    // agents' decisions and what they see and remember.
    void BindPerception(AuthoredQueryDispatcher& queries);

    // The attribute.* queries, answered from this World's attribute sets.
    void BindAttributes(AuthoredQueryDispatcher& queries);
    void BindAim(AuthoredQueryDispatcher& queries);

    // The navigation.* queries, answered from this World's agents' progress.
    void BindNavigation(AuthoredQueryDispatcher& queries);

    // entity.gravity, answered from this World.
    void BindGravity(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);
    void BindSplineFollowing(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);

    // The physics.* queries, answered from `physics` and its local collision `sets`, which must outlive
    // this; decision.predicted_position then stops at its walls. And the sensor.* queries, from what this
    // World's sensors saw.
    void BindPhysics(const PhysicsWorld& physics, AuthoredQueryDispatcher& queries,
                     const LocalCollisionSets* sets = nullptr);

    // joint.set_motor, joint.motor_hold and joint.position, answered by `joints`, which must outlive this.
    void BindJoints(JointBinding& joints, VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);

    // scene.spawn and scene.spawn_hold. All of them must outlive this; `sets` is null in a game without physics.
    void BindSceneSpawns(RuntimeWorld& runtime, const SceneSpawnService& spawns, HeldSceneSpawns& held,
                         const LocalCollisionSets* sets, VerbDispatcher& verbs);

    // The vehicle.* queries, answered by `vehicles`, which must outlive this.
    void BindVehicles(const VehicleBinding& vehicles, PhysicsWorld& physics, VerbDispatcher& verbs,
                      AuthoredQueryDispatcher& queries);

    // carry.take, carry.drop and the carry.* queries. `physics` and `carries` must outlive this.
    void BindCarrying(PhysicsWorld& physics, const BodyCarrySystem& carries, VerbDispatcher& verbs,
                      AuthoredQueryDispatcher& queries);

    // seat.enter, seat.leave and seat.seated. `movers` must outlive this.
    void BindSeats(CharacterMoverPool& movers, VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);

    // projectile.launch, answered by `projectiles`, which must outlive this.
    void BindProjectiles(ProjectileSystem& projectiles, VerbDispatcher& verbs);
    void BindStrikes(const PhysicsWorld& physics, const LocalCollisionSets* sets, AuthoredEventDispatcher* events,
                     const AuthoredQueryDispatcher& queries, VerbDispatcher& verbs);

    // line.extend, line.cut and the line.* queries, answered by `lines`, which must outlive this.
    void BindContactLines(ContactLineSystem& lines, VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);
    void BindFluidSolids(FluidSolidSystem& solids, VerbDispatcher& verbs);

    // decal.place, on a machine that presents. All three must outlive this.
    void BindDecalMarks(DecalMarks& marks, MaterialCache& materials, const DataAssetCache& definitions,
                        VerbDispatcher& verbs);

    // The save verbs, answered by `saves`, which must outlive this.
    void BindSavedGames(SavedGames& saves, VerbDispatcher& verbs);

    // counter.set, counter.add and counter.value; `events`, which may be null,
    // hears counter.changed and must outlive this.
    void BindCounters(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries, Logger& log,
                      AuthoredEventDispatcher* events);

    // `sets` must outlive this, and is null in a game without physics.
    void BindInventory(const LocalCollisionSets* sets, VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);
    void BindEquipment(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries);

    // `physics`, `events` and `sets` must outlive this.
    void BindInteraction(const PhysicsWorld& physics, AuthoredEventDispatcher& events, VerbDispatcher& verbs,
                         const LocalCollisionSets* sets = nullptr);

private:
    World& Entities;
    const FixedSimulationLoop& Clock;
    std::unique_ptr<AnimRequestOperations> Animation;
    std::unique_ptr<LimbGoalOperations> Limbs;
    std::unique_ptr<EffectOperations> Effects;
    std::unique_ptr<ActorTimeOperations> Time;
    std::unique_ptr<AbilityOperations> Abilities;
    std::unique_ptr<GameplayTagOperations> Tags;
    std::unique_ptr<EntityDestroyOperations> Destruction;
    std::unique_ptr<MovementOperations> Movement;
    std::unique_ptr<NavigationOperations> Navigation;
    std::unique_ptr<AudioOperations> Audio;
    std::unique_ptr<AttachmentOperations> Attachments;
    std::unique_ptr<AttachedLightOperations> AttachedLights;
    std::unique_ptr<MeshTintOperations> Tints;
    std::unique_ptr<MeshSweepOperations> Sweeps;
    std::unique_ptr<CameraFovScaleOperations> FovScale;
    std::unique_ptr<CameraShakeOperations> Shake;
    std::unique_ptr<ParticleOperations> Particles;
    std::unique_ptr<BeamOperations> Beams;
    std::unique_ptr<ResponseOperations> Responses;
    std::unique_ptr<PerceptionOperations> Perception;
    std::unique_ptr<ClaimOperations> Claims;
    std::unique_ptr<DecisionQueries> Decisions;
    std::unique_ptr<DecisionAllyQueries> Allies;
    std::unique_ptr<AttributeQueries> Attributes;
    std::unique_ptr<AimQueries> Aiming;
    std::unique_ptr<ProjectileOperations> Projectiles;
    std::unique_ptr<StrikeOperations> Strikes;
    std::unique_ptr<GravityQueries> EntityGravity;
    std::unique_ptr<GravityOperations> EntityGravityVerbs;
    std::unique_ptr<SplineFollowOperations> SplineFollowing;
    std::unique_ptr<PhysicsQueryOperations> Physics;
    std::unique_ptr<SensorQueries> Sensors;
    std::unique_ptr<JointOperations> Joints;
    std::unique_ptr<SceneSpawnOperations> SceneSpawns;
    std::unique_ptr<VehicleOperations> Vehicles;
    std::unique_ptr<CarryOperations> Carrying;
    std::unique_ptr<SeatOperations> Seats;
    std::unique_ptr<InteractUseOperations> Interaction;
    std::unique_ptr<DecalMarkOperations> Marks;
    std::unique_ptr<CounterOperations> Counters;
    std::unique_ptr<InventoryOperations> Items;
    std::unique_ptr<EquipmentOperations> Worn;
    std::unique_ptr<SavedGameOperations> Saves;
    std::vector<AuthoredApiBindings> Generated;
};
