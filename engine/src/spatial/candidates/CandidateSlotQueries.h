#pragma once

#include <spatial/candidates/CandidateEvaluation.h>
#include <spatial/candidates/CandidatePoint.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class AuthoredQueryDispatcher;

// The query that fills `slot`, bound. Nothing, with a problem reported, when it is not declared or does not
// answer with places: an entity, a point, a CandidatePoint, or a list of any of them.
[[nodiscard]] std::optional<CandidateEvaluation::SlotQuery> BindSlotQuery(const CandidateSlotDesc& slot,
                                                                          std::uint8_t index,
                                                                          const CandidateBindEnvironment& environment,
                                                                          std::vector<std::string>& errors);

// Adds the places `query` answers `asker` with to `points`: none while it has no answer.
void AppendSlotAnswer(const CandidateEvaluation::SlotQuery& query, const AuthoredQueryDispatcher& queries, EntityId asker,
                      AuthoredArguments& arguments, AuthoredValue& answer, std::vector<CandidatePoint>& points);
