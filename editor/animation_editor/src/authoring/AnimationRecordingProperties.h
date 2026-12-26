#pragma once

#include "properties/PropertySource.h"
#include "recording/PlayRecordingFile.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// What the traced rigs of a recording of play decided: one rig's decisions, filtered by what they say, and the rig
// itself opened through `openRig`.
class AnimationRecordingProperties final : public CommitOnlyPropertySource
{
public:
    explicit AnimationRecordingProperties(std::function<void(const std::string& rig)> openRig)
        : OpenRig(std::move(openRig))
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    [[nodiscard]] bool Read();
    void FindMatching();
    [[nodiscard]] PropertyNode DecisionsNode() const;

    std::function<void(const std::string& rig)> OpenRig;
    std::string File;
    std::string Filter;
    std::string Error;
    PlayRecordingFile Recording;
    // The lane shown; none while the recording holds no rig.
    std::optional<std::uint32_t> Shown;
    // Places in the recording's records of what that one decided and the filter lets through.
    std::vector<std::size_t> Matching;
};
