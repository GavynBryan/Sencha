#pragma once

#include <spatial/acoustic/ZoneAcoustics.h>

#include <vector>

class WorldDocument;

// The world links that join two apertures of the focused level, as the game would join them, with the level called
// `zone`. Those the world's validation has an error for are left out.
[[nodiscard]] std::vector<AcousticLink> LinksWithinFocus(const WorldDocument& world, ZoneId zone);
