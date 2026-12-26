#include "decision/DecisionProfileAuthoring.h"

#include "data/DataDocument.h"
#include "data/DataDocumentSet.h"
#include "data/DataSubtypeAuthoring.h"
#include "decision/DecisionProfileData.h"
#include "decision/DecisionTrial.h"
#include "decision/SituationProperties.h"
#include "decision/TrialReasonProperties.h"
#include "decision/TrialVerdictProperties.h"

#include <assets/runtime/RuntimeAssets.h>

#include <utility>

namespace
{
class DecisionProfileAuthoring final : public IDataSubtypeAuthoring
{
public:
    DecisionProfileAuthoring(std::string subtype, RuntimeAssets& assets, ProjectVocabulary& vocabulary)
        : Name(std::move(subtype))
        , Trial(assets, vocabulary)
    {
    }

    [[nodiscard]] std::string_view Subtype() const override { return Name; }

    void Update(const DataDocument& document, DataDocumentSet& documents) override
    {
        if (const std::uint64_t revision = documents.Store().Revision(); ReadAt != revision || Path != document.VirtualPath())
        {
            if (Path != document.VirtualPath())
                Situation = {};
            Path = document.VirtualPath();
            ReadAt = revision;
            Profile = ReadDecisionProfile(documents.Store(), Path);
        }
        if (!Profile)
        {
            Trial.Clear();
            Steps.clear();
            return;
        }
        Trial.Update(*Profile);
        Steps = Trial.IsBound() ? Trial.Decide(Situation) : std::vector<TrialStep>{};
    }

    [[nodiscard]] std::vector<PropertySection> Sections(const DataDocument&) override
    {
        if (!Profile)
            return {};
        return { { .Heading = "What it does", .Source = &Verdict },
                 { .Heading = "What if", .Source = &Controls },
                 { .Heading = "Why", .Source = &Reasons } };
    }

private:
    std::string Name;
    std::string Path;
    std::uint64_t ReadAt = 0;
    std::optional<DecisionProfile> Profile;
    DecisionSituation Situation;
    DecisionTrial Trial;
    SituationProperties Controls{ Trial, Situation };
    std::vector<TrialStep> Steps;
    TrialVerdictProperties Verdict{ Trial, Steps };
    TrialReasonProperties Reasons{ Trial, Steps };
};
} // namespace

void RegisterDecisionProfileAuthoring(DataSubtypeAuthoringRegistry& registry, RuntimeAssets& assets,
                                      ProjectVocabulary& vocabulary)
{
    for (const DataSchema& schema : assets.DataSchemas.Entries())
        if (HoldsDecisionProfile(schema))
            (void)registry.Register(std::make_unique<DecisionProfileAuthoring>(schema.TypeName, assets, vocabulary));
}
