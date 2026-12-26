#pragma once

#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyReading.h"
#include "authoring/SkeletonMeshes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class AnimationPreviewWorkspace;
class DataDocument;

// The character of the open rig and its body as the anatomy its rig names stands in the editor, each worked out again
// when what it comes from changes.
class AnatomySubject
{
public:
    AnatomySubject(AnimationPreviewWorkspace& workspace, SkeletonMeshReader meshes);
    ~AnatomySubject();
    AnatomySubject(const AnatomySubject&) = delete;
    AnatomySubject& operator=(const AnatomySubject&) = delete;

    // Brings both up to date. Asked by whatever reads them, and cheap while nothing has changed.
    void Refresh();

    // Why there is no body to look at, as somebody is told; empty when there is one, or one can be begun.
    [[nodiscard]] const std::string& Missing() const { return Missing_; }
    [[nodiscard]] const AnatomyCharacter& Character() const { return Character_; }
    [[nodiscard]] const AnatomyReading& Reading() const { return Reading_; }
    // Moves on whenever the reading does.
    [[nodiscard]] std::uint64_t ReadingCount() const { return Readings; }
    // The rig's anatomy, open in the editor; null where the rig names none.
    [[nodiscard]] DataDocument* Document() const;
    // The rig's own document, while it has something to save: naming the anatomy there is part of it.
    [[nodiscard]] const DataDocument* UnsavedRig() const;
    // Whether the pose on the stage is this character's.
    [[nodiscard]] bool IsOnStage() const;
    // What a hit can count as somewhere in the project's anatomies.
    [[nodiscard]] const std::vector<std::string>& KnownRegions() const { return Regions; }

    [[nodiscard]] std::size_t Fineness() const { return Fineness_; }
    void SetFineness(std::size_t fineness) { Fineness_ = fineness; }

private:
    // What the character was made from; another when any of it differs.
    struct Source
    {
        std::string Rig;
        std::string Skeleton;
        std::string Mesh;
        std::vector<std::string> Clips;

        bool operator==(const Source&) const = default;
    };
    struct Seen
    {
        std::string Path;
        std::uint64_t Revision = 0;
        std::uint64_t Changes = 0;
        std::size_t Fineness = 0;

        bool operator==(const Seen&) const = default;
    };

    [[nodiscard]] Source SourceNow() const;
    void ReadCharacter(const Source& before);
    void OpenAnatomy(const std::string& path);
    [[nodiscard]] std::vector<NamedClip> RigClips() const;
    // The anatomy the open rig names as it stands, which its last valid version may not.
    [[nodiscard]] std::string NamedInRig() const;

    AnimationPreviewWorkspace& Workspace;
    SkeletonMeshReader Meshes;
    Source From;
    // As it was last read; none while there is nothing to read it against.
    std::optional<Seen> Read;
    // Counts what changed outside the document's own steps too: what it extends, a file read again.
    std::uint64_t Changes = 0;
    std::size_t Observing = 0;
    std::string AnatomyPath;
    std::string Missing_;
    std::vector<std::string> Regions;
    AnatomyCharacter Character_;
    AnatomyReading Reading_;
    std::uint64_t Readings = 0;
    std::size_t Fineness_ = kUsualFineness;
};
