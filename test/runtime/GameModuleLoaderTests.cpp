// S2 kept integration test — the S0 boundary-spike assertions, now on the REAL
// loader and a real loadable .so built with hidden visibility. Proves a game
// module loaded at runtime registers a component the host never names, reachable
// by its module-stable identity, fully serializable through the vtable seam.
//
// v4 contract: the module IS a Game; the editor/runtime borrow its serializers
// through Game::OnRegisterComponents without running the game lifecycle.
//
// TEST_GAME_MODULE_PATH is injected by CMake as the built test_game_module path.

#include <abilities/AbilityRegistry.h>
#include <app/Game.h>
#include <app/GameModuleLoader.h>
#include <attributes/AttributeRegistry.h>
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/ComponentTypeId.h>
#include <world/registry/Registry.h>
#include <world/ComponentRegistrar.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/IComponentSerializer.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/serialization/SceneSerializer.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <string>

TEST(GameModuleLoader, RejectsMissingArtifact)
{
    GameModuleLoader loader;
    std::string error;
    LoadedModule m = loader.Load("/no/such/module.so", &error);
    EXPECT_FALSE(m.IsValid());
    EXPECT_FALSE(error.empty());
}

TEST(GameModuleLoader, ABareFileNameIsInTheWorkingDirectory)
{
    const std::filesystem::path before = std::filesystem::current_path();
    std::filesystem::current_path(std::filesystem::path(TEST_GAME_MODULE_PATH).parent_path());
    GameModuleLoader loader;
    std::string error;
    LoadedModule module = loader.Load(std::filesystem::path(TEST_GAME_MODULE_PATH).filename(), &error);
    std::filesystem::current_path(before);
    EXPECT_TRUE(module.IsValid()) << error;
    loader.Unload(module);
}

TEST(GameModuleLoader, RejectsLibraryWithoutFactory)
{
    // The shared engine itself is a valid library but exports no game factory.
    GameModuleLoader loader;
    std::string error;
    LoadedModule m = loader.Load(TEST_ENGINE_LIB_PATH, &error);
    EXPECT_FALSE(m.IsValid());
    EXPECT_NE(error.find("SenchaCreateGameModule"), std::string::npos);
}

TEST(GameModuleLoader, LoadsRealModuleAndRegistersGameComponentByStableIdentity)
{
    GameModuleLoader loader;
    std::string error;
    LoadedModule m = loader.Load(TEST_GAME_MODULE_PATH, &error);
    ASSERT_TRUE(m.IsValid()) << error;

    // Borrow the module's serializers exactly as the editor does — no game run,
    // so the registrar carries a serializer registry and nothing else.
    ComponentSerializerRegistry serializers;
    ComponentRegistrar registrar(nullptr, &serializers, nullptr);
    m.Instance->OnRegisterComponents(registrar);

    // The host never names GrappleHook, yet its serializer is now present, keyed
    // by the same stable identity the module computed inside its own .so.
    IComponentSerializer* s = serializers.FindByJsonKey("spike.grapple_hook");
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->TypeId(), MakeComponentTypeId("spike.grapple_hook"));

    // Type-erased storage registration: the World now knows the game component
    // by its stable identity, with no host-side type name.
    Registry registry;
    s->RegisterStorage(registry);
    const ComponentId id = registry.Components.GetComponentIdByType(s->TypeId());
    ASSERT_NE(id, InvalidComponentId);
    const ComponentMeta* meta = registry.Components.GetMeta(id);
    ASSERT_NE(meta, nullptr);
    EXPECT_EQ(meta->TypeId, MakeComponentTypeId("spike.grapple_hook"));

    // Round-trip through the module's vtable: load a component from authored JSON,
    // then save it back — entirely type-erased from the host.
    LoggingProvider logging;
    SceneSerializationContext sctx{ logging };

    const EntityId e = registry.Components.CreateEntity();
    auto parsed = JsonParse(R"({"anchor_x":1.0,"anchor_y":2.0,"anchor_z":3.0,"length":7.5})");
    ASSERT_TRUE(parsed.has_value());
    JsonReadArchive in{ *parsed };
    ASSERT_TRUE(s->Load(in, e, registry, sctx));
    EXPECT_TRUE(s->HasComponent(e, registry));

    JsonWriteArchive out;
    ASSERT_TRUE(s->Save(out, e, registry.Components, sctx));
    const JsonValue saved = out.TakeValue();
    const JsonValue* length = saved.Find("length");
    ASSERT_NE(length, nullptr);
    EXPECT_DOUBLE_EQ(length->AsNumber(), 7.5);

    // Retract the serializer (while still mapped), then unmap. The module does
    // not list its components a second time to take them back: the host
    // retracts exactly what registration recorded.
    for (ComponentTypeId type : registrar.AddedSerializers())
        EXPECT_TRUE(serializers.Remove(type));
    EXPECT_EQ(serializers.FindByJsonKey("spike.grapple_hook"), nullptr);
    loader.Unload(m);
    EXPECT_FALSE(m.IsValid());
}

