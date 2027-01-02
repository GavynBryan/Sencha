#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

// VK_EXT_debug_utils command labels and object names, in the VulkanBarriers
// free-function style. Load() resolves the entry points once per process;
// every call no-ops when the extension is absent or Load was never called.
// Command labels are per-frame commands and are emitted only while the
// profile mode is Gpu or above (the caller's gate); object names are
// creation-time metadata and cost nothing per frame.
//
// When render profiling is compiled out Load() resolves nothing, so every call
// no-ops and call sites carry no #ifdefs.
namespace VulkanDebugLabels
{
    void Load(VkInstance instance);
    void BeginLabel(VkCommandBuffer cmd, const char* name);
    void EndLabel(VkCommandBuffer cmd);
    void InsertLabel(VkCommandBuffer cmd, const char* name);
    void NameObject(VkDevice device, VkObjectType type, std::uint64_t handle,
                    const char* name);
}
