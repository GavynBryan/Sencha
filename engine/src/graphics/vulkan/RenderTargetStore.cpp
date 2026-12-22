#include <string>

#include <volk.h>

#include <graphics/vulkan/RenderTargetStore.h>

#include <graphics/vulkan/VulkanFormat.h>

#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanQueueService.h>

#include <cassert>
#include <utility>

void RenderTargetStore::Setup(const RendererServices& services)
{
    Services = services;
}

void RenderTargetStore::Teardown()
{
    // The image service defers destruction behind the retirement clock, which
    // no longer advances once features are tearing down; wait the device out so
    // the release below is immediate and complete.
    if (Services.Device != nullptr)
        vkDeviceWaitIdle(Services.Device->GetDevice());
    Release();
}

void RenderTargetStore::Release()
{
    for (std::uint32_t index = 1; index < Targets.size(); ++index)
    {
        Target& target = Targets[index];
        for (Slot& slot : target.Slots)
            ReleaseSlot(slot);
        if (!target.Alive)
            continue;
        // Generations are kept, so an id from before the release addresses nothing after it.
        target.Alive = false;
        target.Desc = RenderTargetDesc{};
        FreeList.push_back(index);
    }
}

void RenderTargetStore::BeginFrame(std::uint32_t frameInFlightIndex)
{
    // GraphicsServices clamps the configured count, so the index is in range by
    // construction; the assert catches a broken contract in development and the
    // resolve keeps a release build from indexing past the array.
    assert(frameInFlightIndex < kMaxFramesInFlight);
    CurrentSlot = ResolveTargetSlot(frameInFlightIndex, kMaxFramesInFlight);
}

const RenderTargetStore::Target* RenderTargetStore::Resolve(RenderTargetId id) const
{
    if (!id.IsValid() || id.Index >= Targets.size())
        return nullptr;
    const Target& target = Targets[id.Index];
    if (!target.Alive || target.Generation != id.Generation)
        return nullptr;
    return &target;
}

RenderTargetStore::Target* RenderTargetStore::Resolve(RenderTargetId id)
{
    return const_cast<Target*>(std::as_const(*this).Resolve(id));
}

std::uint32_t RenderTargetStore::CurrentSlotIndexOf(const Target& target) const
{
    return ResolveTargetSlot(CurrentSlot, kMaxFramesInFlight, target.Desc.Lifetime);
}

RenderTargetId RenderTargetStore::Create(const RenderTargetDesc& desc)
{
    // One image is safe across frames only because one queue orders them all.
    assert(desc.Lifetime != RenderTargetLifetime::WithinFrame || Services.Queues == nullptr
           || !Services.Queues->RequiresSecondQueue());

    std::uint32_t index;
    if (!FreeList.empty())
    {
        index = FreeList.back();
        FreeList.pop_back();
    }
    else
    {
        index = static_cast<std::uint32_t>(Targets.size());
        Targets.emplace_back();
    }

    Target& target = Targets[index];
    // Generation advances on reuse, so a handle held across a destroy cannot
    // address the slot's next occupant.
    ++target.Generation;
    target.Desc = desc;
    target.Alive = true;
    return RenderTargetId{ index, target.Generation };
}

void RenderTargetStore::Destroy(RenderTargetId id)
{
    Target* target = Resolve(id);
    if (target == nullptr)
        return;
    for (Slot& slot : target->Slots)
        ReleaseSlot(slot);
    target->Alive = false;
    target->Desc = RenderTargetDesc{};
    FreeList.push_back(id.Index);
}

void RenderTargetStore::Evict(RenderTargetId id)
{
    if (Target* target = Resolve(id))
    {
        for (Slot& slot : target->Slots)
            ReleaseSlot(slot);
    }
}

void RenderTargetStore::SetExtent(RenderTargetId id, VkExtent2D extent)
{
    if (Target* target = Resolve(id))
        target->Desc.Extent = extent;
}

void RenderTargetStore::Unregister(BindlessImageIndex& index)
{
    if (index.IsValid())
        Services.Descriptors->UnregisterSampledImage(index);
    index = {};
}

void RenderTargetStore::ReleaseSlot(Slot& slot)
{
    Unregister(slot.Bindless);
    Unregister(slot.DepthBindless);
    if (!slot.Color.IsNull())
    {
        Services.Images->Destroy(slot.Color);
        slot.Color = {};
    }
    if (!slot.Depth.IsNull())
    {
        Services.Images->Destroy(slot.Depth);
        slot.Depth = {};
    }
    slot.ColorAccess = {};
    slot.Built = RenderTargetDesc{};
}

