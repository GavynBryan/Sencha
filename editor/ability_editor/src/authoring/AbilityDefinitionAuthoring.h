#pragma once

#include "data/DataSubtypeAuthoring.h"

#include <memory>

class ProjectVocabulary;

// An ability's fields that name another part of it, as a choice among the parts there are that fit; and on an op, only
// the fields its kind has.
[[nodiscard]] std::unique_ptr<IDataSubtypeAuthoring> CreateAbilityDefinitionAuthoring(ProjectVocabulary& vocabulary);