TEST(GameModuleLoader, AbiDescriptorAcceptsIdenticalBuild)
{
    const GameModuleAbi host = SenchaThisBuildAbi();
    EXPECT_FALSE(DescribeGameModuleAbiMismatch(host, host).has_value());
}

TEST(GameModuleLoader, RefusesAbiMismatch)
{
    const GameModuleAbi host = SenchaThisBuildAbi();

    // The incident: a module built against different ABI headers (stale .so).
    GameModuleAbi staleHeaders = host;
    staleHeaders.HeaderFingerprint ^= 0x1ull;
    const auto headerReason = DescribeGameModuleAbiMismatch(staleHeaders, host);
    ASSERT_TRUE(headerReason.has_value());
    EXPECT_NE(headerReason->find("fingerprint"), std::string::npos);

    // A deliberate ABI-version break is also refused.
    GameModuleAbi oldVersion = host;
    oldVersion.AbiVersion -= 1;
    EXPECT_TRUE(DescribeGameModuleAbiMismatch(oldVersion, host).has_value());

    // So is a toolchain mismatch (e.g. a different C++ standard library).
    GameModuleAbi otherStdLib = host;
    otherStdLib.StdLibId += 1;
    EXPECT_TRUE(DescribeGameModuleAbiMismatch(otherStdLib, host).has_value());
}

// The headless proof of S3's editor gate: a component defined only in the game
// module survives a FULL scene save→load (exactly what EditorDocument::Save/Load
// call), loaded into a stock registry that links no editor symbols.
TEST(GameModuleLoader, ModuleComponentRoundTripsThroughSceneJson)
{
    // A host registry, seeded exactly the way Engine::Run seeds its own.
    ComponentSerializerRegistry serializers;
    RegisterEngineSceneSerializers(serializers);

    GameModuleLoader loader;
    std::string error;
    LoadedModule m = loader.Load(TEST_GAME_MODULE_PATH, &error);
    ASSERT_TRUE(m.IsValid()) << error;
    ComponentRegistrar registrar(nullptr, &serializers, nullptr);
    m.Instance->OnRegisterComponents(registrar);

    IComponentSerializer* gs = serializers.FindByJsonKey("spike.grapple_hook");
    ASSERT_NE(gs, nullptr);

    // Author an entity carrying the game component (type-erased, via its Load).
    Registry source;
    for (const auto& entry : serializers.Entries())
        entry->RegisterStorage(source);

    LoggingProvider logging;
    SceneSerializationContext sctx{ logging };
    const EntityId e = source.Components.CreateEntity();
    auto parsed = JsonParse(R"({"anchor_x":1.0,"anchor_y":2.0,"anchor_z":3.0,"length":7.5})");
    ASSERT_TRUE(parsed.has_value());
    JsonReadArchive in{ *parsed };
    ASSERT_TRUE(gs->Load(in, e, source, sctx));

    // Save the whole scene, then load into a fresh registry (the runtime/editor path).
    const JsonValue scene = SaveSceneJson(source, serializers);
    Registry loaded;
    SceneLoadError loadError;
    ASSERT_TRUE(LoadSceneJson(scene, loaded, serializers, &loadError)) << loadError.Message;

    // The game component came back, by its module-stable identity.
    const ComponentId id = loaded.Components.GetComponentIdByType(gs->TypeId());
    ASSERT_NE(id, InvalidComponentId);
    bool found = false;
    for (const EntityId entity : loaded.Components.GetAliveEntities())
    {
        if (loaded.Components.HasComponent(entity, id))
        {
            found = true;
            JsonWriteArchive out;
            ASSERT_TRUE(gs->Save(out, entity, loaded.Components, sctx));
            const JsonValue saved = out.TakeValue();
            const JsonValue* length = saved.Find("length");
            ASSERT_NE(length, nullptr);
            EXPECT_DOUBLE_EQ(length->AsNumber(), 7.5);
        }
    }
    EXPECT_TRUE(found);

    // Entries the module allocated must go before the module is unmapped.
    for (ComponentTypeId type : registrar.AddedSerializers())
        (void)serializers.Remove(type);
    loader.Unload(m);
}

