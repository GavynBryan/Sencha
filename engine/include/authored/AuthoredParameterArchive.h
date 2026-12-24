#pragma once

#include <authored/AuthoredParameters.h>
#include <core/serialization/Archive.h>

#include <span>
#include <string_view>
#include <vector>

// The settings a record gives a definition, as a list of {key, value} or {key, text}
// under `field`, left out when empty. For a text archive: a binary one holds no lists.
void WriteAuthoredParameterValues(IWriteArchive& archive, std::string_view field,
                                  std::span<const AuthoredParameterValue> given);
void ReadAuthoredParameterValues(IReadArchive& archive, std::string_view field,
                                 std::vector<AuthoredParameterValue>& out);

// The same list as a composition sees it: merged by key.
[[nodiscard]] DataFieldSchema AuthoredParameterValuesComposition(std::string_view field);
