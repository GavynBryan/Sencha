#include <graphics/vulkan/ShaderPairPipeline.h>

#include <volk.h>

#include <core/logging/Logger.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanShaderCache.h>


bool ShaderPairPipeline::Setup(const RendererServices& services, const ShaderPairPipelineConfig& config, Logger* log)
{
    Teardown();
    Name = config.Name;
    Log = log;

    const auto refuse = [&](const char* reason) {
        if (log != nullptr)
            log->Error("{}: {}; nothing will be drawn", Name, reason);
        Teardown();
        return false;
    };
    if (config.PushConstantBytes == 0)
        return refuse("no push constant block declared");
    if (config.PushConstantBytes > kGuaranteedPushConstantBytes)
    {
        if (log != nullptr)
            log->Error("{}: a {}-byte push constant block is over the {} bytes every Vulkan device offers; nothing will be drawn",
                       Name, config.PushConstantBytes, kGuaranteedPushConstantBytes);
        return false;
    }
    if (services.Device == nullptr)
        return refuse("no device service");
    if (services.Shaders == nullptr)
        return refuse("no shader cache service");
    if (services.Pipelines == nullptr)
        return refuse("no pipeline cache service");
    if (services.Descriptors == nullptr)
        return refuse("no descriptor cache service");

    Device = services.Device->GetDevice();
    Shaders = services.Shaders;
    Pipelines = services.Pipelines;
    PushConstantBytes = config.PushConstantBytes;
    PushStages = config.PushStages;
    VertexShader = Shaders->CreateModuleFromSpirv(config.VertexSpirv.data(),
                                                  static_cast<std::uint32_t>(config.VertexSpirv.size()), Name);
    FragmentShader = Shaders->CreateModuleFromSpirv(config.FragmentSpirv.data(),
                                                    static_cast<std::uint32_t>(config.FragmentSpirv.size()), Name);
    if (!VertexShader.IsValid() || !FragmentShader.IsValid())
        return refuse("a shader module could not be created");

    Layout = services.Descriptors->GetPipelineLayout({ { PushStages, 0, PushConstantBytes } });
    if (Layout == VK_NULL_HANDLE)
        return refuse("the pipeline layout could not be created");
    return true;
}

void ShaderPairPipeline::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    Device = VK_NULL_HANDLE;
    Shaders = nullptr;
    Pipelines = nullptr;
    VertexShader = {};
    FragmentShader = {};
    Layout = VK_NULL_HANDLE;
    PushConstantBytes = 0;
    PushStages = 0;
    LoggedPushMismatch = false;
}

VkPipeline ShaderPairPipeline::Build(GraphicsPipelineDesc state, const AttachmentFormatKey& formats,
                                     const char* name) const
{
    if (!IsReady())
        return VK_NULL_HANDLE;

    state.VertexShader = VertexShader;
    state.FragmentShader = FragmentShader;
    state.Layout = Layout;
    state.ColorFormats = { formats.Color };
    state.DepthFormat = formats.Depth;
    state.StencilFormat = formats.Stencil;
    const VkPipeline pipeline = Pipelines->GetGraphicsPipeline(state);
    if (pipeline != VK_NULL_HANDLE)
        VulkanDebugLabels::NameObject(Device, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<std::uint64_t>(pipeline),
                                      name != nullptr ? name : Name);
    return pipeline;
}

void ShaderPairPipeline::PushBytes(VkCommandBuffer cmd, std::span<const std::byte> block)
{
    if (block.size() != PushConstantBytes)
    {
        if (Log != nullptr && !LoggedPushMismatch)
            Log->Error("{}: a {}-byte block was pushed to a {}-byte push constant range; it was not pushed", Name,
                       block.size(), PushConstantBytes);
        LoggedPushMismatch = true;
        return;
    }
    if (!IsReady())
        return;
    vkCmdPushConstants(cmd, Layout, PushStages, 0, PushConstantBytes, block.data());
}
