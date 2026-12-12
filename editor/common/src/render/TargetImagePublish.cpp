#include "render/TargetImagePublish.h"

void PublishTargetImage(UiTextureResidency& textures, UiHostImageId image, const RenderTargetView& target)
{
    const bool readable = target.Store != nullptr && target.Store->HoldsReadableColor(target.Id)
                       && target.BindlessIndex != UINT32_MAX;
    if (readable)
        textures.PublishHostImage(image, BindlessImageIndex{ target.BindlessIndex });
    else
        textures.WithdrawHostImage(image);
}
