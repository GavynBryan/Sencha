#include <graphics/vulkan/VulkanDeviceService.h>

#include <volk.h>

#include <graphics/vulkan/VulkanPhysicalDeviceService.h>

#include <array>
#include <cstring>
#include <set>

namespace
{
    // VkPhysicalDeviceFeatures is a sequence of VkBool32 and nothing else.
    constexpr std::size_t kFeatureCount = sizeof(VkPhysicalDeviceFeatures) / sizeof(VkBool32);
    static_assert(sizeof(VkPhysicalDeviceFeatures) == kFeatureCount * sizeof(VkBool32));

    std::array<VkBool32, kFeatureCount> FeatureFlags(const VkPhysicalDeviceFeatures& features)
    {
        std::array<VkBool32, kFeatureCount> flags{};
        std::memcpy(flags.data(), &features, sizeof(features));
        return flags;
    }

    VkPhysicalDeviceFeatures RequiredAndAvailableOptional(const VulkanBootstrapPolicy& policy,
                                                          const VkPhysicalDeviceFeatures& available)
    {
        std::array<VkBool32, kFeatureCount> enabled = FeatureFlags(policy.DeviceFeatures);
        const std::array<VkBool32, kFeatureCount> optional = FeatureFlags(policy.OptionalDeviceFeatures);
        const std::array<VkBool32, kFeatureCount> has = FeatureFlags(available);
        for (std::size_t feature = 0; feature < kFeatureCount; ++feature)
            if (optional[feature] == VK_TRUE && has[feature] == VK_TRUE)
                enabled[feature] = VK_TRUE;
        VkPhysicalDeviceFeatures features{};
        std::memcpy(&features, enabled.data(), sizeof(features));
        return features;
    }
} // namespace

VulkanDeviceService::VulkanDeviceService(
    LoggingProvider& logging,
    VulkanPhysicalDeviceService& physicalDevice,
    const VulkanBootstrapPolicy& policy)
    : Log(logging.GetLogger<VulkanDeviceService>())
    , PhysicalDevice(physicalDevice.GetPhysicalDevice())
    , EnabledDeviceExtensions(physicalDevice.GetEnabledDeviceExtensions())
{
    if (!physicalDevice.IsValid())
    {
        Log.Error("Cannot create logical device: VulkanPhysicalDeviceService is not valid");
        return;
    }

    if (!CreateLogicalDevice(physicalDevice, policy))
    {
        Log.Error("Failed to create logical device");
    }
}

VulkanDeviceService::~VulkanDeviceService()
{
    if (Device != VK_NULL_HANDLE)
    {
        vkDeviceWaitIdle(Device);
        vkDestroyDevice(Device, nullptr);
        Log.Info("Vulkan logical device destroyed");
    }
}

bool VulkanDeviceService::CreateLogicalDevice(
    VulkanPhysicalDeviceService& physicalDevice,
    const VulkanBootstrapPolicy& policy)
{
    const auto& queueFamilies = physicalDevice.GetQueueFamilies();

    std::set<uint32_t> uniqueFamilies;
    if (queueFamilies.HasGraphics()) uniqueFamilies.insert(*queueFamilies.Graphics);
    if (queueFamilies.HasPresent())  uniqueFamilies.insert(*queueFamilies.Present);
    if (queueFamilies.HasCompute())  uniqueFamilies.insert(*queueFamilies.Compute);
    if (queueFamilies.HasTransfer()) uniqueFamilies.insert(*queueFamilies.Transfer);

    float queuePriority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    queueCreateInfos.reserve(uniqueFamilies.size());

    for (uint32_t family : uniqueFamilies)
    {
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(queueInfo);
    }

    // Sencha floor: Vulkan 1.3 with synchronization2 + dynamicRendering, plus
    // the Vulkan 1.2 descriptor-indexing set the bindless descriptor cache
    // relies on. Physical-device selection has already verified support.
    VkPhysicalDeviceVulkan12Features v12{};
    v12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    v12.descriptorIndexing = VK_TRUE;
    v12.runtimeDescriptorArray = VK_TRUE;
    v12.descriptorBindingPartiallyBound = VK_TRUE;
    v12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    v12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    v12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;

    VkPhysicalDeviceVulkan13Features v13{};
    v13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    v13.pNext = &v12;
    v13.synchronization2 = VK_TRUE;
    v13.dynamicRendering = VK_TRUE;
    // Fragment shaders that `discard` (e.g. the editor grid) make glslang emit the
    // SPIR-V DemoteToHelperInvocation capability, which requires this feature.
    // Core in Vulkan 1.3 (already required), so enabling it is free + portable.
    v13.shaderDemoteToHelperInvocation = VK_TRUE;

    void* featuresChainHead = &v13;

    auto hasEnabledExt = [&](const char* name) {
        for (const auto* ext : EnabledDeviceExtensions)
        {
            if (ext && std::strcmp(ext, name) == 0) return true;
        }
        return false;
    };

    VkPhysicalDevicePresentIdFeaturesKHR presentIdFeatures{};
    VkPhysicalDevicePresentWaitFeaturesKHR presentWaitFeatures{};
    const bool presentIdEnabled = hasEnabledExt(VK_KHR_PRESENT_ID_EXTENSION_NAME);
    const bool presentWaitEnabled = hasEnabledExt(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);

    if (presentIdEnabled)
    {
        presentIdFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
        presentIdFeatures.presentId = VK_TRUE;
        presentIdFeatures.pNext = featuresChainHead;
        featuresChainHead = &presentIdFeatures;
    }

    if (presentWaitEnabled)
    {
        presentWaitFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
        presentWaitFeatures.presentWait = VK_TRUE;
        presentWaitFeatures.pNext = featuresChainHead;
        featuresChainHead = &presentWaitFeatures;
    }

    VkPhysicalDeviceFeatures2 features2{};
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features2.pNext = featuresChainHead;
    features2.features = RequiredAndAvailableOptional(policy, physicalDevice.GetAvailableFeatures());

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = &features2;
    createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = nullptr;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(EnabledDeviceExtensions.size());
    createInfo.ppEnabledExtensionNames = EnabledDeviceExtensions.data();

    VkResult result = vkCreateDevice(PhysicalDevice, &createInfo, nullptr, &Device);
    if (result != VK_SUCCESS)
    {
        Log.Error("vkCreateDevice failed with code {}", static_cast<int>(result));
        Device = VK_NULL_HANDLE;
        return false;
    }

    EnabledFeatures = features2.features;
    Log.Info("Vulkan logical device created; clip distances {}",
             EnabledFeatures.shaderClipDistance == VK_TRUE ? "enabled" : "not enabled");
    return true;
}
