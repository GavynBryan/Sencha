#pragma once

class DataSubtypeAuthoringRegistry;
class ProjectVocabulary;
struct RuntimeAssets;

// Gives every type of data that holds a DecisionProfile the situation lab beside its own fields: a game has a type of
// its own for what its agents decide with, known once its module has loaded.
void RegisterDecisionProfileAuthoring(DataSubtypeAuthoringRegistry& registry, RuntimeAssets& assets,
                                      ProjectVocabulary& vocabulary);
