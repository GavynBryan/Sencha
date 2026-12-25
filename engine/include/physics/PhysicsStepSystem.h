#pragma once

#include <core/logging/LoggingProvider.h>
#include <core/logging/RepeatedFailureLog.h>

#include <physics/BodiesAtApertures.h>
#include <physics/CharacterMoverPool.h>
#include <physics/CollisionShapeCache.h>
#include <physics/FluidBuoyancy.h>
#include <physics/FluidSolidColliders.h>
#include <physics/JointBinding.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/VehicleBinding.h>

#include <cstdint>

class World;
struct PhysicsContext;
struct ZoneResidencyContext;

// Owns the single retained physics scene for one simulation. Rigid bodies and
// character movers are simulation-wide backend records keyed by ordinary
// EntityId; storage partitions only control residency inside that scene.
class PhysicsStepSystem
{
public:
    PhysicsStepSystem();
    ~PhysicsStepSystem();

    void ZoneResidency(ZoneResidencyContext& ctx);
    void Physics(PhysicsContext& ctx);
    // Matches the bodies to colliders written since the last step, for what sweeps against them before the next.
    void SyncBodiesBetweenTicks(World& world);

    [[nodiscard]] PhysicsWorld& GetSimulation() { return Simulation; }
    [[nodiscard]] const PhysicsWorld& GetSimulation() const { return Simulation; }
    [[nodiscard]] CollisionShapeCache& GetShapeCache() { return Shapes; }
    [[nodiscard]] CharacterMoverPool& GetCharacterMovers()
    {
        return Characters;
    }
    [[nodiscard]] RigidBodyBinding& GetRigidBodies()
    {
        return Bodies;
    }
    [[nodiscard]] BodiesAtApertures& GetBodiesAtApertures() { return AtApertures; }
    [[nodiscard]] JointBinding& GetJoints() { return Joints; }
    [[nodiscard]] const JointBinding& GetJoints() const { return Joints; }
    [[nodiscard]] const VehicleBinding& GetVehicles() const { return Vehicles; }
    // Must outlive this.
    void SetDataAssets(const DataAssetCache* assets) { Vehicles.SetDataAssets(assets); }
    void SetLog(Logger* log)
    {
        Log = log;
        Vehicles.SetLog(log);
        Joints.SetLog(log);
        CollisionSets.SetLog(log);
    }

private:
    CollisionShapeCache Shapes;
    PhysicsWorld Simulation;
    FluidSolidColliders FluidSolids;
    RigidBodyBinding Bodies;
    VehicleBinding Vehicles;
    JointBinding Joints;
    FluidBuoyancy Buoyancy;
    // Before the movers that read it, and removed before the world it builds bodies in.
    LocalCollisionSets CollisionSets;
    BodiesAtApertures AtApertures;
    CharacterMoverPool Characters;
    int CollisionSteps = 1;
    Logger* Log = nullptr;
    PhysicsCapacityFailures ReportedFailures;
    RepeatedFailureLog CapacityLog;
    std::uint64_t ReportedBeyondReach = 0;
    RepeatedFailureLog ReachLog;

    void ReportCapacityFailures();
    void ReportBeyondReach();
};
