#pragma once

#include <net/NetSession.h>

#include <cstddef>
#include <span>

class Engine;
class FixedSimulationLoop;
class Logger;

// What the frame's net phases do for content: the authority tells the other machines which cosmetic verbs its
// content ran, which it holds and how far each logic graph has got, and they show and follow it.
// docs/gameplay/responses.md, "Authority and the network".

// Authority, once a frame and before the snapshot, which forgets the identities of what died since the last one.
void PublishContent(Engine& engine, NetSession& session, const FixedSimulationLoop& clock, double seconds, Logger& log);

// False for a payload that is not content's, which the caller still has to answer.
[[nodiscard]] bool ReceiveContent(Engine& engine, NetSessionRole role, std::span<const std::byte> payload,
                                  double tickSeconds, Logger& log);

// Once a frame, after everything that arrived was applied and also when nothing did. Does nothing on the authority.
void FollowContent(Engine& engine, Logger& log);

// Everything told in a session that is over, and what was held here for it.
void ForgetToldContent(Engine& engine, Logger& log);
