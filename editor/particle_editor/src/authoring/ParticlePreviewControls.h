#pragma once

#include "authoring/ParticlePreviewMarks.h"
#include "properties/PropertySource.h"

class ParticlePreviewSession;

// How the preview plays and what it draws over the particles, each applied at
// once, and what its last tick did. None of it is the document's.
class ParticlePreviewControls final : public CommitOnlyPropertySource
{
public:
    explicit ParticlePreviewControls(ParticlePreviewSession& preview)
        : Preview(preview)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;

    // Whether only the selected emitter plays.
    [[nodiscard]] bool SoloSelected() const { return Solo; }
    void SetSoloSelected(bool solo) { Solo = solo; }
    [[nodiscard]] const ParticlePreviewMarkSettings& Marks() const { return Shown; }

private:
    ParticlePreviewSession& Preview;
    ParticlePreviewMarkSettings Shown;
    bool Solo = false;
};

// The preview's last tick as rows read and never edited.
class ParticlePreviewReadout final : public ReadOnlyPropertySource
{
public:
    explicit ParticlePreviewReadout(const ParticlePreviewSession& preview)
        : Preview(preview)
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;

private:
    const ParticlePreviewSession& Preview;
};
