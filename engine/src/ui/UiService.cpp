#include <ui/UiService.h>

#include <chrono>

#include "UiRuntime.h"

UiService::UiService(LoggingProvider& logging,
                     AssetSystem& assets,
                     UiPackageCache& packages,
                     FontFaceCache& fonts,
                     TextureCache* textures,
                     SDL_Window* window,
                     WindowTextInput* textInput)
    : Runtime(std::make_unique<UiRuntime>(logging, assets, packages, fonts, textures, window, textInput))
{
}

UiService::~UiService() = default;

void UiService::Shutdown()
{
    Runtime->Shutdown();
}

bool UiService::IsReady() const
{
    return Runtime->IsReady();
}

UiSurfaceId UiService::CreateSurface(std::string_view name, RenderExtent size, UiStackOrder order)
{
    return Runtime->CreateSurface(name, size, order);
}

UiSurfaceId UiService::CreateWindowSurface(std::string_view name, UiStackOrder order,
                                           std::uint32_t platformWindowId)
{
    return Runtime->CreateWindowSurface(name, order, platformWindowId);
}

void UiService::DestroySurface(UiSurfaceId surface)
{
    Runtime->DestroySurface(surface);
}

void UiService::SetWindowView(std::uint32_t platformWindowId, UiWindowView view)
{
    Runtime->SetWindowView(platformWindowId, view);
}

std::optional<UiWindowView> UiService::GetWindowView(std::uint32_t platformWindowId) const
{
    return Runtime->GetWindowView(platformWindowId);
}

bool UiService::FollowsWindow(UiSurfaceId surface) const
{
    return Runtime->FollowsWindow(surface);
}

void UiService::SetSurfaceSize(UiSurfaceId surface, RenderExtent size)
{
    Runtime->SetSurfaceSize(surface, size);
}

RenderExtent UiService::GetSurfaceSize(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceSize(surface);
}

void UiService::SetSurfaceScale(UiSurfaceId surface, float scale)
{
    Runtime->SetSurfaceScale(surface, scale);
}

float UiService::GetSurfaceScale(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceScale(surface);
}

UiScreenHandle UiService::OpenScreen(UiSurfaceId surface, const UiScreenDesc& desc)
{
    return Runtime->OpenScreen(surface, desc);
}

UiScreenHandle UiService::OpenScreen(UiSurfaceId surface, std::string_view packagePath)
{
    UiScreenDesc desc;
    desc.PackagePath = std::string(packagePath);
    return Runtime->OpenScreen(surface, desc);
}

bool UiService::SetValue(UiScreenHandle screen, UiModelPropertyId property, UiValue value)
{
    return Runtime->SetValue(screen, property, std::move(value));
}

bool UiService::SetArray(UiScreenHandle screen, UiModelArrayId array,
                         std::span<const std::string> items)
{
    return Runtime->SetArray(screen, array, items);
}

bool UiService::SetRows(UiScreenHandle screen, UiModelRowsId rows,
                        std::span<const UiRow> items)
{
    return Runtime->SetRows(screen, rows, items);
}

std::vector<UiRow> UiService::GetRows(UiScreenHandle screen, UiModelRowsId rows) const
{
    return Runtime->GetRows(screen, rows);
}

UiModelRowsId UiService::FindRows(UiScreenHandle screen, std::string_view path) const
{
    return Runtime->FindRows(screen, path);
}

std::size_t UiService::ArraySize(UiScreenHandle screen, UiModelArrayId array) const
{
    return Runtime->ArraySize(screen, array);
}

UiModelArrayId UiService::FindArray(UiScreenHandle screen, std::string_view path) const
{
    return Runtime->FindArray(screen, path);
}

UiValue UiService::GetValue(UiScreenHandle screen, UiModelPropertyId property) const
{
    return Runtime->GetValue(screen, property);
}

UiModelPropertyId UiService::FindProperty(UiScreenHandle screen, std::string_view path) const
{
    return Runtime->FindProperty(screen, path);
}

UiActionId UiService::FindAction(UiScreenHandle screen, std::string_view name) const
{
    return Runtime->FindAction(screen, name);
}

std::vector<UiAction> UiService::DrainActions()
{
    return Runtime->DrainActions();
}

std::vector<UiAction> UiService::DrainActions(UiScreenHandle screen)
{
    return Runtime->DrainActions(screen);
}

bool UiService::SetHostStyleSheet(std::string_view name, std::string_view text)
{
    return Runtime->SetHostStyleSheet(name, text);
}

void UiService::CloseScreen(UiScreenHandle screen)
{
    Runtime->CloseScreen(screen);
}

bool UiService::IsScreenOpen(UiScreenHandle screen) const
{
    return Runtime->IsScreenOpen(screen);
}

void UiService::Update()
{
    const auto started = std::chrono::steady_clock::now();
    Runtime->Update();
    const std::chrono::duration<double, std::milli> elapsed =
        std::chrono::steady_clock::now() - started;
    LastUpdateMs = elapsed.count();
}

double UiService::LastUpdateMilliseconds() const
{
    return LastUpdateMs;
}