// The vocabulary half of the module contract. A game's tags, attributes,
// abilities, and locomotion modes are registration-order runtime values, so
// unlike component types they cannot travel in a sealed schema -- every World
// installs them for itself. This is what an editor calls on each authoring
// document so a designer is offered the game's names rather than only the
// engine's, and what a runtime world gets once its own vocabulary is in place.
TEST(GameModuleLoader, ModuleDeclaresItsGameplayVocabularyIntoAnyWorld)
{
    GameModuleLoader loader;
    std::string error;
    LoadedModule m = loader.Load(TEST_GAME_MODULE_PATH, &error);
    ASSERT_TRUE(m.IsValid()) << error;

    // Scoped: a mode registration holds closures compiled inside the module, so
    // the world has to die before the mapping does. That is the hook's stated
    // lifetime rule, and it is a segfault when a host gets it backwards.
    {
        World world;
        RegisterMovement(world);
        ASSERT_FALSE(
            world.TryGetResource<GameplayTagRegistry>()->FindTag("Spike.Grappling").IsValid());

        m.Instance->OnRegisterVocabulary(world);

        EXPECT_TRUE(
            world.TryGetResource<GameplayTagRegistry>()->FindTag("Spike.Grappling").IsValid());
        const AttributeRegistry& attributes = *world.TryGetResource<AttributeRegistry>();
        const AttributeId range = attributes.FindAttribute("GrappleRange");
        ASSERT_TRUE(range.IsValid());
        EXPECT_FLOAT_EQ(attributes.DefaultBase(range), 12.0f);
        EXPECT_FLOAT_EQ(attributes.Max(range), 50.0f);
        EXPECT_NE(world.TryGetResource<LocomotionModeRegistry>()->Find("spike.mode.grapple"),
                  nullptr);

        // Idempotent: a second document installing the same vocabulary gets the
        // same ids rather than a second copy.
        const std::size_t tags = world.TryGetResource<GameplayTagRegistry>()->Size();
        m.Instance->OnRegisterVocabulary(world);
        EXPECT_EQ(world.TryGetResource<GameplayTagRegistry>()->Size(), tags);
    }

    // The authored half of the same hook: a World with a catalog gets the
    // module's verb, and one without is left alone rather than given one.
    {
        World bare;
        RegisterMovement(bare);
        m.Instance->OnRegisterVocabulary(bare);
        EXPECT_EQ(FindVerbRegistry(bare), nullptr);

        World world;
        RegisterMovement(world);
        VerbRegistry& verbs = InstallVerbRegistry(world);
        m.Instance->OnRegisterVocabulary(world);
        const VerbId fire = verbs.Find("spike.grapple.fire");
        ASSERT_TRUE(fire.IsValid());
        EXPECT_EQ(verbs.Provider(fire), "spike");
        EXPECT_TRUE(verbs.InstallationErrors().empty());
        const VerbContractRevision revision = verbs.Revision(fire);
        m.Instance->OnRegisterVocabulary(world);
        EXPECT_EQ(verbs.Find("spike.grapple.fire"), fire);
        EXPECT_EQ(verbs.Revision(fire), revision);
    }

    // A module's lease and predicate land beside its verb, classified as declared.
    {
        World world;
        RegisterMovement(world);
        InstallAuthoredVocabulary(world);
        m.Instance->OnRegisterVocabulary(world);
        const VerbRegistry& verbs = *FindVerbRegistry(world);
        const VerbDefinition* tether = verbs.Get(verbs.Find("spike.grapple.tether"));
        ASSERT_NE(tether, nullptr);
        EXPECT_EQ(tether->Kind, VerbKind::Lease);
        EXPECT_EQ(tether->Prediction, AuthoredPrediction::Simulation);
        const AuthoredQueryRegistry& queries = *FindAuthoredQueryRegistry(world);
        const AuthoredQueryDefinition* inRange = queries.Get(queries.Find("spike.grapple.in_range"));
        ASSERT_NE(inRange, nullptr);
        EXPECT_EQ(inRange->Result.Kind, DataFieldKind::Bool);
        EXPECT_TRUE(AuthoredInstallationErrors(world).empty());
    }

    loader.Unload(m);
}
