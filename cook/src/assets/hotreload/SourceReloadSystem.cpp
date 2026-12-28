#include <assets/hotreload/SourceReloadSystem.h>

#include <app/Engine.h>
#include <app/RuntimeContent.h>
#include <assets/hotreload/SourceReloadRoots.h>

#include <chrono>

SourceReloadSystem::SourceReloadSystem(Engine& engine)
    : Host(engine)
{
}

SourceReloadSystem::~SourceReloadSystem() = default;

void SourceReloadSystem::Init()
{
    RuntimeAssets& assets = Host.Content().Assets();
    Sources = std::make_unique<SourceReloadRoots>(Host.Logging(), &Host.Jobs(), Host.Tasks(), assets.Assets,
                                                  assets.Registry);
    for (const std::filesystem::path& root : Host.Content().LooseRoots())
        Sources->AddRoot(root.string(), { ".sdata" });
}

void SourceReloadSystem::FrameUpdate(FrameUpdateContext&)
{
    (void)Sources->Poll(std::chrono::steady_clock::now());
}

void SourceReloadSystem::Close()
{
    Sources.reset();
}
