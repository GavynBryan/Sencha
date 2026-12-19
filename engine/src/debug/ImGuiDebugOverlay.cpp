#include <debug/ImGuiDebugOverlay.h>

#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanFrameService.h>
#include <graphics/vulkan/VulkanInstanceService.h>
#include <graphics/vulkan/VulkanPhysicalDeviceService.h>
#include <graphics/vulkan/VulkanQueueService.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <platform/SdlWindow.h>
#include <runtime/RuntimeFrameLoop.h>

#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <array>

ImGuiDebugOverlay::ImGuiDebugOverlay(DebugService& debug,
                                     const RuntimeFrameLoop& frameLoop,
                                     SdlWindow& window,
                                     WindowTextInput& textInput,
                                     VulkanInstanceService& instance,
                                     VulkanFrameService& frames)
	: Debug(debug)
	, FrameLoop(frameLoop)
	, Window(window)
	, TextInput(textInput)
	, Instance(instance)
	, Frames(frames)
	, View(debug)
{
}

ImGuiDebugOverlay::~ImGuiDebugOverlay()
{
	Teardown();
}

bool ImGuiDebugOverlay::Setup(const RenderFeatureServices& services)
{
	Log = services.Logging ? &services.Logging->GetLogger<ImGuiDebugOverlay>() : nullptr;
	Valid = InitImGui(*services.Backend);
	if (Valid && Log)
		Log->Info("ImGui debug overlay ready - press ` to toggle");
	// Nothing this feature does works without an ImGui context, so a failed
	// init leaves nothing worth registering.
	return Valid;
}

void ImGuiDebugOverlay::OnDraw(const RenderFrame& frame)
{
	if (!Valid)
		return;
	const DebugOverlayMode mode = OverlayInput->Mode();
	if (mode == DebugOverlayMode::Hidden)
		return;

	ImGui_ImplVulkan_NewFrame();
	PlatformInput->BeginFrame({
		.Window = Window.GetExtent(),
		.Target = frame.TargetExtent,
		.DeltaSeconds = FrameLoop.GetCurrentFrame().WallTime.UnscaledDt,
	});

	View.Draw({ .Mode = mode, .GamePaused = FrameLoop.IsSimulationSuspended() });
	ImGui::Render();
	OverlayInput->ApplyPointerShapeAndTextInput();
	ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), frame.Backend->Cmd);
}

void ImGuiDebugOverlay::Teardown()
{
	if (!Valid && DescriptorPool == VK_NULL_HANDLE)
		return;

	ShutdownImGui();
	Valid = false;
}

bool ImGuiDebugOverlay::InitImGui(const RendererServices& services)
{
	if (!services.Device || !services.PhysicalDevice || !services.Queues || !services.Swapchain)
	{
		if (Log) Log->Error("missing renderer services");
		return false;
	}

	const auto& queueFamilies = services.Queues->GetQueueFamilies();
	if (!queueFamilies.Graphics)
	{
		if (Log) Log->Error("graphics queue family unavailable");
		return false;
	}

	DeviceHandle = services.Device->GetDevice();

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiContextReady = true;

	ImGuiIO& io = ImGui::GetIO();
	// No layout persistence: the overlay ships in every game build and must
	// not shed an imgui.ini into the game's working directory.
	io.IniFilename = nullptr;
	ImGui::StyleColorsDark();

	const std::array<VkDescriptorPoolSize, 11> poolSizes{{
		{ VK_DESCRIPTOR_TYPE_SAMPLER, 32 },
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32 },
		{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 32 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 32 },
		{ VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 32 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 32 },
		{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 32 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32 },
		{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 32 },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 32 },
		{ VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 32 },
	}};

	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
	poolInfo.maxSets = 32 * static_cast<uint32_t>(poolSizes.size());
	poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
	poolInfo.pPoolSizes = poolSizes.data();

	if (vkCreateDescriptorPool(DeviceHandle, &poolInfo, nullptr, &DescriptorPool) != VK_SUCCESS)
	{
		if (Log) Log->Error("failed to create descriptor pool");
		ShutdownImGui();
		return false;
	}

	PlatformInput = std::make_unique<ImGuiSdlInput>(Window.GetHandle(), TextInput);
	OverlayInput = std::make_unique<DebugOverlayInput>(Debug, View.Windows(), *PlatformInput);

	ImGui_ImplVulkan_InitInfo vulkanInfo{};
	vulkanInfo.Instance = Instance.GetInstance();
	vulkanInfo.PhysicalDevice = services.PhysicalDevice->GetPhysicalDevice();
	vulkanInfo.Device = DeviceHandle;
	vulkanInfo.QueueFamily = *queueFamilies.Graphics;
	vulkanInfo.Queue = services.Queues->GetGraphicsQueue();
	vulkanInfo.DescriptorPool = DescriptorPool;
	vulkanInfo.MinImageCount = Frames.GetFramesInFlight();
	vulkanInfo.ImageCount = Frames.GetFramesInFlight();
	vulkanInfo.UseDynamicRendering = true;
	vulkanInfo.PipelineRenderingCreateInfo.sType =
		VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
	vulkanInfo.PipelineRenderingCreateInfo.colorAttachmentCount = 1;

	ColorFormat = services.Swapchain->GetFormat();
	vulkanInfo.PipelineRenderingCreateInfo.pColorAttachmentFormats = &ColorFormat;
	// The swapchain scope binds the stencil aspect for authored UI's clip
	// mask. A pipeline recording there has to declare it even when it never
	// tests against it -- dynamic rendering matches formats, not intentions.
	vulkanInfo.PipelineRenderingCreateInfo.depthAttachmentFormat = services.DepthFormat;
	vulkanInfo.PipelineRenderingCreateInfo.stencilAttachmentFormat = services.StencilFormat;

	if (!ImGui_ImplVulkan_Init(&vulkanInfo))
	{
		if (Log) Log->Error("Vulkan backend init failed");
		ShutdownImGui();
		return false;
	}
	VulkanBackendReady = true;

	// The upload waits for the queue to drain, which would be a hitch on the
	// frame the overlay first opens.
	if (!ImGui_ImplVulkan_CreateFontsTexture())
	{
		if (Log) Log->Error("font atlas upload failed");
		ShutdownImGui();
		return false;
	}

	return true;
}

void ImGuiDebugOverlay::ShutdownImGui()
{
	if (DeviceHandle != VK_NULL_HANDLE)
		vkDeviceWaitIdle(DeviceHandle);

	if (VulkanBackendReady)
		ImGui_ImplVulkan_Shutdown();
	OverlayInput.reset();
	PlatformInput.reset();

	if (ImGuiContextReady && ImGui::GetCurrentContext())
		ImGui::DestroyContext();

	if (DescriptorPool != VK_NULL_HANDLE && DeviceHandle != VK_NULL_HANDLE)
	{
		vkDestroyDescriptorPool(DeviceHandle, DescriptorPool, nullptr);
		DescriptorPool = VK_NULL_HANDLE;
	}

	DeviceHandle = VK_NULL_HANDLE;
	ColorFormat = VK_FORMAT_UNDEFINED;
	ImGuiContextReady = false;
	VulkanBackendReady = false;
}