void RenderTargetStore::BuildSlot(Slot& slot, const RenderTargetDesc& desc)
{
    // Destroy routes through the image service's deletion queue, so retiring
    // the previous images here is safe while an earlier frame still reads them.
    ReleaseSlot(slot);

    VkImageUsageFlags colorUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | desc.Transfers;
    if (desc.Read != RenderTargetRead::None)
        colorUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;

    ImageCreateInfo color;
    color.Format = desc.ColorFormat;
    color.Extent = desc.Extent;
    color.Usage = colorUsage;
    color.AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    color.DebugName = desc.DebugName != nullptr ? desc.DebugName : "render_target_color";
    slot.Color = Services.Images->Create(color);
    if (desc.DepthFormat != VK_FORMAT_UNDEFINED && !slot.Color.IsNull())
        slot.Depth = BuildDepth(desc);

    const bool depthMissing = desc.DepthFormat != VK_FORMAT_UNDEFINED && slot.Depth.IsNull();
    if (slot.Color.IsNull() || depthMissing || !RegisterReads(slot, desc))
    {
        ReleaseSlot(slot);
        return;
    }

    slot.ColorAccess = {};
    slot.Built = desc;
}

ImageHandle RenderTargetStore::BuildDepth(const RenderTargetDesc& desc)
{
    ImageCreateInfo depth;
    depth.Format = desc.DepthFormat;
    depth.Extent = desc.Extent;
    depth.Usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (desc.DepthSampler != VK_NULL_HANDLE)
        depth.Usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    // Both aspects for a combined format, or the stencil half is created
    // without a view and a pass that clips through it falls back to a
    // rectangle without saying so.
    depth.AspectMask = FormatHasStencil(desc.DepthFormat)
        ? (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
        : VK_IMAGE_ASPECT_DEPTH_BIT;
    // Named after its target: every depth image sharing one label makes a
    // capture unreadable the moment a second viewport exists.
    const std::string depthName =
        std::string(desc.DebugName != nullptr ? desc.DebugName : "render_target")
        + "_depth";
    depth.DebugName = depthName.c_str();
    return Services.Images->Create(depth);
}

bool RenderTargetStore::RegisterReads(Slot& slot, const RenderTargetDesc& desc)
{
    if (desc.Read == RenderTargetRead::Bindless && desc.Sampler != VK_NULL_HANDLE)
    {
        slot.Bindless = Services.Descriptors->RegisterSampledImage(slot.Color, desc.Sampler);
        if (!slot.Bindless.IsValid())
            return false;
    }
    if (desc.DepthSampler != VK_NULL_HANDLE && !slot.Depth.IsNull())
    {
        slot.DepthBindless = Services.Descriptors->RegisterSampledImage(slot.Depth, desc.DepthSampler);
        if (!slot.DepthBindless.IsValid())
            return false;
    }
    return true;
}

std::optional<RenderTargetView> RenderTargetStore::Acquire(RenderTargetId id)
{
    Target* target = Resolve(id);
    if (target == nullptr)
        return std::nullopt;
    if (target->Desc.Extent.width == 0 || target->Desc.Extent.height == 0)
        return std::nullopt;

    Slot& slot = target->Slots[CurrentSlotIndexOf(*target)];
    if (TargetSlotNeedsRebuild(slot.Built, target->Desc, !slot.Color.IsNull()))
        BuildSlot(slot, target->Desc);
    if (slot.Color.IsNull())
        return std::nullopt;
    return ViewOf(id, slot);
}

RenderTargetView RenderTargetStore::ViewOf(RenderTargetId id, const Slot& slot)
{
    return RenderTargetView{
        .Store = this,
        .Id = id,
        .ColorImage = Services.Images->GetImage(slot.Color),
        .ColorView = Services.Images->GetView(slot.Color),
        .DepthImage = slot.Depth.IsNull() ? VK_NULL_HANDLE
                                          : Services.Images->GetImage(slot.Depth),
        .DepthView = slot.Depth.IsNull() ? VK_NULL_HANDLE
                                         : Services.Images->GetView(slot.Depth),
        .DepthFormat = slot.Built.DepthFormat,
        .Extent = slot.Built.Extent,
        .Lifetime = slot.Built.Lifetime,
        .Readers = slot.Built.Readers,
        .BindlessIndex = slot.Bindless.IsValid() ? slot.Bindless.Value : UINT32_MAX,
        .DepthBindlessIndex = slot.DepthBindless.IsValid() ? slot.DepthBindless.Value : UINT32_MAX,
    };
}

bool RenderTargetStore::HoldsImages(RenderTargetId id) const
{
    const Target* target = Resolve(id);
    return target != nullptr && !target->Slots[CurrentSlotIndexOf(*target)].Color.IsNull();
}

std::optional<RenderTargetAccess> RenderTargetStore::ColorAccessOf(RenderTargetId id) const
{
    const Target* target = Resolve(id);
    if (target == nullptr)
        return std::nullopt;
    return target->Slots[CurrentSlotIndexOf(*target)].ColorAccess;
}

void RenderTargetStore::CommitColorAccess(RenderTargetId id, const RenderTargetAccess& access)
{
    if (Target* target = Resolve(id))
        target->Slots[CurrentSlotIndexOf(*target)].ColorAccess = access;
}

bool RenderTargetStore::HoldsReadableColor(RenderTargetId id) const
{
    const std::optional<RenderTargetAccess> access = ColorAccessOf(id);
    return access.has_value() && access->Layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

std::size_t RenderTargetStore::ResidentCount() const
{
    std::size_t count = 0;
    for (const Target& target : Targets)
        count += target.Alive ? 1u : 0u;
    return count;
}
