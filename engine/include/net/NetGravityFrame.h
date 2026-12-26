#pragma once

#include <net/NetProtocol.h>
#include <world/GravityFrame.h>

#include <optional>

// A gravity frame in a message, as the bits the GravityFrame component is replicated as. Neither end takes one that is
// not finite. A reader takes any other as the component's does: the rotation need not be of unit length.
[[nodiscard]] bool NetWriteGravityFrame(NetWriter& writer, const GravityFrame& frame);
[[nodiscard]] std::optional<GravityFrame> NetReadGravityFrame(NetReader& reader);
