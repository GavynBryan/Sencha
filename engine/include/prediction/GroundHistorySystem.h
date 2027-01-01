#pragma once

#include <prediction/GroundHistory.h>

class SystemOrder;
struct PhysicsContext;

// Keeps the GroundHistory of the character this process predicts. After every system that moves characters.
class GroundHistorySystem
{
public:
    explicit GroundHistorySystem(const PhysicsWorld& physics) : Simulation(&physics) {}

    static void Order(SystemOrder& order);
    void Physics(PhysicsContext& ctx);

    [[nodiscard]] GroundHistory& History() { return Kept; }

private:
    const PhysicsWorld* Simulation;
    GroundHistory Kept;
};
