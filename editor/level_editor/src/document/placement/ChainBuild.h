#pragma once

#include <ecs/EntityId.h>

#include <string>
#include <vector>

class EditorDocument;
class EntityChangeRecorder;
struct ChainPlan;

// Puts a planned chain of `prefab` into the document: an empty entity at the anchor, and under it
// the placed links, the joints and the tie. Returns that entity; nothing when the prefab is refused.
[[nodiscard]] std::vector<EntityId> BuildChain(const std::string& prefab, const ChainPlan& plan,
                                               EditorDocument& document, EntityChangeRecorder& recorder);
