// The vocabulary catalog lists what a document can name, a game module's names
// beside the engine's, and whether each binding-asset record resolves, all
// without a dispatcher.

#include <app/ShellVerbs.h>
#include "vocabulary/VocabularyCatalog.h"

#include <app/EngineVocabulary.h>
#include <app/Game.h>
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <logic/AttributeCrossed.h>
#include <perception/PerceptionVocabulary.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

struct SpikeAnchor
{
    float Reach = 0.0f;
};
SENCHA_DECLARE_COMPONENT_TYPE(SpikeAnchor, "test.spike_anchor");

namespace
{
constexpr const char* kModuleVerb = "spike.grapple.fire";

// What a module's hook does, and nothing else: names into the World it is
// handed. It never sees an engine.
class SpikeGame final : public Game
{
public:
    void OnRegisterComponents(ComponentRegistrar& registrar) override { registrar.Add<SpikeAnchor>(); }

    void OnRegisterVocabulary(World& world) override
    {
        ++Calls;
        VerbRegistry* verbs = FindVerbRegistry(world);
        if (verbs == nullptr)
            return;
        VerbRegistrationScope scope(*verbs, "spike");
        VerbDefinition fire;
        fire.Name = kModuleVerb;
        fire.DisplayName = "Fire grapple";
        DataFieldSchema range;
        range.Key = "Range";
        range.Kind = DataFieldKind::Float;
        fire.Arguments.Children.push_back(std::move(range));
        (void)scope.Declare(std::move(fire));
        if (DeclareBadly)
        {
            VerbDefinition bad;
            bad.Name = "spike..broken";
            (void)scope.Declare(std::move(bad));
        }
        (void)scope.Commit();
    }

    int Calls = 0;
    bool DeclareBadly = false;
};

[[nodiscard]] VerbBindingDesc Record(std::string key, std::string verb)
{
    VerbBindingDesc desc;
    desc.Key = std::move(key);
    desc.KeyId = MakeVerbBindingKey(desc.Key);
    desc.VerbName = std::move(verb);
    return desc;
}
}

// Row for row what `registry` declares, in the order it declares it.
template <typename Row, typename Registry>
void ExpectRowsAre(const std::vector<Row>& rows, const Registry& registry)
{
    std::vector<std::pair<std::string, std::string>> listed;
    std::vector<std::pair<std::string, std::string>> declared;
    for (const Row& row : rows)
        listed.emplace_back(row.Provider, row.Name);
    for (const auto id : registry.Live())
        declared.emplace_back(registry.Provider(id), registry.Get(id)->Name);
    EXPECT_FALSE(declared.empty());
    EXPECT_EQ(listed, declared);
}

TEST(VocabularyCatalog, EveryNameTheEngineDeclaresIsThereBeforeAnyModuleIs)
{
    World engine;
    InstallAuthoredVocabulary(engine);
    ASSERT_TRUE(InstallEngineVocabulary(engine));
    VocabularyCatalog catalog;
    EXPECT_TRUE(catalog.Errors().empty());
    ExpectRowsAre(catalog.ListVerbs(), *FindVerbRegistry(engine));
    ExpectRowsAre(catalog.ListQueries(), *FindAuthoredQueryRegistry(engine));
    ExpectRowsAre(catalog.ListEvents(), *FindAuthoredEventRegistry(engine));

    const std::vector<VocabularyCatalog::QueryRow> queries = catalog.ListQueries();
    const auto sees = std::ranges::find(queries, AuthoredApiDefinition<PerceptionOperations>::Name_Sees,
                                        &VocabularyCatalog::QueryRow::Name);
    ASSERT_NE(sees, queries.end());
    EXPECT_EQ(sees->ArgumentCount, 2u);
}

TEST(VocabularyCatalog, EveryNameTheEngineDeclaresSaysItselfInAPhrase)
{
    const VocabularyCatalog catalog;
    const AuthoringNames declared = catalog.Declared();
    const auto expectPhrases = [](const auto& registry) {
        for (const auto id : registry.Live())
            EXPECT_FALSE(registry.Get(id)->Phrase.empty()) << registry.Get(id)->Name << " needs a SENCHA_PHRASE";
    };
    expectPhrases(*declared.Verbs);
    expectPhrases(*declared.Queries);
    expectPhrases(*declared.Events);
}

TEST(VocabularyCatalog, WhatAnswersForAnEventAfterwardsIsADeclaredQuery)
{
    const VocabularyCatalog catalog;
    const AuthoringNames declared = catalog.Declared();
    std::size_t answered = 0;
    for (const AuthoredEventId id : declared.Events->Live())
    {
        const AuthoredEventDefinition& event = *declared.Events->Get(id);
        if (event.AnsweredBy.empty())
            continue;
        ++answered;
        EXPECT_NE(declared.Query(event.AnsweredBy), nullptr) << event.Name << " names '" << event.AnsweredBy << "'";
    }
    EXPECT_GT(answered, 0u);
}

TEST(VocabularyCatalog, ALoadedModulesNamesAppearBesideTheEnginesWithoutItsRuntime)
{
    VocabularyCatalog catalog;
    SpikeGame game;
    catalog.InstallModuleVocabulary(game);
    EXPECT_EQ(game.Calls, 1);
    EXPECT_TRUE(catalog.Errors().empty());

    const std::vector<VocabularyCatalog::VerbRow> verbs = catalog.ListVerbs();
    ASSERT_EQ(verbs.size(), VocabularyCatalog{}.ListVerbs().size() + 1u);
    EXPECT_EQ(verbs.back().Name, kModuleVerb);
    EXPECT_EQ(verbs.back().Provider, "spike");
    EXPECT_EQ(verbs.back().ArgumentCount, 1u);
}

