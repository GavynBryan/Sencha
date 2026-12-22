#include <graphics/vulkan/VulkanInstanceService.h>

#include <volk.h>

#include <algorithm>
#include <cstring>

static constexpr const char* ValidationLayerName = "VK_LAYER_KHRONOS_validation";

namespace
{
    bool ContainsExtension(const std::vector<const char*>& extensions, const char* extension)
    {
        return std::any_of(extensions.begin(), extensions.end(),
            [extension](const char* existing)
            {
                return std::strcmp(existing, extension) == 0;
            });
    }

    void AddUniqueExtension(std::vector<const char*>& extensions, const char* extension)
    {
        if (!ContainsExtension(extensions, extension))
        {
            extensions.push_back(extension);
        }
    }

    const char* ValidationFeatureName(VkValidationFeatureEnableEXT feature)
    {
        switch (feature)
        {
        case VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT:
            return "synchronization";
        case VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT:
            return "gpu-assisted";
        case VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT:
            return "best-practices";
        default:
            return "?";
        }
    }
}

VulkanInstanceService::VulkanInstanceService(LoggingProvider& logging,
                                             const VulkanBootstrapPolicy& policy)
    : Log(logging.GetLogger<VulkanInstanceService>())
{
    if (volkInitialize() != VK_SUCCESS)
    {
        Log.Error("No Vulkan loader on this machine; install the graphics driver's Vulkan support");
        return;
    }

    if (policy.EnableValidation && !CheckValidationLayerSupport())
    {
        Log.Warn("Validation layers requested but not available. Continuing without them.");
    }
    else
    {
        ValidationEnabled = policy.EnableValidation;
    }

    VkApplicationInfo appInfo{};
    appInfo.sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName   = policy.AppName.c_str();
    appInfo.applicationVersion = policy.AppVersion;
    appInfo.pEngineName        = "Sencha";
    appInfo.engineVersion      = VK_MAKE_API_VERSION(0, 1, 0, 0);
    appInfo.apiVersion         = policy.ApiVersion;

    auto extensions = BuildExtensionList(policy);

    VkInstanceCreateInfo createInfo{};
    createInfo.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo        = &appInfo;
    createInfo.enabledExtensionCount   = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
    // Outlives vkCreateInstance because the chain below points into it.
    std::vector<VkValidationFeatureEnableEXT> enabledValidationFeatures;
    VkValidationFeaturesEXT validationFeatures{};
    if (ValidationEnabled)
    {
        createInfo.enabledLayerCount   = 1;
        createInfo.ppEnabledLayerNames = &ValidationLayerName;

        debugCreateInfo = MakeDebugCreateInfo(this);
        createInfo.pNext = &debugCreateInfo;

        if (policy.ValidateSynchronization)
        {
            enabledValidationFeatures.push_back(
                VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT);
        }
        if (policy.ValidateGpuAssisted)
        {
            enabledValidationFeatures.push_back(
                VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT);
        }
        if (policy.ValidateBestPractices)
        {
            enabledValidationFeatures.push_back(
                VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT);
        }

        if (!enabledValidationFeatures.empty())
        {
            validationFeatures.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
            validationFeatures.enabledValidationFeatureCount =
                static_cast<uint32_t>(enabledValidationFeatures.size());
            validationFeatures.pEnabledValidationFeatures =
                enabledValidationFeatures.data();
            validationFeatures.pNext = &debugCreateInfo;
            createInfo.pNext = &validationFeatures;

            for (VkValidationFeatureEnableEXT feature : enabledValidationFeatures)
            {
                Log.Info("Validation feature enabled: {}",
                         ValidationFeatureName(feature));
            }
        }
    }

    VkResult result = vkCreateInstance(&createInfo, nullptr, &Instance);
    if (result != VK_SUCCESS)
    {
        Log.Error("vkCreateInstance failed with code {}", static_cast<int>(result));
        Instance = VK_NULL_HANDLE;
        return;
    }

    volkLoadInstance(Instance);
    Log.Info("Vulkan instance created successfully");

    if (ValidationEnabled)
    {
        SetupDebugMessenger();
    }
}

