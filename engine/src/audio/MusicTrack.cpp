#include <audio/MusicTrack.h>

static_assert(DataTypeDefinition<MusicTrack>::TypeName == kMusicTrackType);

std::string MusicTrack::Finish(MusicTrack& track)
{
    return track.Opening.empty() && track.Loop.empty() ? "a track has an opening, a loop or both" : "";
}
