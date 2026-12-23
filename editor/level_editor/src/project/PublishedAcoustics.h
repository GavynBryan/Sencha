#pragma once

#include "project/CookSession.h"

#include <jobs/AsyncTaskQueue.h>
#include <math/Vec.h>
#include <render/EditorLineSegment.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class EditorDocument;

enum class PublishedAcousticsState : std::uint8_t
{
    Hidden,
    Loading,
    NotCooked,
    Unreadable,
    Unverified, // shown, from a cook this session did not make
    Edited,     // shown, and the level is no longer what was cooked
    Current,
};

// The acoustics the open level's last cook published, as lines to draw. Read on a task thread, and
// read again when the level or its cook changes. Owner thread.
class PublishedAcoustics
{
public:
    explicit PublishedAcoustics(AsyncTaskQueue& tasks);
    ~PublishedAcoustics();
    PublishedAcoustics(const PublishedAcoustics&) = delete;
    PublishedAcoustics& operator=(const PublishedAcoustics&) = delete;

    // Once a frame while they are shown: `published` and `serial` as CookSession gives them for `level`.
    void Show(const std::optional<CookSession::Publication>& published, std::uint64_t serial,
              const EditorDocument& level);
    void Hide();

    [[nodiscard]] PublishedAcousticsState State() const;
    using Lines = std::shared_ptr<const std::vector<EditorLineSegment>>;
    // Null while there is nothing to draw.
    [[nodiscard]] Lines Shown() const { return Loaded->Drawn; }
    // Above the middle of what is drawn: where to say that it is out of date.
    [[nodiscard]] Vec3d Top() const { return Loaded->Top; }

private:
    struct Source
    {
        std::optional<CookSession::Publication> Published;
        std::uint64_t Serial = 0;
        std::uint64_t Document = 0; // EditorDocument::Instance

        friend bool operator==(const Source&, const Source&) = default;
    };
    struct Content
    {
        PublishedAcousticsState State = PublishedAcousticsState::Hidden;
        Lines Drawn;
        Vec3d Top;
    };

    [[nodiscard]] static Content Read(const CookSession::Publication& published);

    AsyncTaskQueue& Tasks;
    AsyncTaskHandle Task;
    std::optional<Source> From;
    std::uint64_t RevisionRead = 0;
    bool UnsavedWhenRead = false;
    bool EditedSince = false;
    // Replaced with each read, so one still running for an older source finds nothing to fill.
    std::shared_ptr<Content> Loaded = std::make_shared<Content>();
};

// What to tell the author about it; empty when there is nothing to say.
[[nodiscard]] std::string PublishedAcousticsNote(PublishedAcousticsState state);
