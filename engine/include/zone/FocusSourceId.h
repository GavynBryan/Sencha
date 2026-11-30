#pragma once

#include <core/identity/StrongId.h>

#include <cstdint>

// Who a residency demand is on behalf of.
//
// A zone-layer identity on purpose: an authority streams around every player at
// once, but "player" is a networking word and this module does not have one. The
// net layer maps a PeerId onto a source id and the policy never learns which is
// which, so the same merge serves a server holding sixteen neighborhoods, an
// editor previewing one, and a split-screen game that has no session at all.
using FocusSourceId = StrongId<struct FocusSourceIdTag, uint32_t>;

// What a single-focus caller is: source one. Named so the single-source
// overloads and the span ones describe the same thing rather than two things
// that happen to agree.
inline constexpr FocusSourceId kPrimaryFocusSource{ 1 };
