#pragma once

#include "authoring/AnatomyActs.h"
#include "properties/PropertySource.h"

#include <functional>
#include <optional>

struct AnatomyAuthoring;

// What a number's text makes of the picked part, given the part as the edit began. None for text it cannot hold.
using AnatomyNumberChange = std::function<std::optional<AnatomyPartChange>(const AnatomyPart& before)>;

// A number of the picked part, seen as it is dragged and one undo when it is let go. Text it cannot hold ends the edit
// where it began.
PropertyEditResult PreviewAnatomyNumber(AnatomyAuthoring& body, const AnatomyNumberChange& change);
PropertyEditResult CommitAnatomyNumber(AnatomyAuthoring& body, const AnatomyNumberChange& change);
