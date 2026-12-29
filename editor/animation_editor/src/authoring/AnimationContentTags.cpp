#include "authoring/AnimationContentTags.h"

#include <assets/runtime/ContentVocabulary.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <ecs/World.h>

#include <utility>

bool AnimationContentTags::Refresh(RuntimeAssets& assets)
{
    const std::vector<std::string> before = std::exchange(Declared, {});
    Problems.clear();
    CollectContentTags(assets, Declared, Problems);
    return Declared != before;
}

std::function<void(World&)> AnimationContentTags::Vocabulary(std::function<void(World&)> module) const
{
    return [module = std::move(module), this](World& world) {
        if (module)
            module(world);
        if (GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
            for (const std::string& name : Declared)
                (void)tags->RegisterTag(name);
    };
}
