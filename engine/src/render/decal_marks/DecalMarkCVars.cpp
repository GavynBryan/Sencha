#include <render/decal_marks/DecalMarkCVars.h>

#include <core/console/LimitCVars.h>
#include <ecs/World.h>
#include <render/decal_marks/DecalMarks.h>

DecalMarks& RegisterDecalMarks(World& world, ConsoleRegistry& console, std::uint32_t framesInFlight)
{
    DecalMarks& marks = world.AddResource<DecalMarks>(framesInFlight);
    RegisterLiveLimit(console, "decals.max_pieces", marks.MaxPieces, 8192.0,
                      "The most pieces of marks alive at once, such as bullet holes; most marks are one piece. Past it "
                      "the oldest marks go. Startup sets aside 2 KiB for each, so it counts no higher than it was then.");
    RegisterLiveLimit(console, "decals.max_overlap", marks.MaxOverlap, 64.0,
                      "The most marks that lie over one another at one place. Past it the oldest of them goes.");
    return marks;
}
