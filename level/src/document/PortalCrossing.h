#pragma once

#include <math/geometry/3d/ApertureFrame.h>

#include <span>
#include <vector>

class EditorDocument;

// The openings of the document that can be passed, in its world frame.
[[nodiscard]] std::vector<ApertureFrame> PortalFramesOf(const EditorDocument& document);
[[nodiscard]] bool CrossesAny(std::span<const ApertureFrame> portals, const Vec3d& from, const Vec3d& to);
