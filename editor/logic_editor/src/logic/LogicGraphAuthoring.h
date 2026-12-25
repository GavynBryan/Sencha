#pragma once

#include "data/DataSubtypeAuthoring.h"

#include <memory>

class DataDocumentStore;
class ProjectVocabulary;
struct RuntimeAssets;

// A logic graph as a sheet: its states, and in each what it holds, its steps and the ways out, laid out from
// what each kind of step declares. Everything named is picked from what there is, and what goes by a name is
// renamed with it (docs/gameplay/logic-graphs.md, "Editing a graph").
[[nodiscard]] std::unique_ptr<IDataSubtypeAuthoring> CreateLogicGraphAuthoring(RuntimeAssets& assets,
                                                                               DataDocumentStore& documents,
                                                                               ProjectVocabulary& vocabulary);
