#include "PublishedAcoustics.h"

#include "document/DocumentCookPaths.h"
#include "document/EditorDocument.h"
#include "document/PlacedAcousticLinks.h"
#include "document/PlacedAcousticVolumes.h"
#include "overlay/AcousticLines.h"

#include <core/io/FileBytes.h>
#include <ecs/World.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/scene/SmapFormat.h>

#include <algorithm>
#include <cstddef>
#include <utility>

PublishedAcoustics::PublishedAcoustics(AsyncTaskQueue& tasks)
    : Tasks(tasks)
{
}

PublishedAcoustics::~PublishedAcoustics()
{
    Hide();
}

void PublishedAcoustics::Hide()
{
    if (!From)
        return;
    if (Task.IsValid())
        Tasks.Cancel(Task);
    Task = {};
    From.reset();
    Loaded = std::make_shared<Content>();
}

namespace
{
// What the open level is called among the zones that are asked.
constexpr ZoneId kOpenLevel{ 1 };

std::shared_ptr<World> ToAsk(ZoneId zone, AcousticZoneFile file, GameplayTagRegistry tags, AcousticMaterials materials)
{
    auto world = std::make_shared<World>();
    for (const std::string& surface : file.SurfaceNames)
        if (!surface.empty())
            (void)tags.RegisterTag(surface);
    world->AddResource<AcousticZones>().Put(zone,
                                            { .Zone = std::move(file.Zone),
                                              .SurfaceTags = FindTags(&tags, file.SurfaceNames),
                                              .Ways = {},
                                              .Joins = {} },
                                            {});
    world->AddResource<GameplayTagRegistry>(std::move(tags));
    world->AddResource<AcousticMaterials>(std::move(materials));
    return world;
}
} // namespace

PublishedAcoustics::Content PublishedAcoustics::Read(const CookSession::Publication& published,
                                                     GameplayTagRegistry tags, AcousticMaterials materials)
{
    std::vector<std::byte> bytes;
    SmapContents scene;
    if (!ReadFileBytes(published.Scene, bytes) || !ReadSmapMetadata(bytes, scene))
        return { .State = PublishedAcousticsState::Unreadable };
    if (!scene.Sidecars.Acoustics)
        return { .State = PublishedAcousticsState::NotCooked };
    AcousticZoneFile file;
    if (!ReadFileBytes(CookAssetFilePath(published.ContentRoot, scene.Sidecars.Acoustics->Path), bytes)
        || !DecodeAcousticZoneFile(bytes, file))
        return { .State = PublishedAcousticsState::Unreadable };

    Aabb3d around = Aabb3d::Empty();
    for (const AcousticNode& node : file.Zone.Nodes)
        around.ExpandToInclude(node.Centre);
    const Vec3d middle = file.Zone.Nodes.empty() ? Vec3d::Zero() : around.Center();
    const Vec3d top(middle.X, file.Zone.Nodes.empty() ? 0.0f : around.Max.Y + 1.0f, middle.Z);
    auto lines = std::make_shared<const std::vector<EditorLineSegment>>(AcousticLines(file.Zone));
    return { .State = published.AcousticsRevision ? PublishedAcousticsState::Current : PublishedAcousticsState::Unverified,
             .Drawn = std::move(lines),
             .Asked = ToAsk(kOpenLevel, std::move(file), std::move(tags), std::move(materials)),
             .Top = top };
}

void PublishedAcoustics::Show(const std::optional<CookSession::Publication>& published, std::uint64_t serial,
                              const EditorDocument& level)
{
    Source source{ .Published = published, .Serial = serial, .Document = level.Instance() };
    if (From != source)
    {
        Hide();
        From = std::move(source);
        Loaded->State = published ? PublishedAcousticsState::Loading : PublishedAcousticsState::NotCooked;
        const World& world = level.GetRegistry().Components;
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        if (published)
            Task = Tasks.Submit<Content>(
                [published = *published, levelTags = tags != nullptr ? *tags : GameplayTagRegistry{},
                 materials = AcousticMaterialsOf(world)] { return Read(published, levelTags, materials); },
                [into = std::weak_ptr(Loaded)](Content content) {
                    if (const std::shared_ptr<Content> loaded = into.lock())
                        *loaded = std::move(content);
                });
    }
    const std::optional<std::uint64_t> madeFrom = published ? published->AcousticsRevision : std::nullopt;
    EditedSince = level.IsDirty() || (madeFrom && *madeFrom != level.Revision());
    if (Loaded->Asked == nullptr)
        return;
    AcousticZones& zones = Loaded->Asked->GetResource<AcousticZones>();
    zones.Volumes.Clear();
    AddPlacedVolumes(level, zones.Volumes);
    zones.JoinLinks(LinksWithin(level, kOpenLevel));
}

PublishedAcousticsState PublishedAcoustics::State() const
{
    return Loaded->Drawn != nullptr && EditedSince ? PublishedAcousticsState::Edited : Loaded->State;
}

std::string PublishedAcousticsNote(PublishedAcousticsState state)
{
    switch (state)
    {
    case PublishedAcousticsState::NotCooked:
        return "This level has no acoustics to show: cook it first";
    case PublishedAcousticsState::Unreadable:
        return "The level's acoustics cannot be read: cook it again";
    case PublishedAcousticsState::Unverified:
        return "Acoustics may be out of date: cook the level to be sure";
    case PublishedAcousticsState::Edited:
        return "Acoustics are out of date: the level was edited since its cook";
    case PublishedAcousticsState::Hidden:
    case PublishedAcousticsState::Loading:
    case PublishedAcousticsState::Current:
        break;
    }
    return {};
}