VulkanInstanceService::~VulkanInstanceService()
{
    if (DebugMessenger != VK_NULL_HANDLE)
    {
        DestroyDebugMessenger();
    }

    if (Instance != VK_NULL_HANDLE)
    {
        vkDestroyInstance(Instance, nullptr);
        Log.Info("Vulkan instance destroyed");
    }
}

bool VulkanInstanceService::CheckValidationLayerSupport() const
{
    uint32_t layerCount = 0;
    vkEnumerateInstanceLayerProperties(&layerCount, nullptr);

    std::vector<VkLayerProperties> available(layerCount);
    vkEnumerateInstanceLayerProperties(&layerCount, available.data());

    for (const auto& layer : available)
    {
        if (std::strcmp(layer.layerName, ValidationLayerName) == 0)
            return true;
    }

    return false;
}

bool VulkanInstanceService::CheckInstanceExtensionSupport(const char* extension) const
{
    uint32_t extensionCount = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);

    std::vector<VkExtensionProperties> available(extensionCount);
    vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, available.data());

    for (const auto& availableExtension : available)
    {
        if (std::strcmp(availableExtension.extensionName, extension) == 0)
        {
            return true;
        }
    }

    return false;
}

std::vector<const char*> VulkanInstanceService::BuildExtensionList(
    const VulkanBootstrapPolicy& policy) const
{
    std::vector<const char*> extensions;

    for (const auto* extension : policy.RequiredInstanceExtensions)
    {
        AddUniqueExtension(extensions, extension);
    }

    if (ValidationEnabled)
    {
        if (CheckInstanceExtensionSupport(VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
        {
            AddUniqueExtension(extensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }
        else
        {
            Log.Warn("Validation enabled but {} is not available", VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }
    }

    for (const auto* extension : policy.OptionalInstanceExtensions)
    {
        if (CheckInstanceExtensionSupport(extension))
        {
            AddUniqueExtension(extensions, extension);
        }
        else
        {
            Log.Info("Optional instance extension unavailable: {}", extension);
        }
    }

    Log.Info("Requesting {} instance extension(s):", extensions.size());
    for (const auto* ext : extensions)
    {
        Log.Info("  {}", ext);
    }

    return extensions;
}

void VulkanInstanceService::SetupDebugMessenger()
{
    auto createInfo = MakeDebugCreateInfo(this);

    auto func = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(Instance, "vkCreateDebugUtilsMessengerEXT"));

    if (!func)
    {
        Log.Warn("vkCreateDebugUtilsMessengerEXT not available");
        return;
    }

    VkResult result = func(Instance, &createInfo, nullptr, &DebugMessenger);
    if (result != VK_SUCCESS)
    {
        Log.Warn("Failed to set up debug messenger (code {})", static_cast<int>(result));
        DebugMessenger = VK_NULL_HANDLE;
    }
    else
    {
        Log.Info("Vulkan debug messenger created");
    }
}

void VulkanInstanceService::DestroyDebugMessenger()
{
    auto func = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(Instance, "vkDestroyDebugUtilsMessengerEXT"));

    if (func)
    {
        func(Instance, DebugMessenger, nullptr);
        Log.Info("Vulkan debug messenger destroyed");
    }

    DebugMessenger = VK_NULL_HANDLE;
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanInstanceService::DebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT /*type*/,
    const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
    void* userData)
{
    auto* self = static_cast<VulkanInstanceService*>(userData);
    const char* message = callbackData != nullptr && callbackData->pMessage != nullptr ? callbackData->pMessage
                                                                                       : "(no message)";

    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
        self->Log.Error("[Vulkan] {}", message);
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
        self->Log.Warn("[Vulkan] {}", message);
    else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT)
        self->Log.Info("[Vulkan] {}", message);
    else
        self->Log.Debug("[Vulkan] {}", message);

    return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT VulkanInstanceService::MakeDebugCreateInfo(void* userData)
{
    VkDebugUtilsMessengerCreateInfoEXT info{};
    info.sType           = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                         | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    info.messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                         | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                         | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = DebugCallback;
    info.pUserData       = userData;
    return info;
}
