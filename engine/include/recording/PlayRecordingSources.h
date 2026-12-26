#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

class PlayRecordingWriter;
class World;

// Something that keeps a history of what it did.
struct PlayRecordingSource
{
    // The kind of lane it opens.
    std::string Kind;
    // Writes what its history holds and this recording has not got yet.
    std::function<void(World& world, PlayRecordingWriter& out)> Write;
};

// Everything in a World that can be recorded. Whoever keeps a history adds it, and a recorder knows none by name.
class PlayRecordingSources
{
public:
    // In the place of the one of its kind, when there is one.
    void Set(PlayRecordingSource source);
    void Remove(const std::string& kind);
    [[nodiscard]] std::span<const PlayRecordingSource> All() const { return Sources; }

private:
    std::vector<PlayRecordingSource> Sources;
};

[[nodiscard]] PlayRecordingSources& PlayRecordingSourcesOf(World& world);