TEST(VocabularyCatalog, EveryComponentTheEngineAndTheModuleNameIsKnown)
{
    VocabularyCatalog catalog;
    for (const ComponentTypeId component : EngineComponentIds())
        EXPECT_TRUE(catalog.Names().IsRegistered(component)) << component.Value;
    EXPECT_FALSE(catalog.Names().IsRegistered<SpikeAnchor>());

    SpikeGame game;
    catalog.InstallModuleVocabulary(game);
    EXPECT_TRUE(catalog.Names().IsRegistered<SpikeAnchor>());
}

TEST(VocabularyCatalog, ARecordIsReportedResolvedOrNotAndNeverLost)
{
    VocabularyCatalog catalog;
    SpikeGame game;
    catalog.InstallModuleVocabulary(game);

    VerbBindingLibrary library;
    library.Bindings.push_back(Record("menu.resume", std::string(AuthoredApiDefinition<RuntimeResumeOperation>::Name_Resume)));
    VerbBindingDesc fire = Record("hook.fire", kModuleVerb);
    VerbBindingArgument range;
    range.Key = "Range";
    range.Source = VerbArgumentSource::Literal;
    range.Literal = JsonValue(12.0);
    fire.Arguments.push_back(std::move(range));
    library.Bindings.push_back(std::move(fire));
    library.Bindings.push_back(Record("orphan", "never.declared"));

    const std::vector<VocabularyCatalog::BindingRow> rows = catalog.Inspect(library);
    ASSERT_EQ(rows.size(), 3u);
    EXPECT_TRUE(rows[0].Resolved);
    EXPECT_TRUE(rows[1].Resolved);
    EXPECT_FALSE(rows[2].Resolved);
    EXPECT_NE(rows[2].Error.find("never.declared"), std::string::npos);
    // Inspection reads; the source records are exactly what they were.
    EXPECT_EQ(library.Bindings[2].VerbName, "never.declared");
    EXPECT_EQ(library.Bindings.size(), 3u);
}

TEST(VocabularyCatalog, AModulesRefusedDeclarationIsReportedNotHidden)
{
    VocabularyCatalog catalog;
    SpikeGame game;
    game.DeclareBadly = true;
    catalog.InstallModuleVocabulary(game);
    ASSERT_FALSE(catalog.Errors().empty());
    EXPECT_NE(catalog.Errors().front().find("spike..broken"), std::string::npos);
    // The whole batch was refused: the good name did not land either.
    EXPECT_EQ(catalog.ListVerbs().size(), VocabularyCatalog{}.ListVerbs().size());
}

TEST(VocabularyCatalog, TwoCatalogsAreTwoWorlds)
{
    VocabularyCatalog first;
    VocabularyCatalog second;
    EXPECT_NE(first.Verbs().Catalog(), second.Verbs().Catalog());
}

namespace
{
// A module whose hook declares a question and an announcement beside a verb,
// through one scope, the way generated companions are declared.
class LampGame final : public Game
{
public:
    void OnRegisterVocabulary(World& world) override
    {
        AuthoredQueryDefinition lit;
        lit.Name = "lamp.lit";
        lit.DisplayName = "Lit";
        DataFieldSchema lamp;
        lamp.Key = "entity";
        lamp.Kind = DataFieldKind::Entity;
        lamp.Reference.ComponentIdentity = "game.lamp";
        lit.Arguments.Children.push_back(std::move(lamp));
        lit.Result.Kind = DataFieldKind::Bool;
        AuthoredQueryRegistrationScope queries(*FindAuthoredQueryRegistry(world), "lamp");
        (void)queries.Declare(std::move(lit));
        (void)queries.Commit();

        AuthoredEventDefinition switched;
        switched.Name = "lamp.switched";
        switched.SourceComponent = "game.lamp";
        AuthoredEventRegistrationScope events(*FindAuthoredEventRegistry(world), "lamp");
        (void)events.Declare(std::move(switched));
        (void)events.Commit();
    }
};
}

TEST(VocabularyCatalog, AModulesQueriesAndEventsAreListedBesideItsVerbs)
{
    VocabularyCatalog catalog;
    LampGame game;
    catalog.InstallModuleVocabulary(game);
    EXPECT_TRUE(catalog.Errors().empty());

    const std::vector<VocabularyCatalog::QueryRow> queries = catalog.ListQueries();
    // The engine's own queries come first; the module's follow them.
    ASSERT_FALSE(queries.empty());
    const VocabularyCatalog::QueryRow& lit = queries.back();
    EXPECT_EQ(lit.Name, "lamp.lit");
    EXPECT_EQ(lit.DisplayName, "Lit");
    EXPECT_EQ(lit.Provider, "lamp");
    EXPECT_EQ(lit.ArgumentCount, 1u);

    const std::vector<VocabularyCatalog::EventRow> events = catalog.ListEvents();
    ASSERT_EQ(events.size(), VocabularyCatalog{}.ListEvents().size() + 1u);
    EXPECT_EQ(events.back().Name, "lamp.switched");
    EXPECT_EQ(events.back().SourceComponent, "game.lamp");
    EXPECT_EQ(AuthoredApiDefinition<AttributeCrossed>::DescribeEvent().Payload.Children.front().Summary,
              "The attribute's name, e.g. Health.");
    EXPECT_EQ(events.back().PayloadCount, 0u);
}
