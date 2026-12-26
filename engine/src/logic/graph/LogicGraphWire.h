#pragma once

#include <logic/graph/LogicGraphRun.h>
#include <net/NetAuthoredValue.h>
#include <net/NetProtocol.h>

#include <cstddef>
#include <cstdint>

// How far a run has got, by places in its compiled graph, for a machine that compiled the same one.
// docs/gameplay/logic-graphs.md, "On other machines".

enum class LogicGraphToldAs : std::uint8_t
{
    Read,
    Malformed,
    // The two machines compiled the graph differently, so its places mean nothing here.
    OfAnotherCompile,
};

// Longer than this and a value is untold, so that one cannot crowd out the rest.
inline constexpr std::size_t kMostLogicGraphValueBytes = 2048;

// Of a run that has started, at the authority's `tick`. A value no other machine can be told is said to be untold,
// and one that is only too long for it is counted in `tooLong`.
[[nodiscard]] NetEncodeResult WriteLogicGraphRun(const LogicGraphRun& run, std::uint64_t tick, const NetWireNames& names,
                                                 NetWriter& out, std::uint32_t& tooLong);

// Into `run`, which was reset to the graph and whose waits then run by the authority's ticks. Anything but Read leaves
// it part written.
[[nodiscard]] LogicGraphToldAs ReadLogicGraphRun(NetReader& in, const NetWireNames& names, LogicGraphRun& run);
