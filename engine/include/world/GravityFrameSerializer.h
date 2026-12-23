#pragma once

#include <world/serialization/IComponentSerializer.h>

#include <memory>

// The generated form of GravityFrame, read through CanonicalGravityFrame: what a person or a tool
// wrote is stored as SetGravityFrame would, and a rotation that is none fails the load.
[[nodiscard]] std::unique_ptr<IComponentSerializer> MakeGravityFrameSerializer();
