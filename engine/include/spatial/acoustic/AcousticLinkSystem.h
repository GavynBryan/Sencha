#pragma once

#include <spatial/acoustic/ZoneAcoustics.h>

#include <vector>

class World;
struct PreSimulateContext;

// Keeps the AcousticZones of the World joined through its active world links. After ResolvedLinksSystem.
class AcousticLinkSystem
{
public:
    void PreSimulate(PreSimulateContext& context);
    void Update(World& world);

private:
    std::vector<AcousticLink> Active;
};
