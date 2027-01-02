#pragma once

#include "decision/DecisionMoment.h"
#include "decision/DecisionSituation.h"
#include "decision/DecisionTrial.h"
#include "decision/SituationProperties.h"
#include "decision/TrialReasonProperties.h"
#include "decision/TrialVerdictProperties.h"
#include "workspaces/facets/SelectionFacet.h"

#include <logic/decision/DecisionProfile.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class DataDocument;
class DataDocumentStore;
class ProjectVocabulary;
struct RuntimeAssets;

// A moment set by hand, and what an agent of a profile would do then (docs/gameplay/decision-agent.md, "The
// situation lab").
class DecisionLab
{
public:
    DecisionLab(RuntimeAssets& assets, ProjectVocabulary& vocabulary)
        : Trial(assets, vocabulary)
    {
    }

    // Decides again, by the profile as it stands now: each frame while it `isSeen`, and else once the profile has
    // changed. Another profile starts from a moment of its own.
    void Update(const DataDocument* profile, const DataDocumentStore& documents, bool isSeen = true);
    // The moment, with the agent in the state of that name.
    void PutIn(std::string state);

    // None while there is no profile that reads as one.
    [[nodiscard]] std::vector<PropertySection> Sections();
    // None while it cannot be decided.
    [[nodiscard]] const std::optional<DecisionMoment>& Moment() const { return Came; }
    // Moves on whenever Moment does.
    [[nodiscard]] std::uint64_t Revision() const { return Moments; }
    // What the author should know of the profile though its agents can decide.
    [[nodiscard]] const std::vector<std::string>& Advice() const { return Trial.Advice(); }

private:
    // Whether there was anything new to read.
    bool ReadAgain(const DataDocument* profile, const DataDocumentStore& documents);
    [[nodiscard]] std::optional<DecisionMoment> WhatCame() const;

    std::string Path;
    std::uint64_t ReadAt = 0;
    std::optional<DecisionProfile> Profile;
    DecisionSituation Situation;
    DecisionTrial Trial;
    SituationProperties Controls{ Trial, Situation };
    std::vector<TrialStep> Steps;
    TrialVerdictProperties Verdict{ Trial, Steps };
    TrialReasonProperties Reasons{ Trial, Steps };
    std::optional<DecisionMoment> Came;
    std::uint64_t Moments = 0;
};
