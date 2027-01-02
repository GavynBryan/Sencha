#include <app/EngineVocabularyBindings.h>


#include <abilities/AbilityVerbs.h>
#include <anatomy/LimbGoalVerbs.h>
#include <anim/AnimRequestVerbs.h>
#include <attach/AttachmentVerbs.h>
#include <attributes/AttributeQueries.h>
#include <audio/AudioVerbs.h>
#include <camera/CameraFovScaleVerbs.h>
#include <camera/CameraShakeVerbs.h>
#include <carry/CarryVerbs.h>
#include <controller/AimQueries.h>
#include <effects/EffectVerbs.h>
#include <equipment/EquipmentVocabulary.h>
#include <gameplay_tags/GameplayTagVerbs.h>
#include <inventory/InventoryVocabulary.h>
#include <logic/InteractUse.h>
#include <logic/PhysicsAuthoredQueries.h>
#include <logic/ResponseVerbs.h>
#include <logic/decision/DecisionAllyVocabulary.h>
#include <logic/decision/DecisionVocabulary.h>
#include <movement/MovementVerbs.h>
#include <navigation/NavigationVerbs.h>
#include <beam/BeamVerbs.h>
#include <particles/ParticleVerbs.h>
#include <spline/SplineFollowVerbs.h>
#include <strike/StrikeVerbs.h>
#include <fluid/FluidSolidSystem.h>
#include <line/ContactLineSystem.h>
#include <logic/ClaimVocabulary.h>
#include <logic/CounterVocabulary.h>
#include <perception/PerceptionVocabulary.h>
#include <physics/JointVerbs.h>
#include <physics/SensorQueries.h>
#include <physics/VehicleVerbs.h>
#include <projectile/ProjectileSystem.h>
#include <projectile/ProjectileVerbs.h>
#include <render/MeshSweepVerbs.h>
#include <render/MeshTintVerbs.h>
#include <render/decal_marks/DecalMarkVerbs.h>
#include <runtime/spawn/SceneSpawnVerbs.h>
#include <save/SavedGameVocabulary.h>
#include <save/SavedGames.h>
#include <seat/SeatVerbs.h>
#include <time/ActorTimeVerbs.h>
#include <world/EntityDestruction.h>
#include <world/GravityQueries.h>
#include <world/GravityVerbs.h>

#include <utility>

EngineVocabularyBindings::EngineVocabularyBindings(World& entities, const FixedSimulationLoop& clock,
                                                   VerbDispatcher& verbs)
    : Entities(entities)
    , Clock(clock)
    , Animation(std::make_unique<AnimRequestOperations>(entities, clock))
    , Limbs(std::make_unique<LimbGoalOperations>(entities))
    , Effects(std::make_unique<EffectOperations>(entities, clock))
    , Time(std::make_unique<ActorTimeOperations>(entities, clock))
    , Abilities(std::make_unique<AbilityOperations>(entities))
    , Tags(std::make_unique<GameplayTagOperations>(entities))
    , Destruction(std::make_unique<EntityDestroyOperations>(entities))
    , Movement(std::make_unique<MovementOperations>(entities))
    , Navigation(std::make_unique<NavigationOperations>(entities))
    , Audio(std::make_unique<AudioOperations>(entities))
    , Attachments(std::make_unique<AttachmentOperations>(entities))
    , AttachedLights(std::make_unique<AttachedLightOperations>(entities, clock))
    , Tints(std::make_unique<MeshTintOperations>(entities, clock))
    , Sweeps(std::make_unique<MeshSweepOperations>(entities, clock))
    , FovScale(std::make_unique<CameraFovScaleOperations>(entities, clock))
    , Shake(std::make_unique<CameraShakeOperations>(entities, clock, verbs))
    , Particles(std::make_unique<ParticleOperations>(entities, verbs))
    , Beams(std::make_unique<BeamOperations>(entities, clock, verbs))
    , Responses(std::make_unique<ResponseOperations>(entities, clock))
    , Perception(std::make_unique<PerceptionOperations>(entities))
    , Claims(std::make_unique<ClaimOperations>(entities))
    , Decisions(std::make_unique<DecisionQueries>(entities))
    , Allies(std::make_unique<DecisionAllyQueries>(entities))
    , Attributes(std::make_unique<AttributeQueries>(entities))
    , Aiming(std::make_unique<AimQueries>(entities))
{
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Animation));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Limbs));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Effects));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Time));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Abilities));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Tags));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Destruction));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Movement));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Navigation));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Audio));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Attachments));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *AttachedLights));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Tints));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Sweeps));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *FovScale));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Shake));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Particles));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Beams));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Responses));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Perception));
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Claims));
}

EngineVocabularyBindings::~EngineVocabularyBindings()
{
    Generated.clear();
}

void EngineVocabularyBindings::BindDecalMarks(DecalMarks& marks, MaterialCache& materials,
                                              const DataAssetCache& definitions, VerbDispatcher& verbs)
{
    Marks = std::make_unique<DecalMarkOperations>(marks, materials, definitions);
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Marks));
}

void EngineVocabularyBindings::BindSavedGames(SavedGames& saves, VerbDispatcher& verbs)
{
    Saves = std::make_unique<SavedGameOperations>(saves);
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Saves));
}

