#pragma once

#include <net/NetProtocol.h>
#include <world/GravityFrame.h>

#include <optional>

// A gravity frame in a message, as the bits the GravityFrame component is replicated as. Neither end takes one that is
// not finite. A reader takes any other, of whatever length, as the component's does.
[[nodiscard]] bool NetWriteGravityFrame(NetWriter& writer, const GravityFrame& frame);
[[nodiscard]] std::optional<GravityFrame> NetReadGravityFrame(NetReader& reader);
