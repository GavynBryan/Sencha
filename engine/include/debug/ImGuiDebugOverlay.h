#pragma once

#include <debug/DebugOverlayInput.h>
#include <debug/IDebugPanel.h>
#include <debug/ImGuiSdlInput.h>
#include <graphics/vulkan/Renderer.h>
#include <memory>
#include <utility>
#include <vector>

class DebugService;
class RuntimeFrameLoop;
class SdlWindow;
class VulkanFrameService;
class VulkanInstanceService;
class WindowTextInput;

//=============================================================================
// ImGuiDebugOverlay
//
// Optional debug frontend. Owns Dear ImGui and plugs into the renderer as a
// normal render feature. The backend DebugService remains renderer-agnostic.
//=============================================================================
class ImGuiDebugOverlay : public IRenderFeature
{
public:
	ImGuiDebugOverlay(DebugService& debug,
	                  const RuntimeFrameLoop& frameLoop,
	                  SdlWindow& window,
	                  WindowTextInput& textInput,
	                  VulkanInstanceService& instance,
	                  VulkanFrameService& frames);
	~ImGuiDebugOverlay() override;

	ImGuiDebugOverlay(const ImGuiDebugOverlay&) = delete;
	ImGuiDebugOverlay& operator=(const ImGuiDebugOverlay&) = delete;
	ImGuiDebugOverlay(ImGuiDebugOverlay&&) = delete;
	ImGuiDebugOverlay& operator=(ImGuiDebugOverlay&&) = delete;

	// DevelopmentOverlay, not ApplicationUi: this is the console and the timing
	// panels, and it has to stay readable on top of whatever authored UI a game
	// draws underneath it.
	[[nodiscard]] RenderPhase GetPhase() const override { return RenderPhase::DevelopmentOverlay; }
	[[nodiscard]] bool Setup(const RenderFeatureServices& services) override;
	void OnDraw(const RenderFrame& frame) override;
	void Teardown() override;

	// Only after a successful Setup. The renderer drops a feature whose Setup
	// failed, so an overlay the engine can reach always has this.
	[[nodiscard]] DebugOverlayInput& Input() { return *OverlayInput; }
	[[nodiscard]] const DebugOverlayInput& Input() const { return *OverlayInput; }

	template <typename T, typename... Args>
	T& AddPanel(Args&&... args)
	{
		auto panel = std::make_unique<T>(std::forward<Args>(args)...);
		auto* raw = panel.get();
		Panels.push_back(std::move(panel));
		return *raw;
	}

	IDebugPanel& AddPanel(std::unique_ptr<IDebugPanel> panel)
	{
		auto* raw = panel.get();
		Panels.push_back(std::move(panel));
		return *raw;
	}

	[[nodiscard]] bool IsValid() const { return Valid; }

private:
	bool InitImGui(const RendererServices& services);
	void ShutdownImGui();

	DebugService& Debug;
	const RuntimeFrameLoop& FrameLoop;
	SdlWindow& Window;
	WindowTextInput& TextInput;
	VulkanInstanceService& Instance;
	VulkanFrameService& Frames;

	Logger* Log = nullptr;
	VkDescriptorPool DescriptorPool = VK_NULL_HANDLE;
	VkDevice DeviceHandle = VK_NULL_HANDLE;
	VkFormat ColorFormat = VK_FORMAT_UNDEFINED;
	bool ImGuiContextReady = false;
	bool VulkanBackendReady = false;
	bool Valid = false;

	// Alive exactly while the ImGui context is.
	std::unique_ptr<ImGuiSdlInput> PlatformInput;
	std::unique_ptr<DebugOverlayInput> OverlayInput;

	std::vector<std::unique_ptr<IDebugPanel>> Panels;
};