bool UiService::ProcessPlatformEvent(const SDL_Event& event)
{
    return Runtime->ProcessPlatformEvent(event);
}

void UiService::EndPointerGesture(std::uint32_t platformWindowId)
{
    Runtime->EndPointerGesture(platformWindowId);
}

UiInputCapture UiService::Capture() const
{
    return Runtime->Capture();
}

void UiService::Navigate(UiSurfaceId surface, UiNavigation direction)
{
    Runtime->Navigate(surface, direction);
}

void UiService::ExtractRender()
{
    Runtime->ExtractRender();
}

const std::vector<UiDrawFrame>& UiService::Frames() const
{
    return Runtime->Frames();
}

std::optional<UiElementBox> UiService::MeasureElement(UiScreenHandle screen, std::string_view elementId,
                                                      UiBoxArea area) const
{
    return Runtime->MeasureElement(screen, elementId, area);
}

std::optional<UiScrollBox> UiService::MeasureScroll(UiScreenHandle screen, std::string_view elementId) const
{
    return Runtime->MeasureScroll(screen, elementId);
}

bool UiService::ScrollIntoView(UiScreenHandle screen, std::string_view elementId)
{
    return Runtime->ScrollIntoView(screen, elementId);
}

std::vector<UiDiagnostic> UiService::DrainDiagnostics()
{
    return Runtime->DrainDiagnostics();
}

UiElementRef UiService::ElementAt(UiSurfaceId surface, Vec2d surfacePoint)
{
    return Runtime->ElementAt(surface, surfacePoint);
}

std::optional<UiElementInfo> UiService::DescribeElement(UiElementRef ref)
{
    return Runtime->DescribeElement(ref);
}

std::vector<UiElementRef> UiService::ElementChildren(UiElementRef ref)
{
    return Runtime->ElementChildren(ref);
}

std::vector<UiElementInfo> UiService::ElementTree(UiScreenHandle screen)
{
    return Runtime->ElementTree(screen);
}

std::optional<std::string> UiService::ComputedProperty(UiElementRef ref,
                                                       std::string_view property) const
{
    return Runtime->ComputedProperty(ref, property);
}

void UiService::SetSurfacePlacement(UiSurfaceId surface, std::optional<Rect2d> windowRect)
{
    Runtime->SetSurfacePlacement(surface, windowRect);
}

std::optional<Rect2d> UiService::GetSurfacePlacement(UiSurfaceId surface) const
{
    return Runtime->GetSurfacePlacement(surface);
}

void UiService::SetSurfaceInputPolicy(UiSurfaceId surface, UiSurfaceInputPolicy policy)
{
    Runtime->SetSurfaceInputPolicy(surface, policy);
}

UiSurfaceInputPolicy UiService::GetSurfaceInputPolicy(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceInputPolicy(surface);
}

void UiService::SetSurfaceDestination(UiSurfaceId surface, UiSurfaceDestination destination)
{
    Runtime->SetSurfaceDestination(surface, destination);
}

UiSurfaceDestination UiService::GetSurfaceDestination(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceDestination(surface);
}

void UiService::SetSurfaceTexture(UiSurfaceId surface, std::string_view name)
{
    Runtime->SetSurfaceTexture(surface, name);
}

std::string_view UiService::GetSurfaceTexture(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceTexture(surface);
}

void UiService::SetSurfaceWindow(UiSurfaceId surface, std::uint32_t platformWindowId)
{
    Runtime->SetSurfaceWindow(surface, platformWindowId);
}

std::uint32_t UiService::GetSurfaceWindow(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceWindow(surface);
}

void UiService::SetSurfaceLayer(UiSurfaceId surface, std::uint8_t layer)
{
    Runtime->SetSurfaceLayer(surface, layer);
}

std::uint8_t UiService::GetSurfaceLayer(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceLayer(surface);
}

void UiService::SetSurfaceStackOrder(UiSurfaceId surface, UiStackOrder order)
{
    Runtime->SetSurfaceStackOrder(surface, order);
}

UiStackOrder UiService::GetSurfaceStackOrder(UiSurfaceId surface) const
{
    return Runtime->GetSurfaceStackOrder(surface);
}

UiHostImageId UiService::SetHostImage(std::string_view name, RenderExtent size)
{
    return Runtime->SetHostImage(name, size);
}

void UiService::RemoveHostImage(std::string_view name)
{
    Runtime->RemoveHostImage(name);
}

UiInputCapture UiService::Capture(std::uint32_t platformWindowId) const
{
    return Runtime->Capture(platformWindowId);
}

const UiDrawFrame* UiService::OffscreenFrame(UiSurfaceId surface) const
{
    return Runtime->OffscreenFrame(surface);
}

const std::vector<UiTextureFrame>& UiService::TextureFrames() const
{
    return Runtime->TextureFrames();
}

UiTextureChanges UiService::TakeTextureChanges()
{
    return Runtime->TakeTextureChanges();
}

bool UiService::IsPointerOver(UiSurfaceId surface) const
{
    return Runtime->IsPointerOver(surface);
}
