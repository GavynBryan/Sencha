#include <recording/PlayRecordingSources.h>

#include <ecs/World.h>

#include <algorithm>
#include <utility>

void PlayRecordingSources::Set(PlayRecordingSource source)
{
    const auto known = std::ranges::find(Sources, source.Kind, &PlayRecordingSource::Kind);
    if (known != Sources.end())
        *known = std::move(source);
    else
        Sources.push_back(std::move(source));
}

void PlayRecordingSources::Remove(const std::string& kind)
{
    std::erase_if(Sources, [&](const PlayRecordingSource& source) { return source.Kind == kind; });
}

PlayRecordingSources& PlayRecordingSourcesOf(World& world)
{
    return world.EnsureResource<PlayRecordingSources>();
}
