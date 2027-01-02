#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>
#include <physics/PhysicsTypes.h>

class CharacterMover;
struct CharacterController;
class LocalCollisionSets;
class PhysicsWorld;
struct LocalCollisionChoice;
struct LocalCollisionKey;
class SensorOverlaps;
class StoragePartitionSet;
class World;
struct KeyedAperture;
struct KinematicState;
struct LocalTransform;
struct MotionRequest;
struct SupportState;

// Where one sweep took a character's capsule centre.
struct CharacterSweep
{
    EntityId Entity{};
    Vec3d From = Vec3d::Zero();
    Vec3d To = Vec3d::Zero();
};

// How long one step of a character is.
struct CharacterTime
{
    float Seconds = 0.0f; // of its own time
    float Scale = 1.0f;   // its own seconds to one of the world's: below one it is slowed
};

// Whether the aperture refuses the character for a reason every machine works out alike,
// so the level's floor there stays closed to it (docs/zone/links.md, "Openings in a floor").
using ApertureClosedToFn = bool (*)(const World& world, EntityId character, LocalCollisionKey aperture);

// What its profile has a character's capsule be and meet.
[[nodiscard]] CollisionFilter CharacterCollision(const World& world, const CharacterController& controller);

// Simulation-wide pool for CharacterMover backend objects. One pool serves the
// unified runtime World; storage partitions only control which movers are
// resident and driven during the current physics domain.
class CharacterMoverPool
{
public:
    // With `localCollision`, a character at an aperture collides with its local
    // collision set in place of the level's static geometry.
    explicit CharacterMoverPool(PhysicsWorld& world, LocalCollisionSets* localCollision = nullptr);
    ~CharacterMoverPool();

    CharacterMoverPool(const CharacterMoverPool&) = delete;
    CharacterMoverPool& operator=(const CharacterMoverPool&) = delete;

    void Reconcile(
        World& world,
        const StoragePartitionSet& partitions);
    void Drive(
        World& world,
        const StoragePartitionSet& partitions,
        float dt);

    void EvictPartition(
        World& world,
        StoragePartitionId partition);
    void EvictAll(World& world);
    void ObserveSensors(SensorOverlaps& observations);

    // Advance one character one step from an explicit request, writing back the
    // same state Drive writes. Prediction replay re-runs the ticks a client has
    // not had answered yet, and it has to move the pawn through the code the
    // live tick uses rather than through an approximation of it -- two rulebooks
    // for one character is the divergence it exists to remove.
    //
    // Safe to call repeatedly outside the physics step. What moves stands still
    // between the calls, but a character still pushes it and is struck by it.
    [[nodiscard]] bool Step(World& world, EntityId entity,
                            const MotionRequest& request, CharacterTime time,
                            CharacterSweep* swept = nullptr);

    // While on, Drive records every sweep it makes until the caller clears them;
    // what reads them acts after Drive, outside its query. Off costs nothing.
    void RecordSweeps(bool record) { RecordingSweeps = record; }
    [[nodiscard]] bool RecordsSweeps() const { return RecordingSweeps; }
    [[nodiscard]] std::span<const CharacterSweep> RecordedSweeps() const { return Sweeps; }
    void ClearRecordedSweeps() { Sweeps.clear(); }

    // The apertures characters are met through from here on. None costs nothing.
    void Watch(std::vector<KeyedAperture> apertures);

    // Who may fall through a floor is not the pool's to know; none set, every floor opens.
    void SetApertureClosedTo(ApertureClosedToFn closed) { ClosedTo = closed; }

    // Move a character and its authored transform without the presentation
    // snap. Reconciliation returns the pawn to a position it is already near and
    // blends across the residual; a relocation carries the history across itself.
    [[nodiscard]] bool RestorePosition(World& world, EntityId entity,
                                       const Vec3d& position);

    // CharacterMover::FindContacts, moving and standing as the entity's components say.
    void FindContacts(const World& world, EntityId entity);

    // RestorePosition, then a history snap. Used by world-partition threshold
    // clamps and explicit gameplay teleports so the next physics tick cannot
    // restore the pre-clamp position.
    [[nodiscard]] bool SetPosition(World& world, EntityId entity,
                                   const Vec3d& position);

    // The static geometry the entity's next sweep meets if it goes `travel`: the level's, or the local set of
    // an aperture it is at.
    [[nodiscard]] StaticCollisionSource StaticCollisionOf(const World& world, EntityId entity, const Vec3d& travel);

    // Makes the entity's capsule this tall about its centre, with no look at what is in the way
    // (CharacterHasRoomAt). Its CharacterController is the caller's to keep in step.
    void SetHeight(const World& world, EntityId entity, float height);

    [[nodiscard]] const PhysicsWorld& Physics() const { return *Simulation; }
    [[nodiscard]] LocalCollisionSets* LocalCollision() const { return Sets; }
    [[nodiscard]] size_t MoverCount() const;
    // CharacterMover::Body of the entity's mover; none for an entity without one.
    [[nodiscard]] PhysicsBodyId BodyOf(const World& world, EntityId entity) const;
    [[nodiscard]] uint64_t ReconcilePasses() const
    {
        return ReconcileCount;
    }

private:
    struct State;

    bool Ready(const World& world) const;
    bool ReadyToDrive(const World& world) const;
    State& EnsureState(World& world);
    void ApplyChangedProfiles(const World& world, const StoragePartitionSet& partitions);
    // Before any of them moves: one that sits is in nobody's way, one that is not simulated here is met where its
    // transform is, and each is met through the aperture it stands at.
    void SettleBeforeMoves(World& world);
    // The watched aperture `slot` stands at, or the one it is furthest into; null away from any.
    [[nodiscard]] const KeyedAperture* ApertureAt(const World& world, uint32_t slot) const;
    // The one place a character is swept and its results written back. Drive
    // calls it per row of a chunk, Step calls it for one entity; nothing else
    // moves a character.
    CharacterSweep Sweep(const World& world, EntityId entity, uint32_t slot, const MotionRequest& request,
                         CharacterTime time, float gravityStrength, KinematicState& kinematics, SupportState& support,
                         LocalTransform& transform);
    [[nodiscard]] LocalCollisionChoice ChooseStaticCollision(const World& world, EntityId entity, uint32_t slot,
                                                             const MotionRequest& request, const Vec3d& up,
                                                             float dt);

    PhysicsWorld* Simulation;
    LocalCollisionSets* Sets = nullptr;
    ApertureClosedToFn ClosedTo = nullptr;
    bool RecordingSweeps = false;
    std::vector<CharacterSweep> Sweeps;
    std::vector<KeyedAperture> Apertures;
    std::unique_ptr<State> S;
    uint64_t LastStructuralVersion = 0;
    uint64_t ReconcileCount = 0;
};

enum class CharacterPlacement : uint8_t
{
    // Where it already nearly is: drawn moving there.
    Continuous,
    // A placement the frame should not blend through.
    Snapped,
};

// Puts a character's capsule centre at `centre`: through its mover when it has
// one, since the transform is a copy the next sweep overwrites, and onto its
// transforms either way.
void PlaceCharacterCentre(World& world, CharacterMoverPool* movers, EntityId entity, const Vec3d& centre,
                          CharacterPlacement placement);
