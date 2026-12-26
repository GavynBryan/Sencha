#include <carry/CarriedPairs.h>

#include <ecs/World.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>

#include <algorithm>

namespace
{
// Metres between a carrier and what it let go before they meet again.
constexpr float kApart = 0.02f;
} // namespace

void CarriedPairs::Update(const World& world, std::span<const CarriedPair> carried)
{
    for (const CarriedPair& pair : carried)
        if (std::ranges::find(Passing, pair, &PassingPair::Pair) == Passing.end())
            Passing.push_back({ .Pair = pair });

    for (PassingPair& passing : Passing)
    {
        const PhysicsBodyId now = BodyOf(world, passing.Pair.Carrier);
        if (!now.IsValid() || now == passing.CarrierBody)
            continue;
        passing.CarrierBody = now;
        Physics.ExcludePair(now, passing.Pair.Body, PairExclusion::Carried);
    }

    std::erase_if(Passing, [&](const PassingPair& passing) {
        const bool isCarried = std::ranges::find(carried, passing.Pair) != carried.end();
        if (isCarried || Physics.AreWithin(passing.CarrierBody, passing.Pair.Body, kApart))
            return false;
        Physics.IncludePair(passing.CarrierBody, passing.Pair.Body, PairExclusion::Carried);
        return true;
    });
}

PhysicsBodyId CarriedPairs::BodyOf(const World& world, EntityId carrier) const
{
    if (const PhysicsBodyId mover = Movers != nullptr ? Movers->BodyOf(world, carrier) : PhysicsBodyId{};
        mover.IsValid())
        return mover;
    const PhysicsBodyLink* link = world.TryGetIfRegistered<PhysicsBodyLink>(carrier);
    return link != nullptr ? link->Body : PhysicsBodyId{};
}
