#pragma once

#include <spatial/acoustic/ZoneAcoustics.h>

#include <vector>

class EditorDocument;

// Every world link the level holds that joins two of its own apertures, as the game would join them, with the level
// called `zone`.
[[nodiscard]] std::vector<AcousticLink> LinksWithin(const EditorDocument& level, ZoneId zone);
