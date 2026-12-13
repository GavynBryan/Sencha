#include <graphics/vulkan/MeshClip.h>

#include <graphics/vulkan/VulkanDeviceService.h>

#include <cassert>

MeshClipMethod MeshClipMethodOf(const VulkanDeviceService* device)
{
    return device != nullptr && device->GetEnabledFeatures().shaderClipDistance == VK_TRUE
        ? MeshClipMethod::ClipDistance
        : MeshClipMethod::Discard;
}

Mat4 WorldWithClipPlaneInBottomRow(const Mat4& world, const Plane& plane)
{
    assert(world.Data[3][0] == 0.0f && world.Data[3][1] == 0.0f && world.Data[3][2] == 0.0f
           && world.Data[3][3] == 1.0f);
    Mat4 packed = world;
    packed.Data[3][0] = plane.Normal.X;
    packed.Data[3][1] = plane.Normal.Y;
    packed.Data[3][2] = plane.Normal.Z;
    packed.Data[3][3] = plane.D;
    return packed;
}
