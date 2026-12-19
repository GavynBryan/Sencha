#pragma once

#include <debug/DebugOverlayInput.h>
#include <debug/DebugOverlayView.h>
#include <debug/ImGuiSdlInput.h>
#include <graphics/vulkan/Renderer.h>
#include <memory>
#include <utility>

class DebugService;
class Logger;
class RuntimeFrameLoop;
class SdlWindow;
class VulkanFrameService;
class VulkanInstanceService;
class WindowTextInput;

//=============================================================================
// ImGuiDebugOverlay
//
// The render feature that puts the debug overlay on screen. Owns the ImGui
// context and its Vulkan backend; DebugOverlayView draws what is in it.
//=============================================================================
class ImGuiDebugOverlay : public IRenderFeature
{
public:
	// `uiScale` is from ChooseDebugUiScale. It holds for the overlay's whole life: the
	// font is uploaded once, at setup.
	ImGuiDebugOverlay(DebugService& debug,
	                  const RuntimeFrameLoop& frameLoop,
	                  SdlWindow& window,
	                  WindowTextInput& textInput,
	                  VulkanInstanceService& instance,
	                  VulkanFrameService& frames,
	                  int uiScale,
	                  const Logger& log);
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
	[[nodiscard]] DebugWindowSet& Windows() { return View.Windows(); }

	void AddPanel(std::unique_ptr<IDebugPanel> panel) { View.AddPanel(std::move(panel)); }

	template <typename T, typename... Args>
	void AddPanel(Args&&... args)
	{
		AddPanel(std::make_unique<T>(std::forward<Args>(args)...));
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
	int UiScale;
	const Logger& Log;

	VkDescriptorPool DescriptorPool = VK_NULL_HANDLE;
	VkDevice DeviceHandle = VK_NULL_HANDLE;
	VkFormat ColorFormat = VK_FORMAT_UNDEFINED;
	bool ImGuiContextReady = false;
	bool VulkanBackendReady = false;
	bool Valid = false;

	DebugOverlayView View;
	// Alive exactly while the ImGui context is.
	std::unique_ptr<ImGuiSdlInput> PlatformInput;
	std::unique_ptr<DebugOverlayInput> OverlayInput;
};
