#include "LevelHearing.h"

#include "EditorTheme.h"
#include "document/EditorDocument.h"
#include "document/PlacedAcousticLinks.h"
#include "overlay/HearingMarks.h"
#include "workspace/EditorWorkspace.h"

#include <gameplay_tags/GameplayTagRegistry.h>
#include <spatial/acoustic/AcousticMaterials.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <algorithm>
#include <format>
#include <utility>
#include <vector>

LevelHearing::LevelHearing(const Services& services, EditorWorkspace& workspace, EngineAudioConfig gameAudio)
    : Shared(services)
    , Workspace(workspace)
    , GameAudio(std::move(gameAudio))
    , Acoustics(services.Tasks)
{
}

bool LevelHearing::IsPlaying() const
{
    return !Waiting.empty() || (Player != nullptr && Player->IsPlaying());
}

void LevelHearing::TogglePlaying()
{
    if (IsPlaying())
    {
        StopPlaying();
        return;
    }
    Waiting = SoundsOf(Workspace.World.FocusDocument(), Workspace.Selection.GetSelection());
    if (Waiting.empty())
        Shared.Notices.Post("Nothing to hear: select an object with an AudioSource. If it has one, its sound did not load",
                           NoticeTone::Warning, NoticeClockNow());
    else
        LastPlayedLevel = Workspace.World.FocusDocument().Instance();
}

void LevelHearing::StopPlaying()
{
    Waiting.clear();
    if (Player != nullptr)
        Player->Stop();
}

void LevelHearing::StartWaiting()
{
    const std::vector<AuditionedSound> sounds = std::exchange(Waiting, {});
    if (Player == nullptr)
        Player = std::make_unique<SoundAudition>(Shared.Logging, GameAudio, Shared.Clips, Shared.Definitions);
    const auto warn = [this](std::string why) { Shared.Notices.Post(std::move(why), NoticeTone::Warning, NoticeClockNow()); };
    if (!Player->CanPlay())
        warn("Nothing can be heard: no sound device opened");
    else if (const std::size_t started = Player->Play(sounds, Acoustics.WorldToAsk(), ListenerPose()); started < sounds.size())
        warn(std::format("{} of {} sounds did not start. Each sound limits how many play at once and how soon again; the log names any other reason",
                         sounds.size() - started, sounds.size()));
}

Transform3f LevelHearing::ListenerPose() const
{
    Transform3f pose = Transform3f::Identity();
    if (const EditorViewport* view = Workspace.Layout.FindFacing(ViewportOrientation::Perspective))
    {
        pose.Position = view->Camera.Position;
        pose.Rotation = view->Camera.GetRotation();
    }
    pose.Position = Workspace.WorldView.ListenFrom.value_or(pose.Position);
    return pose;
}

bool LevelHearing::NeedsAcoustics() const
{
    const WorldViewSettings& view = Workspace.WorldView;
    return view.ShowAcoustics || view.ListenFrom || LastPlayedLevel == Workspace.World.FocusDocument().Instance();
}

void LevelHearing::Update(const std::optional<CookSession::Publication>& published, std::uint64_t serial, double seconds)
{
    if (LastPlayedLevel && *LastPlayedLevel != Workspace.World.FocusDocument().Instance())
    {
        StopPlaying();
        LastPlayedLevel.reset();
    }
    FollowAcoustics(published, serial);
    MarkSelected();
    // After a new cook too: what plays stays as muffled as it was until the new walls are read.
    if (Acoustics.State() == PublishedAcousticsState::Loading)
        return;
    if (!Waiting.empty())
        StartWaiting();
    if (Player != nullptr)
        Player->Update(Acoustics.WorldToAsk(), ListenerPose(), seconds);
}

PublishedAcoustics::Lines LevelHearing::DrawnAcoustics() const
{
    return Workspace.WorldView.ShowAcoustics ? Acoustics.Shown() : nullptr;
}

void LevelHearing::FollowAcoustics(const std::optional<CookSession::Publication>& published, std::uint64_t serial)
{
    if (NeedsAcoustics())
        Acoustics.Show(published, serial, Workspace.World.FocusDocument(),
                       LinksWithinFocus(Workspace.World, PublishedAcoustics::kOpenLevel));
    else
        Acoustics.Hide();

    const WorldViewSettings& view = Workspace.WorldView;
    const bool areInUse = view.ShowAcoustics || view.ListenFrom || IsPlaying();
    std::string note = areInUse ? PublishedAcousticsNote(Acoustics.State()) : std::string{};
    if (!note.empty() && Acoustics.Shown() != nullptr)
        Workspace.Interaction.Overlay.Labels.push_back(
            { .World = Acoustics.Top(), .Color = EditorTheme::ProblemWarning, .Text = note });
    SayWhenNew(std::move(note), NoticeTone::Warning, AcousticsNote);
}

void LevelHearing::SayWhenNew(std::string note, NoticeTone tone, std::string& last)
{
    if (note != last && !note.empty())
        Shared.Notices.Post(note, tone, NoticeClockNow());
    last = std::move(note);
}

void LevelHearing::MarkSelected()
{
    // More than this at once cannot be read.
    constexpr std::size_t kMostMarked = 8;
    const std::optional<Vec3d>& ear = Workspace.WorldView.ListenFrom;
    if (!ear)
    {
        HearingNote.clear();
        return;
    }
    const EditorScene& scene = Workspace.World.FocusDocument().GetScene();
    std::vector<Vec3d> sounds;
    for (const SelectableRef& ref : Workspace.Selection.GetSelection())
        if (const Transform3f* sound = ref.IsEntity() ? scene.TryGetWorldTransform(ref.Entity) : nullptr)
            sounds.push_back(sound->Position);

    if (sounds.empty())
        SayWhenNew("Listening from here: select an object to see how it is heard", NoticeTone::Info, HearingNote);
    else if (sounds.size() > kMostMarked)
        SayWhenNew(std::format("Showing how the first {} of the selected objects are heard", kMostMarked),
                   NoticeTone::Info, HearingNote);
    const World* acoustics = Acoustics.WorldToAsk();
    if (acoustics == nullptr)
        return;

    EditorOverlayState& overlay = Workspace.Interaction.Overlay;
    overlay.Labels.push_back({ .World = *ear, .Color = EditorTheme::DimensionLabel, .Text = "Listening from here" });
    MarkQuery.StandAt(acoustics->GetResource<AcousticZones>(), *ear);
    sounds.resize(std::min(sounds.size(), kMostMarked));
    for (const Vec3d& sound : sounds)
    {
        const HearingMarks marks = MarkHearing(MarkQuery, sound, acoustics->GetResource<GameplayTagRegistry>(), AcousticMaterialsOf(*acoustics));
        overlay.HearingLines.insert(overlay.HearingLines.end(), marks.Lines.begin(), marks.Lines.end());
        overlay.Labels.insert(overlay.Labels.end(), marks.Labels.begin(), marks.Labels.end());
    }
}
