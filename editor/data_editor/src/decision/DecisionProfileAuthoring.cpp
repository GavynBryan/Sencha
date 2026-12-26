#include "decision/DecisionProfileAuthoring.h"

#include "data/DataDocument.h"
#include "data/DataDocumentSet.h"
#include "data/DataSubtypeAuthoring.h"
#include "decision/DecisionTrial.h"
#include "decision/SituationProperties.h"
#include "decision/TrialReasonProperties.h"
#include "decision/TrialVerdictProperties.h"

#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredDataRead.h>

#include <algorithm>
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
            Profile = ReadProfile(document, documents.Store());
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
    // None while it does not read, which the document's own problems say more about.
    static std::optional<DecisionProfile> ReadProfile(const DataDocument& document, const DataDocumentStore& store)
    {
        if (!document.ValidationErrors().empty())
            return std::nullopt;
        const std::optional<JsonValue> data = store.ComposedData(document.VirtualPath());
        DecisionProfile profile;
        AuthoredDataReading reading;
        if (!data || !AuthoredValueTraits<DecisionProfile>::ReadData(*data, profile, reading))
            return std::nullopt;
        return profile;
    }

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

[[nodiscard]] bool HoldsDecisionProfile(const DataSchema& schema)
{
    DataFieldSchema profile;
    AuthoredValueTraits<DecisionProfile>::Describe(profile);
    return std::ranges::all_of(profile.Children, [&](const DataFieldSchema& field) {
        const auto held = std::ranges::find(schema.Root.Children, field.Key, &DataFieldSchema::Key);
        return held != schema.Root.Children.end() && held->Kind == field.Kind;
    });
}
} // namespace

void RegisterDecisionProfileAuthoring(DataSubtypeAuthoringRegistry& registry, RuntimeAssets& assets,
                                      ProjectVocabulary& vocabulary)
{
    for (const DataSchema& schema : assets.DataSchemas.Entries())
        if (HoldsDecisionProfile(schema))
            (void)registry.Register(std::make_unique<DecisionProfileAuthoring>(schema.TypeName, assets, vocabulary));
}
