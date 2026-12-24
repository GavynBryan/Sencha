#pragma once

#include <render/extract/Camera.h>

#include <cstdint>

// The camera that draws face `face` of a cube pictured from `point`, in Vulkan's order: +X, -X, +Y, -Y, +Z, -Z.
// It is right-handed, as every camera, and a cube's faces are not: the image is the face mirrored left to right.
[[nodiscard]] CameraRenderData ReflectionFaceCamera(const Vec3d& point, std::uint32_t face);
