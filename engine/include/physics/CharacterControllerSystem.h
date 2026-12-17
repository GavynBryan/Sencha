#pragma once

struct PhysicsContext;
class PhysicsStepSystem;

// Drives CharacterController entities through the simulation-wide mover pool
// owned by PhysicsStepSystem. The physics-domain partition set selects which
// movers reconcile and advance; dormant partitions retain component state but
// have no CharacterVirtual backend object.
class CharacterControllerSystem
{
public:
    explicit CharacterControllerSystem(PhysicsStepSystem& step);

    void Physics(PhysicsContext& ctx);

private:
    PhysicsStepSystem* Step;
};