void EngineVocabularyBindings::BindCounters(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries, Logger& log,
                                            AuthoredEventDispatcher* events)
{
    Counters = std::make_unique<CounterOperations>(Entities, log, events);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Counters));
}

void EngineVocabularyBindings::BindInventory(const LocalCollisionSets* sets, VerbDispatcher& verbs,
                                             AuthoredQueryDispatcher& queries)
{
    Items = std::make_unique<InventoryOperations>(Entities, Clock, sets);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Items));
}

void EngineVocabularyBindings::BindEquipment(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries)
{
    Worn = std::make_unique<EquipmentOperations>(Entities, Clock);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Worn));
}

void EngineVocabularyBindings::BindPerception(AuthoredQueryDispatcher& queries)
{
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Perception));
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Claims));
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Decisions));
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Allies));
}

void EngineVocabularyBindings::BindAttributes(AuthoredQueryDispatcher& queries)
{
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Attributes));
}

void EngineVocabularyBindings::BindAim(AuthoredQueryDispatcher& queries)
{
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Aiming));
}

void EngineVocabularyBindings::BindNavigation(AuthoredQueryDispatcher& queries)
{
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Navigation));
}

void EngineVocabularyBindings::BindGravity(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries)
{
    EntityGravityVerbs = std::make_unique<GravityOperations>(Entities, Clock);
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *EntityGravityVerbs));
    EntityGravity = std::make_unique<GravityQueries>(Entities);
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *EntityGravity));
}

void EngineVocabularyBindings::BindSplineFollowing(VerbDispatcher& verbs, AuthoredQueryDispatcher& queries)
{
    SplineFollowing = std::make_unique<SplineFollowOperations>(Entities);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *SplineFollowing));
}

void EngineVocabularyBindings::BindProjectiles(ProjectileSystem& projectiles, VerbDispatcher& verbs)
{
    Projectiles = std::make_unique<ProjectileOperations>(Entities, projectiles);
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Projectiles));
}

void EngineVocabularyBindings::BindStrikes(const PhysicsWorld& physics, const LocalCollisionSets* sets,
                                           AuthoredEventDispatcher* events, const AuthoredQueryDispatcher& queries,
                                           VerbDispatcher& verbs)
{
    Strikes = std::make_unique<StrikeOperations>(
        Entities, Clock,
        StrikeOperations::Services{
            .Physics = &physics, .LocalCollision = sets, .Events = events, .Queries = &queries });
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Strikes));
}

void EngineVocabularyBindings::BindContactLines(ContactLineSystem& lines, VerbDispatcher& verbs,
                                                AuthoredQueryDispatcher& queries)
{
    Generated.push_back(BindAuthoredApi(&verbs, &queries, lines));
}

void EngineVocabularyBindings::BindFluidSolids(FluidSolidSystem& solids, VerbDispatcher& verbs)
{
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, solids));
}

void EngineVocabularyBindings::BindInteraction(const PhysicsWorld& physics, AuthoredEventDispatcher& events,
                                               VerbDispatcher& verbs,
                                               const LocalCollisionSets* sets)
{
    Interaction = std::make_unique<InteractUseOperations>(Entities, physics, events, sets);
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *Interaction));
}

void EngineVocabularyBindings::BindPhysics(const PhysicsWorld& physics, AuthoredQueryDispatcher& queries,
                                           const LocalCollisionSets* sets)
{
    Decisions->PredictThrough(physics);
    Physics = std::make_unique<PhysicsQueryOperations>(physics, Entities, sets);
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Physics));
    Sensors = std::make_unique<SensorQueries>(Entities);
    Generated.push_back(BindAuthoredApi(nullptr, &queries, *Sensors));
}

void EngineVocabularyBindings::BindJoints(JointBinding& joints, VerbDispatcher& verbs,
                                          AuthoredQueryDispatcher& queries)
{
    Joints = std::make_unique<JointOperations>(Entities, joints);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Joints));
}

void EngineVocabularyBindings::BindSceneSpawns(RuntimeWorld& runtime, const SceneSpawnService& spawns,
                                               HeldSceneSpawns& held, const LocalCollisionSets* sets,
                                               VerbDispatcher& verbs)
{
    SceneSpawns = std::make_unique<SceneSpawnOperations>(runtime, spawns, held, sets);
    Generated.push_back(BindAuthoredApi(&verbs, nullptr, *SceneSpawns));
}

void EngineVocabularyBindings::BindVehicles(const VehicleBinding& vehicles, PhysicsWorld& physics,
                                            VerbDispatcher& verbs, AuthoredQueryDispatcher& queries)
{
    Vehicles = std::make_unique<VehicleOperations>(Entities, vehicles, physics);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Vehicles));
}

void EngineVocabularyBindings::BindCarrying(PhysicsWorld& physics, const BodyCarrySystem& carries,
                                            VerbDispatcher& verbs, AuthoredQueryDispatcher& queries)
{
    Carrying = std::make_unique<CarryOperations>(Entities, physics, carries);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Carrying));
}

void EngineVocabularyBindings::BindSeats(CharacterMoverPool& movers, VerbDispatcher& verbs,
                                         AuthoredQueryDispatcher& queries)
{
    Seats = std::make_unique<SeatOperations>(Entities, movers);
    Generated.push_back(BindAuthoredApi(&verbs, &queries, *Seats));
}
