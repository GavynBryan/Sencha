#include <graphics/vulkan/ShaderPairPipeline.h>

#include <volk.h>

#include <core/logging/Logger.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanDeviceService.h>

#include <cassert>

bool ShaderPairPipeline::Setup(const RendererServices& services, const ShaderPairPipelineConfig& config, Logger* log)
{
    Name = config.Name;
    if (config.PushConstantBytes > kGuaranteedPushConstantBytes)
    {
        if (log != nullptr)
            log->Error("{}: a {}-byte push constant block is over the {} bytes every Vulkan device offers; nothing will be drawn",
                       Name, config.PushConstantBytes, kGuaranteedPushConstantBytes);
        return false;
    }
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    Shaders = services.Shaders;
    Pipelines = services.Pipelines;
    PushConstantBytes = config.PushConstantBytes;
    PushStages = config.PushStages;
    if (Shaders != nullptr && Pipelines != nullptr && services.Descriptors != nullptr && PushConstantBytes > 0)
    {
        VertexShader = Shaders->CreateModuleFromSpirv(config.VertexSpirv.data(),
                                                      static_cast<std::uint32_t>(config.VertexSpirv.size()), Name);
        FragmentShader = Shaders->CreateModuleFromSpirv(config.FragmentSpirv.data(),
                                                        static_cast<std::uint32_t>(config.FragmentSpirv.size()), Name);
        if (VertexShader.IsValid() && FragmentShader.IsValid())
            Layout = services.Descriptors->GetPipelineLayout({ { PushStages, 0, PushConstantBytes } });
    }
    if (Layout == VK_NULL_HANDLE && log != nullptr)
        log->Error("{}: setup failed; nothing will be drawn", Name);
    return Layout != VK_NULL_HANDLE;
}

void ShaderPairPipeline::Teardown()
{
    if (Shaders != nullptr)
    {
        Shaders->Destroy(VertexShader);
        Shaders->Destroy(FragmentShader);
    }
    *this = ShaderPairPipeline{};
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

void ShaderPairPipeline::Push(VkCommandBuffer cmd, std::span<const std::byte> block) const
{
    assert(block.size() == PushConstantBytes);
    vkCmdPushConstants(cmd, Layout, PushStages, 0, PushConstantBytes, block.data());
}
