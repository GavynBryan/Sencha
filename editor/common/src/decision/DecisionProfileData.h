#pragma once

#include <logic/decision/DecisionProfile.h>

#include <optional>
#include <string_view>

class DataDocumentStore;
struct DataSchema;

// Whether data of this type is a decision profile, or a game's own record with one inline.
[[nodiscard]] bool HoldsDecisionProfile(const DataSchema& schema);

// The profile a data asset holds, as its document stands; none while it does not read as one.
[[nodiscard]] std::optional<DecisionProfile> ReadDecisionProfile(const DataDocumentStore& documents,
                                                                 std::string_view virtualPath);
